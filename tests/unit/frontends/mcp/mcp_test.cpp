// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <memory>
#include <ranges>
#include <regex>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "dsp/transport.h"
#include "frontends/mcp/mcp_service.h"
#include "frontends/mcp/mcp_tool_catalog.h"
#include "structure/project/port_connections_manager.h"
#include "structure/tracks/channel_send_routing.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/track_routing.h"
#include "structure/tracks/tracklist.h"
#include "undo/undo_stack.h"
#include "utils/composite_object_registry.h"
#include "utils/object_registry.h"
#include "utils/utf8_string.h"

#include <QFuture>
#include <QHostAddress>
#include <QMetaObject>
#include <QPromise>
#include <QSignalSpy>
#include <QTcpServer>

#include "helpers/arranger_object_parts.h"
#include "helpers/job_helpers.h"
#include "helpers/mcp_http_test_client.h"
#include "helpers/scoped_env_var.h"
#include "helpers/scoped_qcoreapplication.h"

#include "operations/app_operations.h"
#include "operations/builtin_operations.h"
#include "operations/job.h"
#include "operations/job_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include "operations/project_operations.h"
#include "operations/transaction_operations.h"
#include "operations/typed_operation.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::frontends::mcp
{

namespace
{
namespace http_test = zrythm::mcp::test;

/** The JSON report in the first text block of a tool call result. */
nlohmann::json
report_of (const nlohmann::json &result)
{
  const auto text = result.at ("content").at (0).at ("text").get<std::string> ();
  const auto report = nlohmann::json::parse (text, nullptr, false);
  EXPECT_FALSE (report.is_discarded ()) << text;
  return report;
}

/** Whether @p text is made of lowercase hex characters only. */
bool
is_lowercase_hex (const QString &text)
{
  return std::ranges::all_of (text, [] (QChar c) {
    return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f');
  });
}
} // namespace

class McpFrontendTest
    : public ::testing::Test,
      public test_helpers::ScopedQCoreApplication
{
protected:
  void SetUp () override
  {
    // error_occurred carries McpStartError without a worker that
    // registers it.
    qRegisterMetaType<McpStartError> ();

    singleton_tracks_ = std::make_unique<structure::tracks::SingletonTracks> ();
    track_collection_ =
      std::make_unique<structure::tracks::TrackCollection> (registry_);
    track_routing_ =
      std::make_unique<structure::tracks::TrackRouting> (registry_);
    channel_send_routing_ = std::make_unique<
      structure::tracks::ChannelSendRouting> (*track_collection_);

    structure::tracks::FinalTrackDependencies factory_deps = {
      tempo_map_wrapper_,
      registry_,
      {},
      registry_,
    };
    track_factory_ = std::make_unique<structure::tracks::TrackFactory> (
      [factory_deps] () -> structure::tracks::FinalTrackDependencies {
        return factory_deps;
      });

    undo_stack_ = std::make_unique<undo::UndoStack> (
      [] (utils::InplaceCallback callback, auto) { callback (); });

    for (
      const auto type :
      { structure::tracks::Track::Type::Master,
        structure::tracks::Track::Type::Chord,
        structure::tracks::Track::Type::Marker })
      {
        auto ref = track_factory_->create_empty_track (type);
        switch (type)
          {
          case structure::tracks::Track::Type::Master:
            singleton_tracks_->setMasterTrack (
              ref.get_object_as<structure::tracks::MasterTrack> ());
            break;
          case structure::tracks::Track::Type::Chord:
            singleton_tracks_->setChordTrack (
              ref.get_object_as<structure::tracks::ChordTrack> ());
            break;
          case structure::tracks::Track::Type::Marker:
            singleton_tracks_->setMarkerTrack (
              ref.get_object_as<structure::tracks::MarkerTrack> ());
            break;
          default:
            break;
          }
        track_collection_->add_track (ref);
      }

    transport_config_ = {
      .return_to_cue_on_pause_ = [] { return false; },
      .metronome_countin_bars_ = [] { return 0; },
      .recording_preroll_bars_ = [] { return 0; },
    };
    transport_ =
      std::make_unique<dsp::Transport> (tempo_map_wrapper_, transport_config_);

    port_connections_manager_ =
      std::make_unique<structure::project::PortConnectionsManager> ();
    arranger_parts_ = std::make_unique<test_helpers::ArrangerObjectParts> (
      tempo_map_wrapper_, registry_, *track_collection_);
    environment_ = std::make_unique<operations::OperationEnvironment> (
      composite_registry_, registry_, *undo_stack_, *track_collection_,
      *track_factory_, *track_routing_, *channel_send_routing_,
      *singleton_tracks_, *port_connections_manager_,
      arranger_parts_->arranger_object_factory (),
      arranger_parts_->tempo_object_manager (), tempo_map_wrapper_,
      arranger_parts_->scenes (), transport_.get ());

    register_builtin_operations (operation_registry_);
    dispatcher_ = std::make_unique<operations::OperationDispatcher> (
      operation_registry_, *environment_);
  }

  /** Starts the endpoint with the given tokens and waits for it. */
  void start_service (const QList<McpToken> &tokens, quint16 port)
  {
    McpServiceConfig config;
    config.enabled = true;
    config.port = int (port);
    config.tokens = tokens;
    service_ = std::make_unique<McpService> (
      operation_registry_, *dispatcher_, *undo_stack_);
    QSignalSpy started (service_.get (), &McpService::started);
    service_->apply_config (config);
    ASSERT_TRUE (started.wait (10000)) << "the endpoint did not start";
  }

  /** A configuration that enables the endpoint on @p port with one
   * token. */
  static McpServiceConfig enabled_config (int port)
  {
    McpServiceConfig config;
    config.enabled = true;
    config.port = port;
    config.tokens = { McpToken::from_secret (
      QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret")) };
    return config;
  }

  structure::tracks::Track * add_audio_track ()
  {
    auto ref =
      track_factory_->create_empty_track<structure::tracks::AudioTrack> ();
    auto * track = ref.get ();
    track_collection_->add_track (ref);
    return track;
  }

  /**
   * Starts a job of a project save whose work runs until @p promise
   * ends, and returns the job as the tracker holds it after the start.
   */
  operations::Job start_job (QPromise<QString> &promise)
  {
    promise.start ();
    return environment_->jobs ().start (
      operations::OperationId{ "project", "save" },
      operations::OperationReport{}, promise.future ());
  }

  /** The record of @p job in the state @p state, as the jobs resource
   * holds it. */
  static nlohmann::json
  record_of (const operations::Job &job, std::string_view state)
  {
    return nlohmann::json{
      { "id",    job.id   },
      { "kind",  job.kind },
      { "state", state    }
    };
  }

  /**
   * Reads the resource @p uri in the stateless revision and returns
   * the JSON object in its text. Records a failure and returns null
   * when the endpoint did not answer a read. The value is discarded
   * when the text is not JSON.
   */
  static nlohmann::json read_resource (
    http_test::McpHttpClient &client,
    const QByteArray         &token,
    const std::string_view    uri)
  {
    const auto response = client.send (
      http_test::McpHttpClient::Request{
    }
        .json_body (
          http_test::rpc_request (
            1, "resources/read",
            http_test::stateless_params ({ { "uri", std::string (uri) } })))
        .stateless ("resources/read", uri)
        .bearer (token));
    EXPECT_EQ (response.status, 200) << response.body.toStdString ();
    const auto envelope = response.json ();
    if (!envelope.is_object () || !envelope.contains ("result"))
      {
        ADD_FAILURE ()
          << "the read of " << uri
          << " failed: " << response.body.toStdString ();
        return nlohmann::json ();
      }
    const auto contents =
      envelope.at ("result").value ("contents", nlohmann::json ());
    if (!contents.is_array () || contents.empty ())
      {
        ADD_FAILURE ()
          << "the endpoint returned no contents for " << uri << ":\n"
          << response.body.toStdString ();
        return nlohmann::json ();
      }
    const auto text = contents.at (0).at ("text").get<std::string> ();
    const auto object = nlohmann::json::parse (text, nullptr, false);
    EXPECT_FALSE (object.is_discarded ()) << text;
    return object;
  }

  /**
   * Starts a session in the legacy revision on the endpoint that @p
   * client reaches. The requests carry @p token. Returns the id of the
   * session. Records a failure and returns an empty id when the
   * endpoint opened no session.
   */
  static QByteArray
  open_legacy_session (http_test::McpHttpClient &client, const QByteArray &token)
  {
    const nlohmann::json params{
      { "protocolVersion", "2025-11-25"                               },
      { "capabilities",    nlohmann::json::object ()                  },
      { "clientInfo",      { { "name", "test" }, { "version", "1" } } }
    };
    const auto initialize = client.send (
      http_test::McpHttpClient::Request{}
        .json_body (http_test::rpc_request (1, "initialize", params))
        .bearer (token));
    const auto session_id = initialize.header ("Mcp-Session-Id");
    if (initialize.status != 200 || session_id.isEmpty ())
      {
        ADD_FAILURE ()
          << "the endpoint opened no legacy session:\n"
          << initialize.body.toStdString ();
        return {};
      }

    const auto initialized = client.send (
      http_test::McpHttpClient::Request{}
        .json_body (http_test::rpc_notification ("notifications/initialized"))
        .session (session_id)
        .bearer (token));
    EXPECT_EQ (initialized.status, 202);
    return session_id;
  }

  /**
   * Subscribes the legacy session @p session_id to the resource @p uri
   * on a stream of its own, and returns the stream. Records a failure
   * and returns null when the subscription failed.
   */
  static std::unique_ptr<http_test::McpHttpClient::Stream>
  open_legacy_subscription (
    http_test::McpHttpClient &client,
    const QByteArray         &token,
    const QByteArray         &session_id,
    std::string_view          uri)
  {
    auto stream = client.open_stream (
      http_test::McpHttpClient::Request{ .method = "GET" }
        .accept ("text/event-stream")
        .session (session_id)
        .bearer (token));
    EXPECT_EQ (stream->response ().status, 200);

    const nlohmann::json params{
      { "uri", std::string (uri) }
    };
    const auto subscribe = client.send (
      http_test::McpHttpClient::Request{}
        .json_body (http_test::rpc_request (2, "resources/subscribe", params))
        .session (session_id)
        .bearer (token));
    const auto answer = subscribe.json ();
    // A JSON-RPC error travels in a 200 answer in this revision.
    if (
      subscribe.status != 200 || !answer.is_object ()
      || answer.contains ("error"))
      {
        ADD_FAILURE ()
          << "the subscription to " << uri << " failed:\n"
          << subscribe.body.toStdString ();
        return nullptr;
      }
    return stream;
  }

  /**
   * Sends a tools/call in the stateless revision and returns the result
   * that the server sent.
   */
  static nlohmann::json stateless_call (
    http_test::McpHttpClient &client,
    const QByteArray         &token,
    int                       id,
    const std::string_view    tool,
    nlohmann::json            arguments = nlohmann::json::object ())
  {
    const auto response = client.send (
      http_test::McpHttpClient::Request{
    }
        .json_body (
          http_test::rpc_request (
            id, "tools/call",
            http_test::stateless_params (
              { { "name", std::string (tool) },
                { "arguments", std::move (arguments) } })))
        .stateless ("tools/call", tool)
        .bearer (token));
    EXPECT_EQ (response.status, 200) << response.body.toStdString ();
    return response.json ().value ("result", nlohmann::json ());
  }

  static std::string uuid_of (const structure::tracks::Track &track)
  {
    return std::string (
      utils::Utf8String::from_qstring (
        type_safe::get (track.get_uuid ()).toString (QUuid::WithoutBraces))
        .view ());
  }

  // Explicit constructors: direct brace-init is the only valid form.
  dsp::TempoMap                  tempo_map_{ units::sample_rate (44100.0) };
  dsp::TempoMapWrapper           tempo_map_wrapper_{ tempo_map_ };
  utils::ObjectRegistry          registry_;
  utils::ObjectRegistry          app_registry_;
  utils::CompositeObjectRegistry composite_registry_ = {
    registry_, app_registry_
  };

  std::unique_ptr<structure::tracks::SingletonTracks>    singleton_tracks_;
  std::unique_ptr<structure::tracks::TrackCollection>    track_collection_;
  std::unique_ptr<structure::tracks::TrackRouting>       track_routing_;
  std::unique_ptr<structure::tracks::ChannelSendRouting> channel_send_routing_;
  std::unique_ptr<structure::tracks::TrackFactory>       track_factory_;
  std::unique_ptr<structure::project::PortConnectionsManager>
                                                     port_connections_manager_;
  std::unique_ptr<undo::UndoStack>                   undo_stack_;
  dsp::Transport::ConfigProvider                     transport_config_;
  std::unique_ptr<dsp::Transport>                    transport_;
  std::unique_ptr<test_helpers::ArrangerObjectParts> arranger_parts_;
  std::unique_ptr<operations::OperationEnvironment>  environment_;
  operations::OperationRegistry                      operation_registry_;
  std::unique_ptr<operations::OperationDispatcher>   dispatcher_;

  /** Declared last so the endpoint stops before the state it touches. */
  std::unique_ptr<McpService> service_;
};

// ============================================================================
// Configuration parsing
// ============================================================================

TEST_F (McpFrontendTest, TokenEntryParsing)
{
  const auto full_token = McpToken::from_secret (
    QStringLiteral ("studio"), McpGrant::Full, QStringLiteral ("hunter2"));
  const auto query_token = McpToken::from_secret (
    QStringLiteral ("read-only"), McpGrant::Query, QStringLiteral ("hunter3"));
  const auto entries = QStringList{
    QStringLiteral ("studio|full|%1").arg (full_token.sha256_hex),
    QStringLiteral ("read-only|query|%1").arg (query_token.sha256_hex),
    QStringLiteral ("bad-entry"),
    QStringLiteral ("studio|full|nothex"),
    QStringLiteral ("studio|full|%1").arg (QString (64, u'x')),
    // The same secret as the studio entry: the duplicate is dropped.
    QStringLiteral ("clone|query|%1").arg (full_token.sha256_hex),
  };
  const auto parsed = parse_token_entries (entries);
  ASSERT_EQ (parsed.size (), 2);
  EXPECT_EQ (parsed.at (0).name, QStringLiteral ("studio"));
  EXPECT_EQ (parsed.at (0).grant, McpGrant::Full);
  EXPECT_EQ (parsed.at (1).name, QStringLiteral ("read-only"));
  EXPECT_EQ (parsed.at (1).grant, McpGrant::Query);
}

TEST_F (McpFrontendTest, EnvironmentConfig)
{
  // Unsets the variables on any exit, including assertion failures.
  struct EnvReset
  {
    ~EnvReset ()
    {
      qunsetenv ("ZRYTHM_MCP_TOKEN");
      qunsetenv ("ZRYTHM_MCP_PORT");
    }
  } env_reset;

  qputenv ("ZRYTHM_MCP_TOKEN", QByteArray ("ci:full:hunter2"));
  qputenv ("ZRYTHM_MCP_PORT", QByteArray ("8123"));
  const auto config = mcp_config_from_environment ();
  ASSERT_TRUE (config.has_value ());
  EXPECT_TRUE (config->enabled);
  EXPECT_EQ (config->port, 8123);
  ASSERT_EQ (config->tokens.size (), 1);
  EXPECT_EQ (config->tokens.at (0).name, QStringLiteral ("ci"));
  EXPECT_EQ (config->tokens.at (0).grant, McpGrant::Full);
  EXPECT_EQ (
    config->tokens.at (0).sha256_hex,
    McpToken::from_secret (
      QStringLiteral ("ci"), McpGrant::Full, QStringLiteral ("hunter2"))
      .sha256_hex);

  // A malformed specification is authoritative: it disables the
  // endpoint instead of falling back to the settings configuration.
  qputenv ("ZRYTHM_MCP_TOKEN", QByteArray ("ci:full:"));
  const auto empty_secret = mcp_config_from_environment ();
  ASSERT_TRUE (empty_secret.has_value ());
  EXPECT_FALSE (empty_secret->enabled);

  qputenv ("ZRYTHM_MCP_TOKEN", QByteArray ("ci:notagrant:hunter2"));
  const auto bad_grant = mcp_config_from_environment ();
  ASSERT_TRUE (bad_grant.has_value ());
  EXPECT_FALSE (bad_grant->enabled);

  qputenv ("ZRYTHM_MCP_TOKEN", QByteArray ("ci:full:hunter2"));
  qputenv ("ZRYTHM_MCP_PORT", QByteArray ("-1"));
  const auto bad_port = mcp_config_from_environment ();
  ASSERT_TRUE (bad_port.has_value ());
  EXPECT_FALSE (bad_port->enabled);

  // The port 0 lets the system choose the port.
  qputenv ("ZRYTHM_MCP_PORT", QByteArray ("0"));
  const auto chosen_port = mcp_config_from_environment ();
  ASSERT_TRUE (chosen_port.has_value ());
  EXPECT_TRUE (chosen_port->enabled);
  EXPECT_EQ (chosen_port->port, 0);

  qunsetenv ("ZRYTHM_MCP_TOKEN");
  qunsetenv ("ZRYTHM_MCP_PORT");
  EXPECT_FALSE (mcp_config_from_environment ().has_value ());
}

// ZRYTHM_MCP_TOKEN holds its tokens separated by ';'. A malformed entry
// and a secret that two entries share disable the endpoint.
TEST_F (McpFrontendTest, EnvironmentConfigWithSeveralTokens)
{
  // Restores the variable on any exit, including assertion failures.
  test_helpers::ScopedEnvVar token_guard ("ZRYTHM_MCP_TOKEN");

  qputenv (
    "ZRYTHM_MCP_TOKEN", QByteArray ("editor:full:hunter2;viewer:query:hunter3"));
  const auto config = mcp_config_from_environment ();
  ASSERT_TRUE (config.has_value ());
  EXPECT_TRUE (config->enabled);
  EXPECT_EQ (
    config->tokens,
    (QList<McpToken>{
      McpToken::from_secret (
        QStringLiteral ("editor"), McpGrant::Full, QStringLiteral ("hunter2")),
      McpToken::from_secret (
        QStringLiteral ("viewer"), McpGrant::Query,
        QStringLiteral ("hunter3")) }));
  EXPECT_EQ (mcp_environment_override (), McpEnvironmentOverride::Active);

  for (
    const auto &spec :
    { QByteArray ("editor:full:hunter2;viewer:query"),
      QByteArray ("editor:full:hunter2;"), QByteArray (";editor:full:hunter2"),
      // The same secret in two entries
      QByteArray ("editor:full:hunter2;viewer:query:hunter2") })
    {
      qputenv ("ZRYTHM_MCP_TOKEN", spec);
      const auto malformed = mcp_config_from_environment ();
      ASSERT_TRUE (malformed.has_value ()) << spec.constData ();
      EXPECT_FALSE (malformed->enabled) << spec.constData ();
      EXPECT_EQ (mcp_environment_override (), McpEnvironmentOverride::Malformed)
        << spec.constData ();
    }
}

TEST_F (McpFrontendTest, EnvironmentOverride)
{
  // Restores the variables on any exit, including assertion failures.
  test_helpers::ScopedEnvVar token_guard ("ZRYTHM_MCP_TOKEN");
  test_helpers::ScopedEnvVar port_guard ("ZRYTHM_MCP_PORT");

  qunsetenv ("ZRYTHM_MCP_TOKEN");
  qunsetenv ("ZRYTHM_MCP_PORT");
  EXPECT_EQ (mcp_environment_override (), McpEnvironmentOverride::None);

  qputenv ("ZRYTHM_MCP_TOKEN", QByteArray ("ci:full:hunter2"));
  EXPECT_EQ (mcp_environment_override (), McpEnvironmentOverride::Active);
  qputenv ("ZRYTHM_MCP_PORT", QByteArray ("8123"));
  EXPECT_EQ (mcp_environment_override (), McpEnvironmentOverride::Active);

  qputenv ("ZRYTHM_MCP_PORT", QByteArray ("70000"));
  EXPECT_EQ (mcp_environment_override (), McpEnvironmentOverride::Malformed);
  qunsetenv ("ZRYTHM_MCP_PORT");
  qputenv ("ZRYTHM_MCP_TOKEN", QByteArray ("ci:full:"));
  EXPECT_EQ (mcp_environment_override (), McpEnvironmentOverride::Malformed);
}

// ============================================================================
// Token creation and entry writing
// ============================================================================

TEST_F (McpFrontendTest, TokenEntriesRoundTrip)
{
  QList<McpToken> tokens;
  ASSERT_TRUE (
    add_token (tokens, QStringLiteral ("Studio Desk"), McpGrant::Full)
      .has_value ());
  ASSERT_TRUE (
    add_token (tokens, QStringLiteral ("Café"), McpGrant::Query).has_value ());
  tokens.append (
    McpToken::from_secret (
      QStringLiteral ("laptop:browser"), McpGrant::Control,
      QStringLiteral ("typed-secret")));

  const auto entries = write_token_entries (tokens);
  ASSERT_EQ (entries.size (), tokens.size ());
  EXPECT_EQ (parse_token_entries (entries), tokens);

  EXPECT_EQ (
    entries.front (),
    QStringLiteral ("Studio Desk|full|%1").arg (tokens.front ().sha256_hex));
  EXPECT_EQ (write_token_entries (parse_token_entries (entries)), entries);
}

TEST_F (McpFrontendTest, AddTokenRejectsInvalidNames)
{
  QList<McpToken> tokens;
  ASSERT_TRUE (
    add_token (tokens, QStringLiteral ("studio"), McpGrant::Full).has_value ());
  const auto before = tokens;

  const auto rejected = std::array{
    std::pair{ QString (),                 TokenRejection::EmptyName             },
    std::pair{ QStringLiteral ("   "),     TokenRejection::EmptyName             },
    std::pair{ QStringLiteral ("a|b"),     TokenRejection::ForbiddenCharacter    },
    std::pair{ QStringLiteral ("a:b"),     TokenRejection::ForbiddenCharacter    },
    std::pair{
              QStringLiteral (" studio"),  TokenRejection::SurroundingWhitespace },
    std::pair{
              QStringLiteral ("studio\t"), TokenRejection::SurroundingWhitespace },
  };
  for (const auto &[name, rejection] : rejected)
    {
      const auto result = add_token (tokens, name, McpGrant::Query);
      ASSERT_FALSE (result.has_value ());
      EXPECT_EQ (result.error (), rejection);
      EXPECT_EQ (tokens, before);
      EXPECT_EQ (validate_new_token_name (tokens, name).error (), rejection);
    }
}

TEST_F (McpFrontendTest, AddTokenRejectsDuplicateName)
{
  QList<McpToken> tokens;
  ASSERT_TRUE (
    add_token (tokens, QStringLiteral ("studio"), McpGrant::Full).has_value ());

  const auto duplicate =
    add_token (tokens, QStringLiteral ("studio"), McpGrant::Query);
  ASSERT_FALSE (duplicate.has_value ());
  EXPECT_EQ (duplicate.error (), TokenRejection::DuplicateName);
  ASSERT_EQ (tokens.size (), 1);
  EXPECT_EQ (tokens.front ().grant, McpGrant::Full);

  // Names compare case-sensitively.
  EXPECT_TRUE (
    add_token (tokens, QStringLiteral ("Studio"), McpGrant::Query).has_value ());
}

TEST_F (McpFrontendTest, AddTokenReturnsTheSecretItHashes)
{
  QList<McpToken> tokens;
  const auto secret = add_token (tokens, QStringLiteral ("one"), McpGrant::Full);
  const auto other = add_token (tokens, QStringLiteral ("two"), McpGrant::Query);
  ASSERT_TRUE (secret.has_value ());
  ASSERT_TRUE (other.has_value ());
  EXPECT_NE (*secret, *other);

  for (const auto &value : { *secret, *other })
    {
      EXPECT_EQ (value.size (), 64);
      EXPECT_TRUE (is_lowercase_hex (value));
    }
  ASSERT_EQ (tokens.size (), 2);
  EXPECT_EQ (
    McpToken::from_secret (QStringLiteral ("one"), McpGrant::Full, *secret),
    tokens.front ());
  EXPECT_EQ (
    McpToken::from_secret (QStringLiteral ("two"), McpGrant::Query, *other),
    tokens.back ());
}

TEST_F (McpFrontendTest, GeneratedSecretAuthenticates)
{
  QList<McpToken> tokens;
  const auto      secret =
    add_token (tokens, QStringLiteral ("generated"), McpGrant::Full);
  ASSERT_TRUE (secret.has_value ());

  const auto port = http_test::McpHttpClient::pick_free_port ();
  start_service (tokens, port);

  http_test::McpHttpClient client (port);
  const auto               response = client.send (
    http_test::McpHttpClient::Request{}
      .json_body (
        http_test::rpc_request (
          1, "tools/list",
          http_test::stateless_params (nlohmann::json::object ())))
      .stateless ("tools/list")
      .bearer (secret->toUtf8 ()));
  EXPECT_EQ (response.status, 200) << response.body.toStdString ();

  http_test::McpHttpClient anonymous (port);
  const auto               unauthenticated = anonymous.send (
    http_test::McpHttpClient::Request{}
      .json_body (
        http_test::rpc_request (
          2, "tools/list",
          http_test::stateless_params (nlohmann::json::object ())))
      .stateless ("tools/list"));
  EXPECT_EQ (unauthenticated.status, 401);
}

TEST_F (McpFrontendTest, McpPortRange)
{
  EXPECT_TRUE (is_valid_mcp_port (0));
  EXPECT_TRUE (is_valid_mcp_port (1));
  EXPECT_TRUE (is_valid_mcp_port (65535));
  EXPECT_FALSE (is_valid_mcp_port (65536));
  EXPECT_FALSE (is_valid_mcp_port (-1));
}

// ============================================================================
// Tool publication
// ============================================================================

TEST_F (McpFrontendTest, ToolCatalogMatchesRegistry)
{
  const auto catalog = make_tool_catalog (operation_registry_);
  ASSERT_TRUE (catalog.has_value ()) << catalog.error ();
  ASSERT_EQ (catalog->tools.size (), operation_registry_.operations ().size ());

  for (const auto &operation : operation_registry_.operations ())
    {
      const auto tool_name = mcp_tool_name (operation.id ());
      const auto entry = catalog->by_name.find (tool_name);
      ASSERT_NE (entry, catalog->by_name.end ())
        << "missing catalog entry for " << operation.id ().to_string ();
      EXPECT_EQ (entry->second.id, operation.id ());
      EXPECT_EQ (entry->second.kind, operation.kind ());
      EXPECT_EQ (
        entry->second.requires_expected_revision,
        operation.requires_expected_revision ());

      const auto tool = std::ranges::find_if (
        catalog->tools, [&tool_name] (const zrythm::mcp::Tool &candidate) {
          return candidate.name () == tool_name;
        });
      ASSERT_NE (tool, catalog->tools.end ());
      // The server publishes the definition the registry builds for the
      // tool name.
      EXPECT_EQ (tool->to_json (), operation.tool_definition (tool_name))
        << tool_name;
    }
}

TEST_F (McpFrontendTest, ToolsThatNeedARevisionListItAsRequired)
{
  const auto catalog = make_tool_catalog (operation_registry_);
  ASSERT_TRUE (catalog.has_value ()) << catalog.error ();
  for (const auto &tool : catalog->tools)
    {
      const auto  definition = tool.to_json ();
      const auto &required = definition.at ("inputSchema").at ("required");
      const auto  needs_revision =
        operation_registry_.find (catalog->by_name.at (tool.name ()).id)
          ->requires_expected_revision ();
      // A tool of an operation that requires the revision lists it as
      // required; the other tools do not list it.
      EXPECT_EQ (
        std::ranges::find (required, "expected_revision") != required.end (),
        needs_revision)
        << tool.name ();
    }
}

TEST_F (McpFrontendTest, ToolNamesFollowTheClientContract)
{
  const auto catalog = make_tool_catalog (operation_registry_);
  ASSERT_TRUE (catalog.has_value ()) << catalog.error ();
  ASSERT_FALSE (catalog->tools.empty ());
  EXPECT_EQ (mcp_tool_name ({ "track", "set_name" }), "track_set_name");

  // The function-calling name rules of MCP clients: a lowercase letter,
  // then lowercase letters, digits or underscores, at most 64 characters.
  const std::regex client_name_pattern (R"(^[a-z][a-z0-9_]*$)");
  auto             names = std::set<std::string>{};
  for (const auto &tool : catalog->tools)
    {
      const auto &name = tool.name ();
      EXPECT_TRUE (std::regex_match (name, client_name_pattern)) << name;
      EXPECT_LE (name.size (), kMaxToolNameLength) << name;
      EXPECT_TRUE (names.insert (name).second) << "duplicate tool name " << name;
    }
}

TEST_F (McpFrontendTest, ToolCatalogRefusesAToolNameOverTheLimit)
{
  const std::string             long_function (kMaxToolNameLength, 'a');
  const operations::OperationId long_id{ "track", long_function };
  operations::OperationRegistry registry;
  registry.register_operation (
    operations::Operation (
      operations::TypedOperation (
        operations::OperationKind::Query, long_id, "A query with a long name",
        std::array<operations::ParamSpec, 1>{ { { "name", "A name" } } },
        "Returns nothing.",
        [] (operations::OperationContext &ctx, operations::StringParam<1, 128>)
          -> operations::OperationReport { return ctx.applied (); })));

  const auto catalog = make_tool_catalog (registry);

  ASSERT_FALSE (catalog.has_value ());
  EXPECT_NE (catalog.error ().find (mcp_tool_name (long_id)), std::string::npos);
}

// A tool needs the grant of its operation's kind; app.quit,
// project.load, project.save_as, app.run_script and the transaction
// operations need the full grant
TEST_F (McpFrontendTest, ToolCatalogNamesTheGrantEachToolNeeds)
{
  const auto catalog = make_tool_catalog (operation_registry_);
  ASSERT_TRUE (catalog.has_value ()) << catalog.error ();
  for (const auto &operation : operation_registry_.operations ())
    {
      const bool needs_the_full_grant =
        operation.id () == operations::kAppQuitId
        || operation.id () == operations::kProjectLoadId
        || operation.id () == operations::kProjectSaveAsId
        || operation.id () == operations::kAppRunScriptId
        || operation.id () == operations::kTransactionBeginId
        || operation.id () == operations::kTransactionCommitId
        || operation.id () == operations::kTransactionAbortId;
      const auto expected =
        needs_the_full_grant
          ? McpGrant::Full
          : grant_required_by (operation.kind ());
      EXPECT_EQ (
        catalog->by_name.at (mcp_tool_name (operation.id ())).required_grant,
        expected)
        << operation.id ().to_string ();
    }
  ASSERT_NE (operation_registry_.find (operations::kAppQuitId), nullptr);
  EXPECT_EQ (catalog->by_name.at ("app_quit").required_grant, McpGrant::Full);
  ASSERT_NE (operation_registry_.find (operations::kProjectLoadId), nullptr);
  EXPECT_EQ (
    catalog->by_name.at ("project_load").required_grant, McpGrant::Full);
  ASSERT_NE (operation_registry_.find (operations::kProjectSaveAsId), nullptr);
  EXPECT_EQ (
    catalog->by_name.at ("project_save_as").required_grant, McpGrant::Full);
  ASSERT_NE (operation_registry_.find (operations::kJobGetId), nullptr);
  EXPECT_EQ (catalog->by_name.at ("job_get").required_grant, McpGrant::Query);
  ASSERT_NE (operation_registry_.find (operations::kJobListId), nullptr);
  EXPECT_EQ (catalog->by_name.at ("job_list").required_grant, McpGrant::Query);
  EXPECT_EQ (
    catalog->by_name.at ("project_save").required_grant, McpGrant::Control);
  for (
    const auto &tool_name :
    std::array{ "transaction_begin", "transaction_commit", "transaction_abort" })
    {
      ASSERT_NE (catalog->by_name.find (tool_name), catalog->by_name.end ())
        << tool_name;
      EXPECT_EQ (catalog->by_name.at (tool_name).required_grant, McpGrant::Full)
        << tool_name;
    }
}

// The description of a tool states what the operation does, then what
// its applied report holds in its result
TEST_F (McpFrontendTest, ToolDescriptionStatesTheSummaryAndTheResult)
{
  const auto * set_name =
    operation_registry_.find (operations::OperationId{ "track", "set_name" });
  ASSERT_NE (set_name, nullptr);
  EXPECT_EQ (
    set_name->tool_definition ("track_set_name").at ("description"),
    "Rename a track. Returns nothing.");
  for (const auto &operation : operation_registry_.operations ())
    {
      const auto description =
        operation.tool_definition (mcp_tool_name (operation.id ()))
          .at ("description")
          .get<std::string> ();
      EXPECT_TRUE (description.ends_with (operation.result_description ()))
        << operation.id ().to_string ();
    }
}

TEST_F (McpFrontendTest, GrantsCoverTheGrantsBelowThem)
{
  EXPECT_TRUE (grant_covers (McpGrant::Query, McpGrant::Query));
  EXPECT_FALSE (grant_covers (McpGrant::Query, McpGrant::Control));
  EXPECT_FALSE (grant_covers (McpGrant::Query, McpGrant::Full));
  EXPECT_TRUE (grant_covers (McpGrant::Control, McpGrant::Query));
  EXPECT_TRUE (grant_covers (McpGrant::Control, McpGrant::Control));
  EXPECT_FALSE (grant_covers (McpGrant::Control, McpGrant::Full));
  EXPECT_TRUE (grant_covers (McpGrant::Full, McpGrant::Query));
  EXPECT_TRUE (grant_covers (McpGrant::Full, McpGrant::Control));
  EXPECT_TRUE (grant_covers (McpGrant::Full, McpGrant::Full));
}

// ============================================================================
// Worker lifecycle
// ============================================================================

TEST_F (McpFrontendTest, WorkerRefusesTokenlessStartAndKeepsJournalEntries)
{
  McpWorkerController worker ([] (const McpDispatchRequest &) { });
  QSignalSpy          errors (&worker, &McpWorkerController::server_error);
  QSignalSpy          started (&worker, &McpWorkerController::server_started);

  // An empty token map refuses to start instead of serving
  // unauthenticated callers.
  McpWorkerController::Config config;
  worker.start_server (config);
  EXPECT_EQ (errors.size (), 1);
  EXPECT_EQ (
    errors.at (0).at (1).value<McpStartError> (), McpStartError::NoToken);
  EXPECT_EQ (started.size (), 0);

  // Journal entries that arrive while no server exists are kept.
  worker.push_journal_entry (
    {
      { "revision", 1      },
      { "kind",     "push" }
  });
  worker.push_journal_entry (
    {
      { "revision", 2      },
      { "kind",     "undo" }
  });

  const auto port = http_test::McpHttpClient::pick_free_port ();
  config.port = port;
  config.tokens.insert (
    McpToken::from_secret (
      QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret"))
      .sha256_hex,
    TokenIdentity{
      .grant = McpGrant::Full,
      .caller = operations::make_caller ("the test client") });
  config.catalog = std::move (*make_tool_catalog (operation_registry_));
  worker.start_server (std::move (config));
  EXPECT_EQ (started.size (), 1);

  // Both entries are served once the server runs.
  http_test::McpHttpClient client (port);
  const auto               response = client.send (
    http_test::McpHttpClient::Request{
  }
      .json_body (
        http_test::rpc_request (
          1, "resources/read",
          http_test::stateless_params ({ { "uri", "zrythm://journal" } })))
      .stateless ("resources/read", "zrythm://journal")
      .bearer ("full-secret"));
  ASSERT_EQ (response.status, 200) << response.body.toStdString ();
  const auto text =
    response.json ()
      .at ("result")
      .at ("contents")
      .at (0)
      .at ("text")
      .get<std::string> ();
  const auto entries = nlohmann::json::parse (text).at ("entries");
  ASSERT_EQ (entries.size (), 2);
  EXPECT_EQ (entries.at (0).at ("revision"), 1);
  EXPECT_EQ (entries.at (1).at ("kind"), "undo");
}

// The worker keeps the jobs it gets while no server exists and serves
// them once the server runs
TEST_F (McpFrontendTest, WorkerKeepsTheJobsItGetsBeforeTheServerExists)
{
  McpWorkerController worker ([] (const McpDispatchRequest &) { });
  QSignalSpy          started (&worker, &McpWorkerController::server_started);

  const nlohmann::json job{
    { "id",    "6f1c0b7a-3d8e-4f2a-9b1c-0d5e7a9c2b41" },
    { "kind",  "project.save"                         },
    { "state", "succeeded"                            }
  };
  worker.set_jobs ({ job });

  McpWorkerController::Config config;
  config.port = http_test::McpHttpClient::pick_free_port ();
  config.tokens.insert (
    McpToken::from_secret (
      QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret"))
      .sha256_hex,
    TokenIdentity{
      .grant = McpGrant::Full,
      .caller = operations::make_caller ("the test client") });
  config.catalog = std::move (*make_tool_catalog (operation_registry_));
  worker.start_server (std::move (config));
  ASSERT_EQ (started.size (), 1);

  // The jobs are served once the server runs.
  http_test::McpHttpClient client (started.at (0).at (0).value<quint16> ());
  const auto resource = read_resource (client, "full-secret", "zrythm://jobs");
  ASSERT_TRUE (resource.is_object ())
    << "the endpoint returned no jobs resource";
  const nlohmann::json expected{
    { "jobs", nlohmann::json::array ({ job }) }
  };
  EXPECT_EQ (resource, expected);
}

TEST_F (McpFrontendTest, WorkerReportsAPortThatIsInUse)
{
  // A second TCP server keeps the port busy for this test.
  QTcpServer holder;
  ASSERT_TRUE (holder.listen (QHostAddress::LocalHost, 0));

  McpWorkerController worker ([] (const McpDispatchRequest &) { });
  QSignalSpy          errors (&worker, &McpWorkerController::server_error);
  QSignalSpy          started (&worker, &McpWorkerController::server_started);
  McpWorkerController::Config config;
  config.port = holder.serverPort ();
  config.tokens.insert (
    McpToken::from_secret (
      QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret"))
      .sha256_hex,
    TokenIdentity{
      .grant = McpGrant::Full,
      .caller = operations::make_caller ("the test client") });
  worker.start_server (std::move (config));
  EXPECT_EQ (errors.size (), 1);
  EXPECT_EQ (
    errors.at (0).at (1).value<McpStartError> (), McpStartError::PortInUse);
  EXPECT_EQ (started.size (), 0);
}

// A configured port 0 makes the system choose the port, and the start
// reports that port
TEST_F (McpFrontendTest, WorkerReportsThePortTheSystemChooses)
{
  McpWorkerController worker ([] (const McpDispatchRequest &) { });
  QSignalSpy          started (&worker, &McpWorkerController::server_started);
  McpWorkerController::Config config;
  config.port = 0;
  config.tokens.insert (
    McpToken::from_secret (
      QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret"))
      .sha256_hex,
    TokenIdentity{
      .grant = McpGrant::Full,
      .caller = operations::make_caller ("the test client") });
  config.catalog = std::move (*make_tool_catalog (operation_registry_));
  worker.start_server (std::move (config));
  ASSERT_EQ (started.size (), 1);
  const auto port = started.at (0).at (0).value<quint16> ();
  ASSERT_GT (port, 0);

  // The reported port is the port the server serves.
  http_test::McpHttpClient client (port);
  const auto               response = client.send (
    http_test::McpHttpClient::Request{}
      .json_body (
        http_test::rpc_request (
          1, "tools/list",
          http_test::stateless_params (nlohmann::json::object ())))
      .stateless ("tools/list")
      .bearer ("full-secret"));
  EXPECT_EQ (response.status, 200) << response.body.toStdString ();
}

// ============================================================================
// Service state
// ============================================================================

TEST_F (McpFrontendTest, ServiceIsOffWhenDisabled)
{
  McpService service (operation_registry_, *dispatcher_, *undo_stack_);
  service.apply_config (McpServiceConfig ());
  EXPECT_EQ (service.state (), McpEndpoint::State::Off);
  EXPECT_TRUE (service.errorText ().isEmpty ());
  EXPECT_FALSE (service.is_running ());
}

TEST_F (McpFrontendTest, ServiceFailsWhenEnabledWithoutAToken)
{
  McpService service (operation_registry_, *dispatcher_, *undo_stack_);
  QSignalSpy errors (&service, &McpService::error_occurred);

  McpServiceConfig config;
  config.enabled = true;
  service.apply_config (config);
  ASSERT_EQ (errors.size (), 1);
  EXPECT_EQ (
    errors.at (0).at (1).value<McpStartError> (), McpStartError::NoToken);
  EXPECT_EQ (service.state (), McpEndpoint::State::Failed);
  EXPECT_FALSE (service.errorText ().isEmpty ());
  EXPECT_FALSE (service.is_running ());
}

TEST_F (McpFrontendTest, ServiceFailsOnAPortThatIsNotAPortNumber)
{
  McpService service (operation_registry_, *dispatcher_, *undo_stack_);
  QSignalSpy errors (&service, &McpService::error_occurred);

  service.apply_config (enabled_config (70000));
  ASSERT_EQ (errors.size (), 1);
  EXPECT_EQ (
    errors.at (0).at (1).value<McpStartError> (), McpStartError::InvalidPort);
  EXPECT_EQ (service.state (), McpEndpoint::State::Failed);
  EXPECT_TRUE (service.errorText ().contains (QStringLiteral ("70000")));
}

// A configured port 0 makes the system choose the port. The endpoint
// reports that port while it listens, and no port after it stops
TEST_F (McpFrontendTest, ServiceReportsThePortTheSystemChoosesWhileItListens)
{
  McpService service (operation_registry_, *dispatcher_, *undo_stack_);
  QSignalSpy started (&service, &McpService::started);
  QSignalSpy errors (&service, &McpService::error_occurred);
  EXPECT_EQ (service.listeningPort (), 0);

  service.apply_config (enabled_config (0));
  ASSERT_TRUE (started.wait (10000)) << "the endpoint did not start";
  EXPECT_TRUE (errors.isEmpty ());
  EXPECT_EQ (service.state (), McpEndpoint::State::Listening);
  EXPECT_TRUE (service.is_running ());
  const auto port = service.listeningPort ();
  ASSERT_GT (port, 0);

  // The reported port is the port the server serves.
  http_test::McpHttpClient client (static_cast<quint16> (port));
  const auto               response = client.send (
    http_test::McpHttpClient::Request{}
      .json_body (
        http_test::rpc_request (
          1, "tools/list",
          http_test::stateless_params (nlohmann::json::object ())))
      .stateless ("tools/list")
      .bearer ("full-secret"));
  EXPECT_EQ (response.status, 200) << response.body.toStdString ();

  // A disabled endpoint reports no port.
  service.apply_config (McpServiceConfig ());
  EXPECT_EQ (service.state (), McpEndpoint::State::Off);
  EXPECT_EQ (service.listeningPort (), 0);
}

TEST_F (McpFrontendTest, ServiceReportsAPortThatIsInUse)
{
  // A second TCP server keeps the port busy for this test.
  QTcpServer holder;
  ASSERT_TRUE (holder.listen (QHostAddress::LocalHost, 0));
  const auto port = holder.serverPort ();

  McpService service (operation_registry_, *dispatcher_, *undo_stack_);
  QSignalSpy errors (&service, &McpService::error_occurred);
  service.apply_config (enabled_config (port));
  ASSERT_TRUE (errors.wait (10000)) << "the endpoint did not report the failure";
  ASSERT_EQ (errors.size (), 1);
  EXPECT_EQ (
    errors.at (0).at (1).value<McpStartError> (), McpStartError::PortInUse);
  EXPECT_EQ (service.state (), McpEndpoint::State::Failed);
  EXPECT_TRUE (service.errorText ().contains (QString::number (port)));
  EXPECT_FALSE (service.is_running ());
}

TEST_F (McpFrontendTest, ServiceListensAfterThePortIsFree)
{
  // A second TCP server keeps the port busy until the endpoint failed.
  QTcpServer holder;
  ASSERT_TRUE (holder.listen (QHostAddress::LocalHost, 0));
  const auto port = holder.serverPort ();

  McpService service (operation_registry_, *dispatcher_, *undo_stack_);
  QSignalSpy errors (&service, &McpService::error_occurred);
  QSignalSpy started (&service, &McpService::started);
  service.apply_config (enabled_config (port));
  ASSERT_TRUE (errors.wait (10000)) << "the endpoint did not report the failure";

  // The same configuration starts the endpoint once the port is free.
  holder.close ();
  service.apply_config (enabled_config (port));
  EXPECT_EQ (service.state (), McpEndpoint::State::Starting);
  ASSERT_TRUE (started.wait (10000)) << "the endpoint did not start";
  EXPECT_EQ (service.state (), McpEndpoint::State::Listening);
  EXPECT_TRUE (service.errorText ().isEmpty ());
}

TEST_F (McpFrontendTest, ServiceForgetsAFailureWhenDisabled)
{
  // A second TCP server keeps the port busy for this test.
  QTcpServer holder;
  ASSERT_TRUE (holder.listen (QHostAddress::LocalHost, 0));

  McpService service (operation_registry_, *dispatcher_, *undo_stack_);
  QSignalSpy errors (&service, &McpService::error_occurred);
  service.apply_config (enabled_config (holder.serverPort ()));
  ASSERT_TRUE (errors.wait (10000)) << "the endpoint did not report the failure";
  EXPECT_EQ (service.state (), McpEndpoint::State::Failed);

  service.apply_config (McpServiceConfig ());
  EXPECT_EQ (service.state (), McpEndpoint::State::Off);
  EXPECT_TRUE (service.errorText ().isEmpty ());
}

TEST_F (McpFrontendTest, ServiceIsOffWhenItReportsThatItStopped)
{
  McpService service (operation_registry_, *dispatcher_, *undo_stack_);
  QSignalSpy started (&service, &McpService::started);
  service.apply_config (
    enabled_config (int (http_test::McpHttpClient::pick_free_port ())));
  ASSERT_TRUE (started.wait (10000)) << "the endpoint did not start";

  // What state() and is_running() are when stopped is emitted.
  std::vector<std::pair<McpEndpoint::State, bool>> seen;
  QObject::connect (
    &service, &McpService::stopped, &service, [&service, &seen] () {
      seen.emplace_back (service.state (), service.is_running ());
    });

  service.apply_config (McpServiceConfig ());
  EXPECT_EQ (service.state (), McpEndpoint::State::Off);
  ASSERT_EQ (seen.size (), 1);
  EXPECT_EQ (seen.front ().first, McpEndpoint::State::Off);
  EXPECT_FALSE (seen.front ().second);
}

TEST_F (McpFrontendTest, ServiceIsNotRunningWhenItReportsAFailure)
{
  // A second TCP server keeps the port busy for this test.
  QTcpServer holder;
  ASSERT_TRUE (holder.listen (QHostAddress::LocalHost, 0));

  McpService service (operation_registry_, *dispatcher_, *undo_stack_);
  QSignalSpy errors (&service, &McpService::error_occurred);
  // What state() and is_running() are when error_occurred and stopped
  // are emitted.
  std::vector<std::pair<McpEndpoint::State, bool>> seen;
  QObject::connect (
    &service, &McpService::error_occurred, &service,
    [&service, &seen] (const QString &, McpStartError) {
      seen.emplace_back (service.state (), service.is_running ());
    });
  QObject::connect (
    &service, &McpService::stopped, &service, [&service, &seen] () {
      seen.emplace_back (service.state (), service.is_running ());
    });

  service.apply_config (enabled_config (holder.serverPort ()));
  ASSERT_TRUE (errors.wait (10000)) << "the endpoint did not report the failure";
  ASSERT_EQ (seen.size (), 2);
  for (const auto &[state, running] : seen)
    {
      EXPECT_EQ (state, McpEndpoint::State::Failed);
      EXPECT_FALSE (running);
    }
}

// A call whose dispatch stops the endpoint on the next turn of the main
// event loop gets its reply
TEST_F (McpFrontendTest, CallWhoseDispatchStopsTheEndpointGetsItsReply)
{
  operation_registry_.register_operation (
    operations::Operation{ operations::TypedOperation (
      operations::OperationKind::Control, { "test", "stop_endpoint" },
      "Stop the endpoint on the next turn of the main event loop",
      std::array<operations::ParamSpec, 0>{}, "Returns nothing.",
      [this] (operations::OperationContext &ctx) -> operations::OperationReport {
        // A project load replaces the session on the next turn of the main
        // event loop, and the endpoint ends with the session.
        QMetaObject::invokeMethod (
          service_.get (),
          [this] { service_->apply_config (McpServiceConfig ()); },
          Qt::QueuedConnection);
        return ctx.applied ();
      }) });

  const auto port = http_test::McpHttpClient::pick_free_port ();
  start_service (
    { McpToken::from_secret (
      QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret")) },
    port);

  QSignalSpy               stopped (service_.get (), &McpService::stopped);
  http_test::McpHttpClient client (port);
  const auto               response = client.send (
    http_test::McpHttpClient::Request{
  }
      .json_body (
        http_test::rpc_request (
          1, "tools/call",
          http_test::stateless_params (
            { { "name", "test_stop_endpoint" },
              { "arguments", nlohmann::json::object () } })))
      .stateless ("tools/call", "test_stop_endpoint")
      .bearer ("full-secret"));
  ASSERT_EQ (response.status, 200) << response.body.toStdString ();
  EXPECT_EQ (
    report_of (response.json ().at ("result")).at ("status"), "applied");
  if (stopped.isEmpty ())
    {
      ASSERT_TRUE (stopped.wait (10000)) << "the endpoint did not stop";
    }
  EXPECT_FALSE (service_->is_running ());
}

// ============================================================================
// Endpoint: stateless revision (2026-07-28)
// ============================================================================

TEST_F (McpFrontendTest, StatelessRevisionListsAndCallsTools)
{
  const auto port = http_test::McpHttpClient::pick_free_port ();
  start_service (
    { McpToken::from_secret (
        QStringLiteral ("query"), McpGrant::Query,
        QStringLiteral ("query-secret")),
      McpToken::from_secret (
        QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret")) },
    port);

  http_test::McpHttpClient full_client (port);
  const QByteArray         full_token ("full-secret");

  // tools/list publishes the registry's operations.
  const auto list_response = full_client.send (
    http_test::McpHttpClient::Request{}
      .json_body (
        http_test::rpc_request (
          1, "tools/list",
          http_test::stateless_params (nlohmann::json::object ())))
      .stateless ("tools/list")
      .bearer (full_token));
  ASSERT_EQ (list_response.status, 200) << list_response.body.toStdString ();
  const auto tools = list_response.json ().at ("result").at ("tools");
  ASSERT_EQ (tools.size (), operation_registry_.operations ().size ());

  // A query tool call returns an applied report.
  auto *     track = add_audio_track ();
  const auto track_uuid = uuid_of (*track);
  const auto list_result =
    stateless_call (full_client, full_token, 2, "track_list");
  EXPECT_FALSE (list_result.value ("isError", false));
  EXPECT_EQ (report_of (list_result).at ("status"), "applied");

  // An edit with the matching expected revision is applied and lands in
  // the undo history.
  const auto revision = undo_stack_->revision ();
  const auto edit_result = stateless_call (
    full_client, full_token, 3, "track_set_name",
    {
      { "track",             track_uuid },
      { "new_name",          "Renamed"  },
      { "expected_revision", revision   }
  });
  EXPECT_FALSE (edit_result.value ("isError", false));
  const auto report = report_of (edit_result);
  EXPECT_EQ (report.at ("status"), "applied");
  EXPECT_GT (report.at ("revision_after").get<std::uint64_t> (), revision);
  EXPECT_EQ (undo_stack_->count (), 1);

  // The same edit with the stale revision is refused with the current
  // revision in the report.
  const auto stale_result = stateless_call (
    full_client, full_token, 4, "track_set_name",
    {
      { "track",             track_uuid },
      { "new_name",          "Stale"    },
      { "expected_revision", revision   }
  });
  EXPECT_TRUE (stale_result.at ("isError").get<bool> ());
  const auto stale_report = report_of (stale_result);
  EXPECT_EQ (stale_report.at ("status"), "refused");
  EXPECT_EQ (stale_report.at ("refusal_kind"), "stale_revision");
  EXPECT_EQ (stale_report.at ("revision_after"), report.at ("revision_after"));
  EXPECT_EQ (undo_stack_->count (), 1);

  // An expected revision that is not a non-negative integer is refused
  // instead of being narrowed to one.
  for (
    const auto &invalid :
    { nlohmann::json (-1), nlohmann::json (1.5), nlohmann::json (1e300),
      nlohmann::json ("1") })
    {
      const auto result = stateless_call (
        full_client, full_token, 7, "track_set_name",
        {
          { "track",             track_uuid },
          { "new_name",          "Invalid"  },
          { "expected_revision", invalid    }
      });
      EXPECT_TRUE (result.at ("isError").get<bool> ()) << invalid;
    }
  EXPECT_EQ (undo_stack_->count (), 1);

  // A query grant cannot edit. The call carries the current revision, so
  // only the grant can refuse it.
  http_test::McpHttpClient query_client (port);
  const auto               refused_result = stateless_call (
    query_client, QByteArray ("query-secret"), 5, "track_set_name",
    {
      { "track",             track_uuid                   },
      { "new_name",          "Nope"                       },
      { "expected_revision", report.at ("revision_after") }
  });
  EXPECT_TRUE (refused_result.at ("isError").get<bool> ());
  const auto refused_text =
    refused_result.at ("content").at (0).at ("text").get<std::string> ();
  EXPECT_NE (refused_text.find ("grant"), std::string::npos);
  EXPECT_EQ (undo_stack_->count (), 1);

  // A request without a token is rejected by the transport.
  http_test::McpHttpClient anonymous_client (port);
  const auto               unauthenticated = anonymous_client.send (
    http_test::McpHttpClient::Request{}
      .json_body (
        http_test::rpc_request (
          6, "tools/list",
          http_test::stateless_params (nlohmann::json::object ())))
      .stateless ("tools/list"));
  EXPECT_EQ (unauthenticated.status, 401);
}

TEST_F (McpFrontendTest, StatelessRevisionRefusesAnEditWithoutExpectedRevision)
{
  const auto port = http_test::McpHttpClient::pick_free_port ();
  start_service (
    { McpToken::from_secret (
      QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret")) },
    port);

  http_test::McpHttpClient client (port);
  const QByteArray         token ("full-secret");
  auto *                   track = add_audio_track ();
  track->setName ("Original");
  const auto track_uuid = uuid_of (*track);

  // An edit without expected_revision is refused, and the report carries
  // the current revision.
  const auto revision = undo_stack_->revision ();
  const auto refused_result = stateless_call (
    client, token, 1, "track_set_name",
    {
      { "track",    track_uuid },
      { "new_name", "Renamed"  }
  });
  EXPECT_TRUE (refused_result.at ("isError").get<bool> ());
  const auto refused_report = report_of (refused_result);
  EXPECT_EQ (refused_report.at ("status"), "refused");
  EXPECT_EQ (refused_report.at ("refusal_kind"), "missing_revision");
  EXPECT_NE (
    refused_report.at ("message").get<std::string> ().find ("expected_revision"),
    std::string::npos);
  EXPECT_EQ (
    refused_report.at ("revision_before").get<std::uint64_t> (), revision);
  EXPECT_EQ (
    refused_report.at ("revision_after").get<std::uint64_t> (), revision);
  EXPECT_EQ (track->name (), QString ("Original"));
  EXPECT_EQ (undo_stack_->count (), 0);

  // The same edit with that revision is applied.
  const auto applied_result = stateless_call (
    client, token, 2, "track_set_name",
    {
      { "track",             track_uuid },
      { "new_name",          "Renamed"  },
      { "expected_revision", revision   }
  });
  EXPECT_FALSE (applied_result.value ("isError", false));
  EXPECT_EQ (report_of (applied_result).at ("status"), "applied");
  EXPECT_EQ (track->name (), QString ("Renamed"));
  EXPECT_EQ (undo_stack_->count (), 1);
}

TEST_F (McpFrontendTest, StatelessRevisionRefusesUnknownToolArguments)
{
  const auto port = http_test::McpHttpClient::pick_free_port ();
  start_service (
    { McpToken::from_secret (
      QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret")) },
    port);

  http_test::McpHttpClient client (port);
  const QByteArray         token ("full-secret");
  auto *                   track = add_audio_track ();
  track->setName ("Original");
  const auto track_uuid = uuid_of (*track);
  const auto revision = undo_stack_->revision ();

  const auto edit_result = stateless_call (
    client, token, 1, "track_set_name",
    {
      { "track",             track_uuid },
      { "new_name",          "Renamed"  },
      { "expected_revision", revision   },
      { "typo",              true       }
  });
  EXPECT_TRUE (edit_result.at ("isError").get<bool> ());
  const auto edit_report = report_of (edit_result);
  EXPECT_EQ (edit_report.at ("status"), "refused");
  EXPECT_EQ (edit_report.at ("refusal_kind"), "invalid_parameter");
  EXPECT_NE (
    edit_report.at ("message").get<std::string> ().find ("typo"),
    std::string::npos);
  EXPECT_EQ (track->name (), QString ("Original"));
  EXPECT_EQ (undo_stack_->count (), 0);

  const auto query_result = stateless_call (
    client, token, 2, "track_list",
    {
      { "extra_key", 1 }
  });
  EXPECT_TRUE (query_result.at ("isError").get<bool> ());
  const auto query_report = report_of (query_result);
  EXPECT_EQ (query_report.at ("status"), "refused");
  EXPECT_EQ (query_report.at ("refusal_kind"), "invalid_parameter");
  EXPECT_NE (
    query_report.at ("message").get<std::string> ().find ("extra_key"),
    std::string::npos);

  const auto control_result = stateless_call (
    client, token, 3, "transport_play",
    {
      { "extra_key", 1 }
  });
  EXPECT_TRUE (control_result.at ("isError").get<bool> ());
  const auto control_report = report_of (control_result);
  EXPECT_EQ (control_report.at ("status"), "refused");
  EXPECT_EQ (control_report.at ("refusal_kind"), "invalid_parameter");
  EXPECT_NE (
    control_report.at ("message").get<std::string> ().find ("extra_key"),
    std::string::npos);

  // Tools that do not require expected_revision refuse it like any other
  // undeclared argument.
  for (const auto tool_name : std::array{ "track_list", "transport_play" })
    {
      const auto result = stateless_call (
        client, token, 4, tool_name,
        {
          { "expected_revision", 0 }
      });
      EXPECT_TRUE (result.at ("isError").get<bool> ()) << tool_name;
      const auto report = report_of (result);
      EXPECT_EQ (report.at ("status"), "refused") << tool_name;
      EXPECT_EQ (report.at ("refusal_kind"), "invalid_parameter") << tool_name;
      EXPECT_NE (
        report.at ("message").get<std::string> ().find ("expected_revision"),
        std::string::npos)
        << tool_name << ": " << report.at ("message");
    }
}

// ============================================================================
// Endpoint: grants of the Control tools
// ============================================================================

TEST_F (McpFrontendTest, StatelessRevisionChecksTheGrantOfControlTools)
{
  const auto port = http_test::McpHttpClient::pick_free_port ();
  start_service (
    { McpToken::from_secret (
        QStringLiteral ("query"), McpGrant::Query,
        QStringLiteral ("query-secret")),
      McpToken::from_secret (
        QStringLiteral ("control"), McpGrant::Control,
        QStringLiteral ("control-secret")) },
    port);

  http_test::McpHttpClient query_client (port);
  http_test::McpHttpClient control_client (port);
  const QByteArray         query_token ("query-secret");
  const QByteArray         control_token ("control-secret");

  // app.notify is a Control tool: the query grant is refused before the
  // operation runs
  const auto query_notify = stateless_call (
    query_client, query_token, 1, "app_notify",
    {
      { "message", "Hello" }
  });
  EXPECT_TRUE (query_notify.at ("isError").get<bool> ());
  EXPECT_NE (
    query_notify.at ("content").at (0).at ("text").get<std::string> ().find (
      "grant"),
    std::string::npos);

  // the control grant passes the grant check; this session has no way to
  // show messages, so the operation refuses
  const auto control_notify = stateless_call (
    control_client, control_token, 2, "app_notify",
    {
      { "message", "Hello" }
  });
  EXPECT_TRUE (control_notify.at ("isError").get<bool> ());
  EXPECT_EQ (report_of (control_notify).at ("refusal_kind"), "unavailable");

  // an edit for the history steps to move
  auto *     track = add_audio_track ();
  const auto original_name = track->name ();
  const auto report = dispatcher_->dispatch (
    operations::OperationId{
      "track", "set_name"
  },
    nlohmann::json{
      { "track", uuid_of (*track) },
      { "new_name", "Before undo" },
    },
    operations::DispatchOptions{ .expected_revision = undo_stack_->revision () });
  ASSERT_TRUE (report.applied ());

  // history.undo needs the revision: without it the registry refuses
  const auto missing =
    stateless_call (control_client, control_token, 3, "history_undo");
  EXPECT_TRUE (missing.at ("isError").get<bool> ());
  EXPECT_EQ (report_of (missing).at ("refusal_kind"), "missing_revision");

  // with the revision it saw, the control grant undoes the edit
  const auto undone = stateless_call (
    control_client, control_token, 4, "history_undo",
    {
      { "expected_revision", report.revision_after }
  });
  EXPECT_FALSE (undone.value ("isError", false));
  EXPECT_EQ (
    report_of (undone).at ("result").at ("undone").get<std::string> (),
    "Rename Track");
  EXPECT_EQ (track->name (), original_name);

  // the query grant cannot move the history
  const auto query_redo = stateless_call (
    query_client, query_token, 5, "history_redo",
    {
      { "expected_revision", undo_stack_->revision () }
  });
  EXPECT_TRUE (query_redo.at ("isError").get<bool> ());
  EXPECT_NE (
    query_redo.at ("content").at (0).at ("text").get<std::string> ().find (
      "grant"),
    std::string::npos);
}

// app.quit, project.load, project.save_as and app.run_script need the
// full grant: the query and control grants are refused before the
// operation runs, and the full grant leaves the decision to the
// operation
TEST_F (McpFrontendTest, ToolsThatNeedTheFullGrantRefuseTheOtherGrants)
{
  const auto port = http_test::McpHttpClient::pick_free_port ();
  start_service (
    { McpToken::from_secret (
        QStringLiteral ("query"), McpGrant::Query,
        QStringLiteral ("query-secret")),
      McpToken::from_secret (
        QStringLiteral ("control"), McpGrant::Control,
        QStringLiteral ("control-secret")),
      McpToken::from_secret (
        QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret")) },
    port);

  const nlohmann::json no_arguments = nlohmann::json::object ();
  const nlohmann::json load_arguments{
    { "path",                    "/no-such-directory-7f3a9c" },
    { "discard_unsaved_changes", true                        }
  };
  const nlohmann::json save_as_arguments{
    { "path",      "/no-such-directory-7f3a9c/copy" },
    { "overwrite", false                            }
  };
  const nlohmann::json run_script_arguments{
    { "source", "return 1;" }
  };
  struct Tool
  {
    std::string_view      name;
    const nlohmann::json &arguments;
    /** The refusal of the operation once the grant let the call through. */
    std::string_view refusal_of_the_operation;
  };
  const Tool tools[]{
    { "app_quit",        no_arguments,         "unavailable" },
    { "project_load",    load_arguments,       "not_found"   },
    { "project_save_as", save_as_arguments,    "unavailable" },
    { "app_run_script",  run_script_arguments, "unavailable" }
  };

  http_test::McpHttpClient client (port);
  for (
    const auto &secret :
    { QByteArray ("query-secret"), QByteArray ("control-secret") })
    {
      for (const auto &tool : tools)
        {
          const auto refused =
            stateless_call (client, secret, 1, tool.name, tool.arguments);
          EXPECT_TRUE (refused.at ("isError").get<bool> ())
            << secret.toStdString () << ' ' << tool.name;
          EXPECT_NE (
            refused.at ("content").at (0).at ("text").get<std::string> ().find (
              "grant"),
            std::string::npos)
            << secret.toStdString () << ' ' << tool.name;
        }
    }

  // the full grant passes the grant check: this session has no way to
  // quit, to save its project under another directory or to run
  // scripts, and the path of the load names no project
  for (const auto &tool : tools)
    {
      const auto full = stateless_call (
        client, QByteArray ("full-secret"), 2, tool.name, tool.arguments);
      EXPECT_TRUE (full.at ("isError").get<bool> ()) << tool.name;
      EXPECT_EQ (
        report_of (full).at ("refusal_kind").get<std::string> (),
        tool.refusal_of_the_operation)
        << tool.name;
    }
}

// The transaction tools need the full grant: an open transaction
// refuses the edits of every other caller. The query and control
// grants are refused before the operation runs, and the full grant
// begins a transaction and commits it with the id of the begin
TEST_F (McpFrontendTest, TransactionToolsNeedTheFullGrant)
{
  const auto port = http_test::McpHttpClient::pick_free_port ();
  start_service (
    { McpToken::from_secret (
        QStringLiteral ("query"), McpGrant::Query,
        QStringLiteral ("query-secret")),
      McpToken::from_secret (
        QStringLiteral ("control"), McpGrant::Control,
        QStringLiteral ("control-secret")),
      McpToken::from_secret (
        QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret")) },
    port);

  http_test::McpHttpClient client (port);
  const std::string commit_arguments_id = "6f1c0b7a-3d8e-4f2a-9b1c-0d5e7a9c2b41";
  for (
    const auto &secret :
    { QByteArray ("query-secret"), QByteArray ("control-secret") })
    {
      for (
        const auto tool_name : std::array<std::string_view, 3>{
          "transaction_begin", "transaction_commit", "transaction_abort" })
        {
          const auto arguments =
            tool_name == "transaction_begin"
              ? nlohmann::json::object ()
              : nlohmann::json{
                  { "id", commit_arguments_id }
          };
          const auto refused =
            stateless_call (client, secret, 1, tool_name, arguments);
          EXPECT_TRUE (refused.at ("isError").get<bool> ())
            << secret.toStdString () << ' ' << tool_name;
          EXPECT_NE (
            refused.at ("content").at (0).at ("text").get<std::string> ().find (
              "grant"),
            std::string::npos)
            << secret.toStdString () << ' ' << tool_name;
        }
    }

  // The full grant begins a transaction, and commits it with the id
  // the begin returned.
  const auto begun = stateless_call (
    client, QByteArray ("full-secret"), 2, "transaction_begin",
    {
      { "label", "Batch" }
  });
  ASSERT_FALSE (begun.value ("isError", false));
  const auto id = report_of (begun).at ("result").at ("id").get<std::string> ();
  const auto committed = stateless_call (
    client, QByteArray ("full-secret"), 3, "transaction_commit",
    {
      { "id", id }
  });
  EXPECT_FALSE (committed.value ("isError", false));
  EXPECT_EQ (report_of (committed).at ("status"), "applied");
}

// ============================================================================
// Endpoint: transactions
// ============================================================================

// The edits between transaction_begin and transaction_commit are one
// undo step under the label of the transaction. An aborted transaction
// leaves the project and the history as they were.
TEST_F (McpFrontendTest, ABatchOfToolCallsCommitsAsOneUndoStep)
{
  const auto port = http_test::McpHttpClient::pick_free_port ();
  start_service (
    { McpToken::from_secret (
      QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret")) },
    port);

  http_test::McpHttpClient client (port);
  const QByteArray         token ("full-secret");
  auto *                   first = add_audio_track ();
  auto *                   second = add_audio_track ();
  const auto               first_name = first->name ();
  const auto               second_name = second->name ();

  /** Renames @p track to @p name in the call @p call_id. */
  const auto rename =
    [&] (
      int call_id, const structure::tracks::Track &track,
      const std::string &name) {
      return stateless_call (
        client, token, call_id, "track_set_name",
        {
          { "track",             uuid_of (track)          },
          { "new_name",          name                     },
          { "expected_revision", undo_stack_->revision () }
      });
    };

  const auto begun = stateless_call (
    client, token, 1, "transaction_begin",
    {
      { "label", "Batch" }
  });
  ASSERT_FALSE (begun.value ("isError", false));
  const auto id = report_of (begun).at ("result").at ("id").get<std::string> ();
  ASSERT_FALSE (rename (2, *first, "Batch first").value ("isError", false));
  ASSERT_FALSE (rename (3, *second, "Batch second").value ("isError", false));
  // The edits of the batch are one entry while the transaction is open,
  // and nothing can be undone until it is committed.
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_FALSE (undo_stack_->canUndo ());
  EXPECT_TRUE (undo_stack_->macroActive ());
  const auto committed = stateless_call (
    client, token, 4, "transaction_commit",
    {
      { "id", id }
  });
  EXPECT_FALSE (committed.value ("isError", false));
  EXPECT_FALSE (undo_stack_->macroActive ());
  ASSERT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QString ("Batch"));
  EXPECT_TRUE (undo_stack_->canUndo ());

  // One undo step reverts both edits.
  ASSERT_TRUE (undo_stack_->undo ());
  EXPECT_EQ (first->name (), first_name);
  EXPECT_EQ (second->name (), second_name);
  ASSERT_TRUE (undo_stack_->redo ());

  // An aborted transaction leaves the names as they were and adds no
  // entry to the history.
  const auto second_begun =
    stateless_call (client, token, 5, "transaction_begin");
  ASSERT_FALSE (second_begun.value ("isError", false));
  const auto second_id =
    report_of (second_begun).at ("result").at ("id").get<std::string> ();
  ASSERT_FALSE (rename (6, *first, "Discarded").value ("isError", false));
  EXPECT_EQ (first->name (), QString ("Discarded"));
  const auto aborted = stateless_call (
    client, token, 7, "transaction_abort",
    {
      { "id", second_id }
  });
  EXPECT_FALSE (aborted.value ("isError", false));
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (first->name (), QString ("Batch first"));
  EXPECT_FALSE (undo_stack_->canRedo ());
}

// While a transaction of one client is open, an edit of a dispatch
// that names no caller and an edit of another client are refused with
// a message that names the owner. The owner edits, and the other
// client edits again after the commit.
TEST_F (McpFrontendTest, EditsOfOtherCallersAreRefusedDuringATransaction)
{
  const auto port = http_test::McpHttpClient::pick_free_port ();
  start_service (
    { McpToken::from_secret (
        QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret")),
      McpToken::from_secret (
        QStringLiteral ("other"), McpGrant::Full,
        QStringLiteral ("other-secret")) },
    port);

  http_test::McpHttpClient client (port);
  const QByteArray         token ("full-secret");
  const QByteArray         other_token ("other-secret");
  auto *                   track = add_audio_track ();
  track->setName ("Original");
  const auto           revision = undo_stack_->revision ();
  const nlohmann::json rename_arguments{
    { "track",             uuid_of (*track) },
    { "new_name",          "Outside"        },
    { "expected_revision", revision         },
  };

  const auto begun = stateless_call (client, token, 1, "transaction_begin");
  ASSERT_FALSE (begun.value ("isError", false));
  const auto id = report_of (begun).at ("result").at ("id").get<std::string> ();

  // A dispatch that names no caller, like the ones of the user
  // interface.
  const auto anonymous = dispatcher_->dispatch (
    operations::OperationId{ "track", "set_name" }, rename_arguments,
    operations::DispatchOptions{ .expected_revision = revision });
  EXPECT_TRUE (anonymous.refused ());
  EXPECT_EQ (anonymous.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_NE (anonymous.message.find ("the MCP client 'full'"), std::string::npos)
    << anonymous.message;

  // A second client with the full grant.
  const auto other =
    stateless_call (client, other_token, 2, "track_set_name", rename_arguments);
  EXPECT_TRUE (other.at ("isError").get<bool> ());
  const auto other_report = report_of (other);
  EXPECT_EQ (other_report.at ("status"), "refused");
  EXPECT_EQ (other_report.at ("refusal_kind"), "invalid_state");
  EXPECT_NE (
    other_report.at ("message").get<std::string> ().find (
      "the MCP client 'full'"),
    std::string::npos);
  EXPECT_EQ (track->name (), QString ("Original"));

  // The client that began the transaction edits.
  const auto own = stateless_call (
    client, token, 3, "track_set_name",
    {
      { "track",             uuid_of (*track) },
      { "new_name",          "Inside"         },
      { "expected_revision", revision         }
  });
  EXPECT_FALSE (own.value ("isError", false));
  EXPECT_EQ (track->name (), QString ("Inside"));

  // The other client edits after the commit.
  const auto committed = stateless_call (
    client, token, 4, "transaction_commit",
    {
      { "id", id }
  });
  EXPECT_FALSE (committed.value ("isError", false));
  const auto after = stateless_call (
    client, other_token, 5, "track_set_name",
    {
      { "track",             uuid_of (*track)         },
      { "new_name",          "Outside"                },
      { "expected_revision", undo_stack_->revision () }
  });
  EXPECT_FALSE (after.value ("isError", false));
  EXPECT_EQ (track->name (), QString ("Outside"));
  EXPECT_EQ (undo_stack_->count (), 2);
  EXPECT_EQ (undo_stack_->text (0), QString ("Transaction"));
}

// ============================================================================
// Endpoint: legacy revision, journal notifications
// ============================================================================

TEST_F (McpFrontendTest, LegacyRevisionForwardsJournalEntries)
{
  const auto port = http_test::McpHttpClient::pick_free_port ();
  start_service (
    { McpToken::from_secret (
      QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret")) },
    port);

  http_test::McpHttpClient client (port);
  const QByteArray         token ("full-secret");

  const auto session_id = open_legacy_session (client, token);
  ASSERT_FALSE (session_id.isEmpty ());
  auto stream =
    open_legacy_subscription (client, token, session_id, "zrythm://journal");
  ASSERT_NE (stream, nullptr);

  // A real edit through the operation registry pushes onto the real undo
  // stack; its journal entry must reach the subscribed client.
  auto *     track = add_audio_track ();
  const auto report = dispatcher_->dispatch (
    operations::OperationId{
      "track", "set_name"
  },
    nlohmann::json{
      { "track", uuid_of (*track) },
      { "new_name", "Journal Test" },
    },
    operations::DispatchOptions{ .expected_revision = undo_stack_->revision () });
  ASSERT_TRUE (report.applied ());
  ASSERT_EQ (undo_stack_->count (), 1);

  const auto event = stream->next_event ();
  ASSERT_TRUE (event.has_value ()) << "no journal notification arrived";
  EXPECT_EQ (event->json ().at ("method"), "notifications/resources/updated");
  EXPECT_EQ (event->json ().at ("params").at ("uri"), "zrythm://journal");

  // The resource carries the entry of the edit.
  const auto resource_response = client.send (
    http_test::McpHttpClient::Request{
  }
      .json_body (
        http_test::rpc_request (
          3, "resources/read", nlohmann::json{ { "uri", "zrythm://journal" } }))
      .session (session_id)
      .bearer (token));
  ASSERT_EQ (resource_response.status, 200)
    << resource_response.body.toStdString ();
  const auto text =
    resource_response.json ()
      .at ("result")
      .at ("contents")
      .at (0)
      .at ("text")
      .get<std::string> ();
  const auto entries = nlohmann::json::parse (text).at ("entries");
  ASSERT_EQ (entries.size (), 1);
  EXPECT_EQ (entries.at (0).at ("kind"), "push");
  EXPECT_EQ (
    entries.at (0).at ("revision").get<std::uint64_t> (), report.revision_after);
}

// ============================================================================
// Endpoint: the jobs resource
// ============================================================================

// The endpoint lists the jobs resource next to the journal, and the
// resource holds a job that started before the endpoint did
TEST_F (McpFrontendTest, EndpointListsTheJobsThatExistWhenItStarts)
{
  QPromise<QString> promise;
  const auto        job = start_job (promise);

  const auto port = http_test::McpHttpClient::pick_free_port ();
  start_service (
    { McpToken::from_secret (
      QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret")) },
    port);
  http_test::McpHttpClient client (port);
  const QByteArray         token ("full-secret");

  const auto list = client.send (
    http_test::McpHttpClient::Request{}
      .json_body (
        http_test::rpc_request (
          1, "resources/list",
          http_test::stateless_params (nlohmann::json::object ())))
      .stateless ("resources/list")
      .bearer (token));
  ASSERT_EQ (list.status, 200) << list.body.toStdString ();
  const auto  listed = list.json ();
  const auto &resources = listed.at ("result").at ("resources");
  const auto  uris =
    resources | std::views::transform ([] (const nlohmann::json &resource) {
      return resource.at ("uri").get<std::string> ();
    })
    | std::ranges::to<std::vector> ();
  EXPECT_EQ (
    uris, (std::vector<std::string>{ "zrythm://journal", "zrythm://jobs" }));
  ASSERT_EQ (resources.size (), 2);
  EXPECT_EQ (resources.at (1).at ("name"), "jobs");
  EXPECT_EQ (resources.at (1).at ("mimeType"), "application/json");
  EXPECT_FALSE (
    resources.at (1).at ("description").get<std::string> ().empty ());

  // The job that started before the endpoint is in the resource, with
  // the fields of its state.
  const auto resource = read_resource (client, token, "zrythm://jobs");
  ASSERT_TRUE (resource.is_object ())
    << "the endpoint returned no jobs resource";
  EXPECT_EQ (
    resource.at ("jobs"),
    nlohmann::json::array ({ record_of (job, "running") }));
}

// A job that failed carries its error in the jobs resource
TEST_F (McpFrontendTest, FailedJobCarriesItsErrorInTheJobsResource)
{
  QPromise<QString> promise;
  const auto        job = start_job (promise);
  promise.setException (
    std::make_exception_ptr (std::runtime_error ("No space left on device")));
  promise.finish ();
  ASSERT_TRUE (test_helpers::wait_for_job_end (environment_->jobs (), job.id));

  const auto port = http_test::McpHttpClient::pick_free_port ();
  start_service (
    { McpToken::from_secret (
      QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret")) },
    port);
  http_test::McpHttpClient client (port);

  const auto resource = read_resource (client, "full-secret", "zrythm://jobs");
  ASSERT_TRUE (resource.is_object ())
    << "the endpoint returned no jobs resource";
  const nlohmann::json failed{
    { "id",    job.id                    },
    { "kind",  "project.save"            },
    { "state", "failed"                  },
    { "error", "No space left on device" }
  };
  EXPECT_EQ (resource.at ("jobs"), nlohmann::json::array ({ failed }));
}

// A client that subscribed to the jobs resource is told when a job
// starts and when it ends, and the resource holds the state of the job
TEST_F (McpFrontendTest, SubscriberHearsWhenAJobStartsAndEnds)
{
  const auto port = http_test::McpHttpClient::pick_free_port ();
  start_service (
    { McpToken::from_secret (
      QStringLiteral ("full"), McpGrant::Full, QStringLiteral ("full-secret")) },
    port);

  http_test::McpHttpClient client (port);
  const QByteArray         token ("full-secret");

  const auto session_id = open_legacy_session (client, token);
  ASSERT_FALSE (session_id.isEmpty ());
  auto stream =
    open_legacy_subscription (client, token, session_id, "zrythm://jobs");
  ASSERT_NE (stream, nullptr);

  // A job starts: the subscriber is told, and the resource reports the
  // job running.
  QPromise<QString> promise;
  const auto        job = start_job (promise);
  const auto        started = stream->next_event ();
  ASSERT_TRUE (started.has_value ())
    << "no notification of the job start arrived";
  EXPECT_EQ (started->json ().at ("method"), "notifications/resources/updated");
  EXPECT_EQ (started->json ().at ("params").at ("uri"), "zrythm://jobs");
  const auto running = read_resource (client, token, "zrythm://jobs");
  ASSERT_TRUE (running.is_object ()) << "the endpoint returned no jobs resource";
  EXPECT_EQ (
    running.at ("jobs"), nlohmann::json::array ({ record_of (job, "running") }));

  // The job succeeds: the subscriber is told again, and the resource
  // reports the job succeeded, without an error.
  promise.addResult (QStringLiteral ("/projects/saved"));
  promise.finish ();
  const auto ended = stream->next_event ();
  ASSERT_TRUE (ended.has_value ()) << "no notification of the job end arrived";
  EXPECT_EQ (ended->json ().at ("method"), "notifications/resources/updated");
  EXPECT_EQ (ended->json ().at ("params").at ("uri"), "zrythm://jobs");
  const auto succeeded = read_resource (client, token, "zrythm://jobs");
  ASSERT_TRUE (succeeded.is_object ())
    << "the endpoint returned no jobs resource";
  EXPECT_EQ (
    succeeded.at ("jobs"),
    nlohmann::json::array ({ record_of (job, "succeeded") }));
}

} // namespace zrythm::frontends::mcp
