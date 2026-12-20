// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <cassert>
#include <ranges>
#include <vector>

#include "frontends/mcp/mcp_service.h"
#include "frontends/mcp/mcp_tool_catalog.h"
#include "undo/journal.h"
#include "undo/undo_stack.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QMetaObject>
#include <QProcessEnvironment>
#include <QRandomGenerator>
#include <QSet>

#include "operations/job.h"
#include "operations/operation.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_registry.h"
#include "operations/operation_report_json.h"
#include <fmt/format.h>
#include <nlohmann/json.hpp>

namespace zrythm::frontends::mcp
{

namespace
{

std::string_view
journal_kind_name (undo::JournalEntryKind kind)
{
  switch (kind)
    {
    case undo::JournalEntryKind::Push:
      return "push";
    case undo::JournalEntryKind::Undo:
      return "undo";
    case undo::JournalEntryKind::Redo:
      return "redo";
    case undo::JournalEntryKind::Abort:
      return "abort";
    }
  return "push";
}

/** The length of a token secret in bytes. */
constexpr std::size_t secret_byte_count = 32;

/** Whether @p text is a lowercase hex SHA-256 digest. */
bool
is_sha256_hex (const QString &text)
{
  return text.size () == 64 && std::ranges::all_of (text, [] (QChar c) {
           return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f');
         });
}

/**
 * The token of an environment entry "name:grant:secret", or no value
 * when the entry is malformed.
 */
std::optional<McpToken>
token_from_environment_entry (const QString &entry)
{
  const auto parts = entry.split (u':');
  const auto grant =
    parts.size () == 3 ? grant_from_identity (parts.at (1)) : std::nullopt;
  if (
    parts.size () != 3 || parts.at (0).isEmpty () || parts.at (2).isEmpty ()
    || !grant.has_value ())
    {
      return std::nullopt;
    }
  return McpToken::from_secret (parts.at (0), *grant, parts.at (2));
}

/** A new token secret: random bytes from the operating system, as lowercase
 * hex. */
QString
generate_secret ()
{
  std::array<quint32, secret_byte_count / sizeof (quint32)> words{};
  QRandomGenerator::system ()->fillRange (
    words.data (), static_cast<qsizetype> (words.size ()));
  const auto bytes = QByteArray (
    reinterpret_cast<const char *> (words.data ()),
    static_cast<qsizetype> (sizeof (words)));
  return QString::fromLatin1 (bytes.toHex ());
}

/** What the process environment asks of the endpoint. */
struct EnvironmentRequest
{
  McpEnvironmentOverride state = McpEnvironmentOverride::None;

  /** The configuration to apply when the state is Active. */
  McpServiceConfig config;

  /** Whether ZRYTHM_MCP_PORT is the part that is not valid. */
  bool bad_port = false;
};

/** Reads the endpoint request of the process environment. Logs nothing. */
EnvironmentRequest
read_environment_request ()
{
  const auto environment = QProcessEnvironment::systemEnvironment ();
  const auto token_spec =
    environment.value (QStringLiteral ("ZRYTHM_MCP_TOKEN"));
  if (token_spec.isEmpty ())
    {
      return {};
    }
  EnvironmentRequest request;
  QSet<QString>      seen_hashes;
  QList<McpToken>    tokens;
  for (const auto &entry : token_spec.split (u';'))
    {
      const auto token = token_from_environment_entry (entry);
      // Two tokens with one secret cannot be told apart at
      // authentication, so a malformed entry or a shared secret
      // refuses the whole specification.
      if (!token.has_value () || seen_hashes.contains (token->sha256_hex))
        {
          request.state = McpEnvironmentOverride::Malformed;
          return request;
        }
      seen_hashes.insert (token->sha256_hex);
      tokens.append (*token);
    }
  request.state = McpEnvironmentOverride::Active;
  request.config.enabled = true;
  request.config.tokens = std::move (tokens);
  const auto port = environment.value (QStringLiteral ("ZRYTHM_MCP_PORT"));
  if (!port.isEmpty ())
    {
      bool       ok = false;
      const auto value = port.toInt (&ok);
      if (!ok || !is_valid_mcp_port (value))
        {
          request.state = McpEnvironmentOverride::Malformed;
          request.bad_port = true;
          return request;
        }
      request.config.port = value;
    }
  return request;
}

/** Renders an operation report as the tool result the client sees. */
zrythm::mcp::CallToolResult
render_report (const operations::OperationReport &report)
{
  zrythm::mcp::CallToolResult result;
  result.content = { zrythm::mcp::TextContent{
    operations::report_to_json (report).dump () } };
  result.is_error = report.status != operations::OperationStatus::Applied;
  return result;
}

} // namespace

McpToken
McpToken::from_secret (const QString &name, McpGrant grant, const QString &secret)
{
  return McpToken{
    .name = name,
    .grant = grant,
    .sha256_hex = QString::fromLatin1 (
      QCryptographicHash::hash (secret.toUtf8 (), QCryptographicHash::Sha256)
        .toHex ()),
  };
}

QList<McpToken>
parse_token_entries (const QStringList &entries)
{
  QList<McpToken> tokens;
  QSet<QString>   seen_hashes;
  for (const auto &entry : entries)
    {
      const auto parts = entry.split (u'|');
      const auto grant =
        parts.size () == 3 ? grant_from_identity (parts.at (1)) : std::nullopt;
      const auto hash =
        parts.size () == 3 ? parts.at (2).toLower () : QString ();
      if (
        parts.size () != 3 || parts.at (0).isEmpty () || !grant.has_value ()
        || !is_sha256_hex (hash))
        {
          z_warning (
            "ignoring malformed MCP token entry '{}'",
            utils::Utf8String::from_qstring (entry).view ());
          continue;
        }
      if (seen_hashes.contains (hash))
        {
          // Two tokens sharing one secret cannot be distinguished at
          // authentication; the first entry keeps its grant.
          z_warning (
            "ignoring MCP token entry '{}': its secret is already used by "
            "an earlier entry",
            utils::Utf8String::from_qstring (entry).view ());
          continue;
        }
      seen_hashes.insert (hash);
      tokens.append (
        McpToken{ .name = parts.at (0), .grant = *grant, .sha256_hex = hash });
    }
  return tokens;
}

QStringList
write_token_entries (std::span<const McpToken> tokens)
{
  QStringList   entries;
  QSet<QString> seen_hashes;
  entries.reserve (static_cast<qsizetype> (tokens.size ()));
  for (const auto &token : tokens)
    {
      // The parser drops an entry that breaks any of these rules.
      assert (!token.name.isEmpty () && !token.name.contains (u'|'));
      assert (is_sha256_hex (token.sha256_hex));
      assert (!seen_hashes.contains (token.sha256_hex));
      seen_hashes.insert (token.sha256_hex);
      entries.append (
        token.name + u'|' + grant_identity (token.grant) + u'|'
        + token.sha256_hex);
    }
  return entries;
}

std::expected<void, TokenRejection>
validate_new_token_name (std::span<const McpToken> tokens, const QString &name)
{
  if (name.trimmed ().isEmpty ())
    {
      return std::unexpected (TokenRejection::EmptyName);
    }
  if (name.contains (u'|') || name.contains (u':'))
    {
      return std::unexpected (TokenRejection::ForbiddenCharacter);
    }
  if (name.front ().isSpace () || name.back ().isSpace ())
    {
      return std::unexpected (TokenRejection::SurroundingWhitespace);
    }
  if (std::ranges::any_of (tokens, [&name] (const McpToken &token) {
        return token.name == name;
      }))
    {
      return std::unexpected (TokenRejection::DuplicateName);
    }
  return {};
}

std::expected<QString, TokenRejection>
add_token (QList<McpToken> &tokens, const QString &name, McpGrant grant)
{
  if (const auto valid = validate_new_token_name (tokens, name); !valid)
    {
      return std::unexpected (valid.error ());
    }
  const auto secret = generate_secret ();
  tokens.append (McpToken::from_secret (name, grant, secret));
  return secret;
}

McpEnvironmentOverride
mcp_environment_override ()
{
  return read_environment_request ().state;
}

std::optional<McpServiceConfig>
mcp_config_from_environment ()
{
  const auto request = read_environment_request ();
  switch (request.state)
    {
    case McpEnvironmentOverride::None:
      return std::nullopt;
    case McpEnvironmentOverride::Active:
      return request.config;
    case McpEnvironmentOverride::Malformed:
      break;
    }
  if (request.bad_port)
    {
      z_warning (
        "ZRYTHM_MCP_PORT must be a TCP port number; the endpoint stays "
        "off");
    }
  else
    {
      // The settings configuration must not take over with different
      // credentials.
      z_warning (
        "ZRYTHM_MCP_TOKEN must hold 'name:grant:secret' entries separated "
        "by ';', each with a non-empty secret and a grant of query, control "
        "or full, and no secret in two entries; the endpoint stays off");
    }
  return McpServiceConfig{};
}

McpService::McpService (
  const operations::OperationRegistry &registry,
  operations::OperationDispatcher     &dispatcher,
  undo::UndoStack                     &undo_stack,
  QObject *                            parent)
    : McpEndpoint (parent), registry_ (registry), dispatcher_ (dispatcher),
      undo_stack_ (undo_stack)
{
  // The tracker and this service live on the main thread, so the jobs
  // are read there.
  QObject::connect (
    &dispatcher_.environment ().jobs (), &operations::JobTracker::jobChanged,
    this, &McpService::publish_jobs);
}

McpService::~McpService ()
{
  stop ();
}

void
McpService::apply_config (const McpServiceConfig &config)
{
  const bool valid_port = is_valid_mcp_port (config.port);
  const bool should_run =
    config.enabled && valid_port && !config.tokens.isEmpty ();
  if (
    should_run && is_running () && config_.port == config.port
    && config_.tokens == config.tokens)
    {
      return;
    }
  // The worker stops before the state changes, so that stopped finds
  // the endpoint off and not running.
  const bool was_running = is_running ();
  stop ();
  set_state (State::Off);
  if (was_running)
    {
      Q_EMIT stopped ();
    }
  config_ = config;
  if (should_run)
    {
      start ();
      return;
    }
  if (!config.enabled)
    {
      return;
    }
  if (!valid_port)
    {
      z_warning (
        "MCP port {} is not a TCP port number; the endpoint stays off",
        config.port);
      fail (
        McpStartError::InvalidPort,
        QStringLiteral ("the port is not a TCP port number"));
      return;
    }
  z_warning (
    "MCP is enabled but no tokens are configured; the endpoint stays "
    "off because it would accept unauthenticated callers");
  fail (
    McpStartError::NoToken,
    QStringLiteral (
      "refusing to start without a token: the endpoint would accept "
      "unauthenticated callers"));
}

void
McpService::start ()
{
  assert (!is_running ());

  set_state (State::Starting);

  auto catalog = make_tool_catalog (registry_);
  if (!catalog.has_value ())
    {
      // The catalog comes from the registry, so an invalid tool
      // definition is a programming error.
      const auto message =
        utils::Utf8String::from_utf8_encoded_string (catalog.error ())
          .to_qstring ();
      z_warning ("{}", utils::Utf8String::from_qstring (message).view ());
      fail (McpStartError::Other, message);
      return;
    }

  McpWorkerController::Config worker_config;
  worker_config.port = static_cast<quint16> (config_.port);
  for (const auto &token : config_.tokens)
    {
      // Every request of the token dispatches as this caller
      worker_config.tokens.insert (
        token.sha256_hex,
        TokenIdentity{
          .grant = token.grant,
          .caller = operations::CallerId{
                                         .id = utils::Utf8String::from_qstring (token.sha256_hex).str (),
                                         .name = fmt::format (
              "the MCP client '{}'", utils::Utf8String::from_qstring (token.name).view ()) }
      });
    }
  worker_config.catalog = std::move (*catalog);

  worker_thread_ = std::make_unique<McpWorkerThread> (
    [this] (const McpDispatchRequest &request) {
      // Runs on the worker thread; queue the dispatch onto the main
      // thread. If this service is destroyed before the event is
      // delivered, Qt drops the event with it.
      QMetaObject::invokeMethod (
        this, [this, request] () mutable { run_dispatch (request); },
        Qt::QueuedConnection);
    },
    std::move (worker_config));
  auto * const worker = worker_thread_->controller ();

  // Each worker carries the number of its start. A report whose number
  // is not the latest one belongs to a worker that is gone because the
  // endpoint stopped or restarted, and it is ignored.
  const auto start_count = ++start_count_;
  connect (
    worker, &McpWorkerController::server_started, this,
    [this, start_count] (quint16 port) {
      if (start_count != start_count_)
        {
          return;
        }
      z_info ("MCP endpoint listening on 127.0.0.1:{}", port);
      // The port is set first, so that a reader of stateChanged()
      // finds it.
      set_listening_port (port);
      set_state (State::Listening);
      Q_EMIT started ();
    });
  connect (
    worker, &McpWorkerController::server_error, this,
    [this, start_count] (const QString &message, const McpStartError reason) {
      if (start_count != start_count_)
        {
          return;
        }
      // A failed endpoint stops before the failure is reported, so that
      // error_occurred and stopped find it not running. Applying the
      // same configuration again can restart it.
      z_warning (
        "MCP endpoint error: {}",
        utils::Utf8String::from_qstring (message).view ());
      stop ();
      fail (reason, message);
      Q_EMIT stopped ();
    });

  // The journal callback runs synchronously on the main thread after each
  // undo stack mutation; entries are queued to the worker thread.
  undo_stack_.set_journal_callback ([worker] (const undo::JournalEntry &entry) {
    nlohmann::json json = nlohmann::json::object ();
    json["revision"] = entry.revision;
    json["kind"] = journal_kind_name (entry.kind);
    json["command_texts"] = entry.command_texts;
    QMetaObject::invokeMethod (
      worker,
      [worker, entry_json = std::move (json)] () mutable {
        worker->push_journal_entry (std::move (entry_json));
      },
      Qt::QueuedConnection);
  });

  // The jobs of the session reach the worker as it starts.
  publish_jobs ();
}

void
McpService::publish_jobs ()
{
  // The worker exists while the endpoint runs. A change while it is off
  // reaches the resource through the publication at the next start.
  if (worker_thread_ == nullptr)
    {
      return;
    }
  auto jobs =
    dispatcher_.environment ().jobs ().jobs ()
    | std::views::transform ([] (const operations::JobEntry &entry) {
        return operations::job_to_json (entry.job);
      })
    | std::ranges::to<std::vector> ();
  QMetaObject::invokeMethod (
    worker_thread_->controller (),
    [worker = worker_thread_->controller (),
     jobs_json = std::move (jobs)] () mutable {
      worker->set_jobs (std::move (jobs_json));
    },
    Qt::QueuedConnection);
}

void
McpService::stop ()
{
  if (!is_running ())
    {
      return;
    }
  // Clear the journal callback first: entries queued after this point
  // would arrive at a worker that is ending.
  undo_stack_.set_journal_callback ({});
  // Destroying the worker thread ends it once it answered the calls that
  // were dispatched already.
  worker_thread_.reset ();
}

void
McpService::fail (const McpStartError error, const QString &message)
{
  set_error_text (start_error_text (error, config_.port, message));
  set_state (State::Failed);
  Q_EMIT error_occurred (message, error);
}

QString
McpService::start_error_text (
  const McpStartError error,
  const int           port,
  const QString      &message)
{
  switch (error)
    {
    case McpStartError::PortInUse:
      return tr (
               "Port %1 is already in use by another program. Choose another "
               "port, or close the program that uses this one.")
        .arg (port);
    case McpStartError::PortRefused:
      return tr (
               "The system does not let Zrythm listen on port %1. Choose "
               "another port.")
        .arg (port);
    case McpStartError::NoToken:
      return tr (
        "The server is enabled without an access token, so it stays off. "
        "Add a token.");
    case McpStartError::InvalidPort:
      return tr (
               "%1 is not a port number. Enter a port from 0 to 65535; "
               "0 picks a free port at startup.")
        .arg (port);
    case McpStartError::Other:
      return tr ("The MCP server could not start: %1").arg (message);
    }
  return message;
}

void
McpService::run_dispatch (const McpDispatchRequest &request)
{
  if (worker_thread_ == nullptr)
    {
      // The endpoint stopped before the call reached the main thread;
      // the transport that would carry the response is gone, so the
      // promise stays unresolved and the edit is not applied.
      return;
    }
  operations::DispatchOptions options;
  options.expected_revision = request.expected_revision;
  options.caller = request.caller;
  const auto report =
    dispatcher_.dispatch (request.operation, request.arguments, options);
  const auto result = render_report (report);
  QMetaObject::invokeMethod (
    worker_thread_->controller (),
    [completion = request.completion, result] () mutable {
      McpWorkerController::fulfill_call (
        std::move (completion), std::move (result));
    },
    Qt::QueuedConnection);
}

} // namespace zrythm::frontends::mcp
