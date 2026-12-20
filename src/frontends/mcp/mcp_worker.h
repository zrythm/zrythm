// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "frontends/mcp/mcp_grant.h"
#include "frontends/mcp/mcp_tool_catalog.h"

#include <QHash>
#include <QMetaType>
#include <QObject>
#include <QPromise>
#include <QString>
#include <QThread>

#include "operations/operation.h"
#include <mcpserver/mcp_server.h>
#include <nlohmann/json.hpp>

namespace zrythm::frontends::mcp
{

/**
 * The identity of a request: what the token it authenticated with
 * allows, and the caller that its dispatches name. Every request of
 * one token has the same identity.
 */
struct TokenIdentity
{
  McpGrant grant = McpGrant::Query;

  /** The caller of the operations the request dispatches. */
  operations::CallerId caller;
};

/** One call routed to the main thread, as the worker hands it over. */
struct McpDispatchRequest
{
  /** The operation of the called tool. */
  operations::OperationId operation;

  /** The arguments of the call, without the expected-revision argument. */
  nlohmann::json arguments;

  /** The expected-revision argument the client sent, if any. */
  std::optional<std::uint64_t> expected_revision;

  /** The caller the call dispatches as: the caller of the token of the
   * request. */
  operations::CallerId caller;

  /** Fulfilled on the worker thread when the operation completes. */
  std::shared_ptr<QPromise<zrythm::mcp::CallToolResult>> completion;
};

using McpDispatchFn = std::function<void (const McpDispatchRequest &)>;

/** Why the endpoint could not start. */
enum class McpStartError
{
  /** Another process holds the port. */
  PortInUse,
  /** The port cannot be served for another reason, for example a missing
   * privilege. */
  PortRefused,
  /** The endpoint is enabled without a token. */
  NoToken,
  /** The port of the configuration is not a TCP port number. */
  InvalidPort,
  /** Any other failure. The message of the error says what failed. */
  Other,
};

/**
 * Runs the MCP server and its streamable HTTP transport on the endpoint's
 * worker thread.
 *
 * The object is created on the main thread, moved to the worker thread,
 * and every slot runs there. Each request is identified by the grant of
 * its bearer token and by the token as the caller of its dispatches. A
 * tool call whose required grant the token's grant covers is handed to
 * the dispatch function, which marshals it to the main thread; the
 * result is marshaled back and fulfills the call's future on this
 * thread. The worker also serves the two resources of
 * the endpoint: the undo history journal and the jobs of the session.
 *
 * Calls still awaiting a result when the worker is destroyed are
 * abandoned: their futures never resolve, which is safe because the
 * transport that would carry the response is gone with them.
 */
class McpWorkerController : public QObject
{
  Q_OBJECT

public:
  /**
   * The listen address is always loopback; @c port is its TCP port,
   * and 0 makes the system choose a free port.
   *
   * @c tokens maps the lowercase hex SHA-256 of each accepted bearer
   * token to the identity of the token. The server refuses to start
   * without at least one token.
   */
  struct Config
  {
    quint16                       port = 0;
    QHash<QString, TokenIdentity> tokens;
    McpToolCatalog                catalog;
  };

  explicit McpWorkerController (McpDispatchFn dispatch_fn);
  ~McpWorkerController () override;

  /** Creates and starts the server; runs on the worker thread. */
  void start_server (Config config);

  /**
   * @brief Ends the endpoint; runs on the worker thread.
   *
   * The main thread queues this after the results of the calls it
   * dispatched, so the thread answers those calls before it ends. The
   * server then writes what its sockets hold and closes them.
   */
  void stop_server ();

  /** Fulfills a call marshaled back from the main thread. */
  static void fulfill_call (
    std::shared_ptr<QPromise<zrythm::mcp::CallToolResult>> completion,
    zrythm::mcp::CallToolResult                            result);

  /**
   * @brief Appends @p entry to the journal resource.
   *
   * The subscribers of the resource are told that it changed. Entries
   * that arrive before the server exists are kept for when it starts.
   */
  void push_journal_entry (nlohmann::json entry);

  /**
   * @brief Replaces the jobs of the jobs resource with @p jobs.
   *
   * @p jobs holds one record per job of the session, in start order.
   * A record has the id, kind and state of the job and, when the job
   * failed, its error. The subscribers of the resource are told that
   * it changed. Jobs that arrive before the server exists are kept
   * for when it starts.
   */
  void set_jobs (std::vector<nlohmann::json> jobs);

Q_SIGNALS:
  /**
   * The endpoint listens on @p port: the configured port, or the port
   * the system chose for a configured port 0.
   */
  void server_started (quint16 port);
  /** The endpoint could not start. @p message says what failed. */
  void server_error (const QString &message, McpStartError reason);

private:
  using Server = zrythm::mcp::McpServer<TokenIdentity>;

  /** The undo history journal as the resource zrythm://journal. */
  class JournalResource;
  /** The jobs of the session as the resource zrythm://jobs. */
  class JobsResource;

  McpDispatchFn dispatch_fn_;
  Config        config_;

  /** Declared before the server, so that the server is destroyed first. */
  std::unique_ptr<JournalResource> journal_;
  std::unique_ptr<JobsResource>    jobs_;
  std::unique_ptr<Server>          server_;
};

/**
 * @brief The worker thread of a running endpoint and the controller that
 * runs on it.
 *
 * The controller is created on the main thread and moved to the thread, so
 * every function of the controller runs there. Destroying this object ends
 * the endpoint: the stop is queued on the worker thread after everything
 * the main thread queued before it, so the thread answers the calls whose
 * dispatch is done and then ends.
 */
class McpWorkerThread
{
public:
  McpWorkerThread (McpDispatchFn dispatch_fn, McpWorkerController::Config config);
  ~McpWorkerThread ();
  Q_DISABLE_COPY_MOVE (McpWorkerThread)

  /** The controller, which lives on the worker thread. */
  [[nodiscard]] McpWorkerController * controller () const { return worker_; }

private:
  std::unique_ptr<QThread> thread_;
  McpWorkerController *    worker_{};
};

} // namespace zrythm::frontends::mcp

Q_DECLARE_METATYPE (zrythm::frontends::mcp::McpStartError)
