// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cmath>
#include <iterator>
#include <ranges>
#include <utility>
#include <vector>

#include "frontends/mcp/mcp_worker.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"
#include "utils/version.h"

#include <QAbstractSocket>
#include <QCryptographicHash>
#include <QFuture>
#include <QHostAddress>
#include <QMetaObject>
#include <QThread>

#include "operations/operation.h"
#include <fmt/format.h>
#include <mcpserver/resource_provider.h>

namespace zrythm::frontends::mcp
{

namespace
{

constexpr std::string_view kJournalResourceUri = "zrythm://journal";
constexpr std::string_view kJobsResourceUri = "zrythm://jobs";

/** Entries kept in the journal resource, oldest dropped first. */
constexpr std::size_t kJournalTailLength = 256;

/** The mime type of the resources whose text is JSON. */
constexpr std::string_view kJsonMimeType = "application/json";

/**
 * Largest whole number that a double holds exactly.
 *
 * A JSON client may send an integer as a floating point number. A larger
 * one stands for several integers, so it cannot name a revision.
 */
constexpr double kMaxExactFloatInteger = 9007199254740992.0;

/** A future that is finished with @p result. */
QFuture<zrythm::mcp::CallToolResult>
finished_with (zrythm::mcp::CallToolResult result)
{
  return QtFuture::makeReadyValueFuture (std::move (result));
}

/**
 * Reads the value of the expected-revision argument.
 *
 * The value must be a non-negative integer. A floating point number is
 * accepted when it is a whole number that a double holds exactly.
 */
std::expected<std::uint64_t, std::string>
parse_expected_revision (const nlohmann::json &value)
{
  if (value.is_number_unsigned ())
    {
      return value.get<std::uint64_t> ();
    }
  if (value.is_number_integer ())
    {
      const auto number = value.get<std::int64_t> ();
      if (number >= 0)
        return static_cast<std::uint64_t> (number);
    }
  else if (value.is_number_float ())
    {
      const auto number = value.get<double> ();
      if (
        number >= 0 && number == std::floor (number)
        && number <= kMaxExactFloatInteger)
        {
          return static_cast<std::uint64_t> (number);
        }
    }
  return std::unexpected (
    std::string ("'expected_revision' must be a non-negative integer"));
}

/** Maps a failed listen() of the server to the reason the endpoint reports. */
McpStartError
start_error_reason (const zrythm::mcp::ListenError &error)
{
  if (!error.socket_error ().has_value ())
    return McpStartError::Other;
  return *error.socket_error () == QAbstractSocket::AddressInUseError
           ? McpStartError::PortInUse
           : McpStartError::PortRefused;
}

} // namespace

/**
 * A resource whose text is the JSON that json() returns.
 *
 * The resource has the mime type application/json. The server calls
 * resources() and read() on the thread that owns the server.
 */
class JsonResource : public zrythm::mcp::ResourceProvider
{
public:
  [[nodiscard]] auto
  resources () const -> std::vector<zrythm::mcp::Resource> override
  {
    return {
      zrythm::mcp::Resource{
                            .uri = uri_,
                            .name = name_,
                            .description = description_,
                            .mime_type = std::string (kJsonMimeType),
                            .size = std::nullopt }
    };
  }

  [[nodiscard]] auto read (const zrythm::mcp::ResourceUri &uri)
    -> QFuture<zrythm::mcp::ResourceContents> override
  {
    // The server reads only the URIs that resources() lists.
    z_return_val_if_fail (uri == uri_, QFuture<zrythm::mcp::ResourceContents>{});
    return QtFuture::makeReadyValueFuture (
      zrythm::mcp::ResourceContents{
        zrythm::mcp::TextResourceContents{
                                          .uri = uri_,
                                          .text = json ().dump (),
                                          .mime_type = std::string (kJsonMimeType) }
    });
  }

protected:
  /** A resource with the URI @p uri, named @p name and described by
   * @p description. @p uri is never empty. */
  JsonResource (std::string_view uri, std::string name, std::string description)
      // The URI is never empty, so parse() returns a value.
      : uri_ (*zrythm::mcp::ResourceUri::parse (uri)), name_ (std::move (name)),
        description_ (std::move (description))
  {
  }

  /** Tells the subscribers that the text of the resource changed. */
  auto changed () -> void { Q_EMIT resource_updated (uri_); }

private:
  /** The text of the resource, as JSON. */
  [[nodiscard]] virtual auto json () const -> nlohmann::json = 0;

  zrythm::mcp::ResourceUri uri_;
  std::string              name_;
  std::string              description_;
};

/**
 * The undo history journal as one MCP resource.
 *
 * The text of the resource is a JSON object with one member "entries":
 * the last entries, oldest first.
 */
class McpWorkerController::JournalResource final : public JsonResource
{
public:
  JournalResource ()
      : JsonResource (
          kJournalResourceUri,
          "journal",
          "Undo history journal, newest entry last")
  {
  }

  /** Appends @p entry, drops the entries past the tail length, and reports the
   * change. */
  auto push (nlohmann::json entry) -> void
  {
    entries_.push_back (std::move (entry));
    if (entries_.size () > kJournalTailLength)
      {
        entries_.erase (
          entries_.begin (),
          std::ranges::prev (entries_.end (), kJournalTailLength));
      }
    changed ();
  }

private:
  [[nodiscard]] auto json () const -> nlohmann::json override
  {
    return nlohmann::json{
      { "entries", entries_ }
    };
  }

  std::vector<nlohmann::json> entries_;
};

/**
 * The jobs of the session as one MCP resource.
 *
 * The text of the resource is a JSON object with one member "jobs": the
 * jobs in start order, each with its id, kind and state, and with its
 * error when it failed.
 */
class McpWorkerController::JobsResource final : public JsonResource
{
public:
  JobsResource ()
      : JsonResource (kJobsResourceUri, "jobs", "Jobs of the session, in start order")
  {
  }

  /** Replaces the jobs with @p jobs, in start order, and reports the
   * change. */
  auto set_jobs (std::vector<nlohmann::json> jobs) -> void
  {
    jobs_ = std::move (jobs);
    changed ();
  }

private:
  [[nodiscard]] auto json () const -> nlohmann::json override
  {
    return nlohmann::json{
      { "jobs", jobs_ }
    };
  }

  /** The jobs in start order. */
  std::vector<nlohmann::json> jobs_;
};

McpWorkerController::McpWorkerController (McpDispatchFn dispatch_fn)
    : dispatch_fn_ (std::move (dispatch_fn)),
      journal_ (std::make_unique<JournalResource> ()),
      jobs_ (std::make_unique<JobsResource> ())
{
  // server_error crosses a thread boundary, so its reason must be a metatype.
  qRegisterMetaType<McpStartError> ();
}

McpWorkerController::~McpWorkerController () = default;

void
McpWorkerController::start_server (Config config)
{
  config_ = std::move (config);

  if (config_.tokens.isEmpty ())
    {
      const auto message = QStringLiteral (
        "refusing to start without a token: the endpoint would accept "
        "unauthenticated callers");
      z_warning ("{}", utils::Utf8String::from_qstring (message).view ());
      Q_EMIT server_error (message, McpStartError::NoToken);
      return;
    }

  zrythm::mcp::ServerOptions options;
  options.server = {
    "zrythm", std::string (utils::get_app_version_string (false).view ())
  };
  options.instructions = fmt::format (
    "Zrythm operations. Tools map one-to-one to operations. Every tool "
    "call returns a JSON report with the project revision before and "
    "after. Tools whose input schema lists 'expected_revision' as "
    "required (edits and the history steps) take it: when it is missing "
    "or does not match the current revision the call is refused and the "
    "report carries the current revision; re-read the state and send the "
    "call again with that value. Journal entries are published as "
    "updates of the {} resource. A report whose job member "
    "is set started asynchronous work: the {} resource holds "
    "the jobs with their state and changes when a job starts or ends, "
    "and job_get returns the report of a job as it is now. To make "
    "several edits one undo step, call transaction_begin, send the "
    "edits, then transaction_commit with the id that transaction_begin "
    "returned; transaction_abort reverts them. While a transaction is "
    "open only its caller may edit, and a transaction that stays open "
    "for five minutes without a call from its caller is reverted.",
    kJournalResourceUri, kJobsResourceUri);
  auto server = std::make_unique<Server> (std::move (options));

  server->set_authenticator (
    [this] (const zrythm::mcp::HttpRequest &request)
      -> std::expected<TokenIdentity, std::string> {
      const auto header = request.header ("Authorization").trimmed ();
      const auto prefix = QByteArrayView ("Bearer ");
      if (
        header.size () < prefix.size ()
        || header.left (prefix.size ()).compare (prefix, Qt::CaseInsensitive) != 0)
        {
          return std::unexpected (
            std::string ("the request carries no bearer token"));
        }
      const auto token = header.mid (prefix.size ()).trimmed ();
      const auto digest = QString::fromLatin1 (
        QCryptographicHash::hash (token, QCryptographicHash::Sha256).toHex ());
      const auto identity = config_.tokens.constFind (digest);
      if (identity == config_.tokens.constEnd ())
        {
          return std::unexpected (
            std::string ("the bearer token is not accepted"));
        }
      return identity.value ();
    });

  server->set_call_tool_handler (
    [this] (
      const zrythm::mcp::ToolCall &call, const Server::RequestContext &context)
      -> QFuture<zrythm::mcp::CallToolResult> {
      const auto tool = config_.catalog.by_name.find (call.name);
      // The catalog holds an entry for every tool that it publishes.
      z_return_val_if_fail (
        tool != config_.catalog.by_name.end (),
        finished_with (
          zrythm::mcp::CallToolResult::error ("the tool has no operation")));
      if (!grant_covers (context.identity.grant, tool->second.required_grant))
        {
          return finished_with (
            zrythm::mcp::CallToolResult::error (
              fmt::format (
                "the '{}' grant does not allow '{}'",
                utils::Utf8String::from_qstring (
                  grant_identity (context.identity.grant))
                  .view (),
                call.name)));
        }

      auto arguments = call.arguments.value_or (nlohmann::json::object ());
      McpDispatchRequest dispatch;
      dispatch.operation = tool->second.id;
      dispatch.caller = context.identity.caller;
      if (tool->second.requires_expected_revision)
        {
          if (
            const auto expected =
              arguments.find (operations::kExpectedRevisionArgument);
            expected != arguments.end ())
            {
              const auto revision = parse_expected_revision (*expected);
              if (!revision.has_value ())
                {
                  return finished_with (
                    zrythm::mcp::CallToolResult::error (revision.error ()));
                }
              dispatch.expected_revision = *revision;
              arguments.erase (expected);
            }
        }
      dispatch.arguments = std::move (arguments);
      const auto completion =
        std::make_shared<QPromise<zrythm::mcp::CallToolResult>> ();
      completion->start ();
      dispatch.completion = completion;
      dispatch_fn_ (dispatch);
      return completion->future ();
    });

  for (const auto &tool : config_.catalog.tools)
    {
      const auto added = server->add_tool (tool);
      if (!added.has_value ())
        {
          const auto message =
            utils::Utf8String::from_utf8_encoded_string (
              fmt::format ("the tool catalog is not valid: {}", added.error ()))
              .to_qstring ();
          z_warning ("{}", utils::Utf8String::from_qstring (message).view ());
          Q_EMIT server_error (message, McpStartError::Other);
          return;
        }
    }
  server->add_resource_provider (*journal_);
  server->add_resource_provider (*jobs_);

  const auto listening =
    server->listen (QHostAddress (QHostAddress::LocalHost), config_.port);
  if (!listening.has_value ())
    {
      const auto &error = listening.error ();
      const auto  message =
        utils::Utf8String::from_utf8_encoded_string (error.message ())
          .to_qstring ();
      z_warning (
        "MCP endpoint error: {}",
        utils::Utf8String::from_qstring (message).view ());
      Q_EMIT server_error (message, start_error_reason (error));
      return;
    }
  server_ = std::move (server);
  Q_EMIT server_started (server_->listening_port ());
}

void
McpWorkerController::stop_server ()
{
  // Destroying the server ends every stream and session, and its transport
  // writes what the sockets hold before it closes them.
  server_.reset ();
  QThread::currentThread ()->quit ();
}

void
McpWorkerController::fulfill_call (
  std::shared_ptr<QPromise<zrythm::mcp::CallToolResult>> completion,
  zrythm::mcp::CallToolResult                            result)
{
  completion->addResult (std::move (result));
  completion->finish ();
}

void
McpWorkerController::push_journal_entry (nlohmann::json entry)
{
  journal_->push (std::move (entry));
}

void
McpWorkerController::set_jobs (std::vector<nlohmann::json> jobs)
{
  jobs_->set_jobs (std::move (jobs));
}

McpWorkerThread::McpWorkerThread (
  McpDispatchFn               dispatch_fn,
  McpWorkerController::Config config)
{
  thread_ = std::make_unique<QThread> ();
  worker_ = new McpWorkerController (std::move (dispatch_fn));
  worker_->moveToThread (thread_.get ());
  // The worker's objects (sockets, notifiers) belong to the worker thread;
  // deleting it there while the thread finishes avoids cross-thread QObject
  // destruction.
  QObject::connect (
    thread_.get (), &QThread::finished, worker_, &QObject::deleteLater);
  // Queued before the thread starts, so the server starts when the thread's
  // event loop runs.
  QMetaObject::invokeMethod (
    worker_,
    [worker = worker_, worker_config = std::move (config)] () mutable {
      worker->start_server (std::move (worker_config));
    },
    Qt::QueuedConnection);
  thread_->start ();
}

McpWorkerThread::~McpWorkerThread ()
{
  // Queued after the results of the calls that the main thread dispatched,
  // so the thread answers them before it ends.
  QMetaObject::invokeMethod (
    worker_, &McpWorkerController::stop_server, Qt::QueuedConnection);
  thread_->wait ();
}

} // namespace zrythm::frontends::mcp
