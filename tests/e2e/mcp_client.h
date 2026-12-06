// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

/**
 * @file
 * Drives the MCP endpoint of a running application: lists and calls
 * tools, and reads the resources of the endpoint: the undo history
 * journal and the jobs of the session.
 *
 * A run gets its endpoint through the environment variables
 * ZRYTHM_MCP_TOKEN and ZRYTHM_MCP_PORT, which the application reads in
 * place of the settings. The port 0 makes the system choose the port,
 * and the log line of the application names it.
 */

#include <chrono>
#include <optional>
#include <utility>

#include <QByteArray>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStringList>
#include <QTcpSocket>

#include "launcher.h"

namespace zrythm::e2e
{

/** Time between two calls while the application starts and loads. */
inline constexpr auto kMcpCallInterval = std::chrono::milliseconds{ 100 };

/**
 * Time for one answer of the endpoint. The answer of a tool call comes
 * from the main thread, which may still be finishing the project
 * startup (the application limits its startup to 60 s); the bound only
 * decides when a failure is reported.
 */
inline constexpr auto kMcpAnswerTimeout = std::chrono::seconds{ 60 };

/** The secret of the full token of the runs. */
inline constexpr auto kFullSecret = "end-to-end-full";

/** The secret of the query token of the runs. */
inline constexpr auto kQuerySecret = "end-to-end-test";

/** The MCP name of the operation that lists the tracks of the project. */
inline constexpr auto kTrackListTool = "track_list";

/** The MCP name of the operation that renames a track. */
inline constexpr auto kTrackSetNameTool = "track_set_name";

/** The MCP name of the operation that asks the application to quit. */
inline constexpr auto kAppQuitTool = "app_quit";

/** The MCP name of the operation that saves the project to its
 * directory. */
inline constexpr auto kProjectSaveTool = "project_save";

/** The MCP name of the operation that returns the report of a job, as
 * it is now. */
inline constexpr auto kJobGetTool = "job_get";

/** The URI of the undo history journal resource of the endpoint. */
inline constexpr auto kJournalUri = "zrythm://journal";

/** The URI of the resource that holds the jobs of the session with
 * their state, in start order. */
inline constexpr auto kJobsUri = "zrythm://jobs";

/**
 * The environment variables that give a run its endpoint: a full token
 * and a query token, on a port the system chooses.
 */
[[nodiscard]] inline QProcessEnvironment
mcp_environment ()
{
  QProcessEnvironment environment;
  environment.insert (
    QStringLiteral ("ZRYTHM_MCP_TOKEN"),
    QByteArray ("editor:full:") + kFullSecret + ";viewer:query:" + kQuerySecret);
  environment.insert (QStringLiteral ("ZRYTHM_MCP_PORT"), QStringLiteral ("0"));
  return environment;
}

/**
 * The port the endpoint listens on, as the log line of @p output names
 * it, or no value when the line is not there yet.
 */
[[nodiscard]] inline std::optional<quint16>
listening_port_in (const QString &output)
{
  static const QRegularExpression pattern (
    QStringLiteral ("MCP endpoint listening on 127\\.0\\.0\\.1:(\\d+)"));
  const auto match = pattern.match (output);
  if (!match.hasMatch ())
    {
      return std::nullopt;
    }
  return static_cast<quint16> (match.captured (1).toUShort ());
}

/** A run with the MCP endpoint enabled, and what the endpoint answered. */
struct McpRunResult
{
  /** How the run ended. */
  RunResult run;
  /**
   * The summaries of the track_list tool (uuid, name and type), in the
   * order of the track list. Empty when the endpoint listed no track.
   */
  QJsonArray tracks;
  /**
   * The entries of the journal resource (revision, kind and command
   * texts), oldest first, as the endpoint last returned them. Empty
   * when the endpoint returned no journal.
   */
  QJsonArray journal;
  /** The body of the last answer of the endpoint. */
  QByteArray last_answer;

  /** Returns the tracks as one JSON text, for the messages of
   * GoogleTest. */
  [[nodiscard]] std::string describe_tracks () const
  {
    return to_utf8 (QJsonDocument (tracks).toJson (QJsonDocument::Compact));
  }

  /** Returns the journal as one JSON text, for the messages of
   * GoogleTest. */
  [[nodiscard]] std::string describe_journal () const
  {
    return to_utf8 (QJsonDocument (journal).toJson (QJsonDocument::Compact));
  }
};

namespace detail
{

/** The status code of @p response. */
[[nodiscard]] inline int
status_of (const QByteArray &response)
{
  const auto start = response.indexOf (' ') + 1;
  return response.mid (start, response.indexOf (' ', start) - start).toInt ();
}

/** The body of @p response, with the chunks of a chunked body joined. */
[[nodiscard]] inline QByteArray
body_of (const QByteArray &response)
{
  const auto header_end = response.indexOf ("\r\n\r\n");
  if (header_end < 0)
    {
      return {};
    }
  const auto chunked =
    response.left (header_end).toLower ().contains ("transfer-encoding: chunked");
  auto body = response.mid (header_end + 4);
  if (!chunked)
    {
      return body;
    }
  QByteArray joined;
  for (;;)
    {
      const auto line_end = body.indexOf ("\r\n");
      const auto size = body.left (line_end).toLong (nullptr, 16);
      body.remove (0, line_end + 2);
      if (size == 0)
        {
          return joined;
        }
      joined += body.left (size);
      body.remove (0, size + 2);
    }
}

/** The JSON object in the body of @p response, or an empty object. */
[[nodiscard]] inline QJsonObject
json_of (const QByteArray &response)
{
  return QJsonDocument::fromJson (body_of (response)).object ();
}

} // namespace detail

/**
 * @brief Sends one request to the endpoint on @p port.
 *
 * @param token The secret of the token the request carries.
 * @param method The method of the request, which also goes into the
 * Mcp-Method header.
 * @param params The params object of the request, without _meta.
 * @param name The value for the Mcp-Name header: the tool of a call or
 * the URI of a resource. Empty for a method that names neither.
 *
 * @return The response with its status line, or no value when the
 * endpoint sent none.
 */
[[nodiscard]] inline std::optional<QByteArray>
post_request (
  quint16            port,
  const QByteArray  &token,
  const QByteArray  &method,
  const QJsonObject &params,
  const QByteArray  &name = {})
{
  const QJsonObject meta{
    { "io.modelcontextprotocol/protocolVersion",    "2026-07-28"  },
    { "io.modelcontextprotocol/clientCapabilities", QJsonObject{} },
  };
  auto params_with_meta = params;
  params_with_meta.insert ("_meta", meta);
  const auto message =
    QJsonDocument (
      QJsonObject{
        { "jsonrpc", "2.0"                      },
        { "id",      1                          },
        { "method",  QString::fromUtf8 (method) },
        { "params",  params_with_meta           },
  })
      .toJson (QJsonDocument::Compact);
  QByteArray headers =
    "Content-Type: application/json\r\n"
    "Accept: application/json, text/event-stream\r\n"
    "MCP-Protocol-Version: 2026-07-28\r\n"
    "Mcp-Method: "
    + method + "\r\n";
  if (!name.isEmpty ())
    {
      headers += "Mcp-Name: " + name + "\r\n";
    }
  const QByteArray request =
    "POST /mcp HTTP/1.1\r\n"
    "Host: 127.0.0.1\r\n"
    "Authorization: Bearer "
    + token + "\r\n" + headers + "Connection: close\r\n"
      "Content-Length: "
    + QByteArray::number (message.size ()) + "\r\n\r\n" + message;

  QTcpSocket socket;
  socket.connectToHost (QHostAddress::LocalHost, port);
  if (!socket.waitForConnected (1000))
    {
      return std::nullopt;
    }
  socket.write (request);
  // The endpoint ends the answer by closing the connection
  socket.waitForDisconnected (to_msecs (kMcpAnswerTimeout));
  const QByteArray response = socket.readAll ();
  if (response.isEmpty ())
    {
      return std::nullopt;
    }
  return response;
}

/** Sends the track_list call to the endpoint on @p port, with the query
 * token. */
[[nodiscard]] inline std::optional<QByteArray>
call_track_list (quint16 port)
{
  return post_request (
    port, QByteArray (kQuerySecret), QByteArrayLiteral ("tools/call"),
    QJsonObject{
      { "name",      kTrackListTool },
      { "arguments", QJsonObject{}  },
  },
    QByteArray (kTrackListTool));
}

/** Sends the call that reads the journal to the endpoint on @p port,
 * with the query token. */
[[nodiscard]] inline std::optional<QByteArray>
call_read_journal (quint16 port)
{
  return post_request (
    port, QByteArray (kQuerySecret), QByteArrayLiteral ("resources/read"),
    QJsonObject{
      { "uri", kJournalUri }
  },
    QByteArray (kJournalUri));
}

/** The answer of one request to the endpoint. */
struct McpAnswer
{
  /** The HTTP status, or 0 when the endpoint sent no response. */
  int http_status{};
  /** The JSON-RPC message of the body, or an empty object. */
  QJsonObject envelope;
  /** The result object of the message, or an empty object. */
  QJsonObject result;
  /** The text of the first content block of the result. */
  QString text;
  /** The report of the operation that @c text holds, or an empty
   * object when the text is no report. */
  QJsonObject report;

  /** True when the endpoint answered 200 and the result is no error. */
  [[nodiscard]] bool ok () const { return http_status == 200 && !is_error (); }

  /** True when the result is an error: a refusal, a failure of the
   * operation, or a refusal of the worker. */
  [[nodiscard]] bool is_error () const
  {
    return result.value ("isError").toBool ();
  }

  /** The names of the tools of a tools/list answer. */
  [[nodiscard]] QStringList tool_names () const
  {
    QStringList names;
    for (const auto &tool : result.value ("tools").toArray ())
      {
        names << tool.toObject ().value ("name").toString ();
      }
    return names;
  }

  /** Returns the answer as one text, for the messages of GoogleTest. */
  [[nodiscard]] std::string describe () const
  {
    return to_utf8 (
      QStringLiteral ("status %1\n").arg (http_status)
      + QString::fromUtf8 (QJsonDocument (envelope).toJson ()));
  }
};

/** Builds the answer of @p response, or of no response. */
[[nodiscard]] inline McpAnswer
answer_of (const std::optional<QByteArray> &response)
{
  McpAnswer answer;
  if (!response.has_value ())
    {
      return answer;
    }
  answer.http_status = detail::status_of (*response);
  answer.envelope = detail::json_of (*response);
  answer.result = answer.envelope.value ("result").toObject ();
  const auto content = answer.result.value ("content").toArray ();
  if (!content.isEmpty ())
    {
      answer.text = content.first ().toObject ().value ("text").toString ();
    }
  answer.report = QJsonDocument::fromJson (answer.text.toUtf8 ()).object ();
  return answer;
}

/** Sends tools/list to the endpoint on @p port. */
[[nodiscard]] inline McpAnswer
list_tools (quint16 port, const QByteArray &token)
{
  return answer_of (post_request (
    port, token, QByteArrayLiteral ("tools/list"), QJsonObject{}));
}

/**
 * Sends the call of @p tool with @p arguments to the endpoint on @p
 * port.
 */
[[nodiscard]] inline McpAnswer
call_tool (
  quint16           port,
  const QByteArray &token,
  const QByteArray &tool,
  QJsonObject       arguments = QJsonObject{})
{
  return answer_of (post_request (
    port, token, QByteArrayLiteral ("tools/call"),
    QJsonObject{
      { "name",      QString::fromUtf8 (tool) },
      { "arguments", std::move (arguments)    }
  },
    tool));
}

/**
 * @brief Reads the resource @p uri on the endpoint on @p port.
 *
 * @param token The secret of the token the request carries. Every
 * token of the endpoint can read a resource.
 *
 * @return The text of the resource, or no value when the endpoint did
 * not answer a successful read.
 */
[[nodiscard]] inline std::optional<QString>
read_resource (quint16 port, const QByteArray &token, const QByteArray &uri)
{
  const QJsonObject params{
    { "uri", QString::fromUtf8 (uri) }
  };
  const auto answer = answer_of (post_request (
    port, token, QByteArrayLiteral ("resources/read"), params, uri));
  if (!answer.ok ())
    {
      return std::nullopt;
    }
  const auto contents = answer.result.value ("contents").toArray ();
  if (contents.isEmpty ())
    {
      return std::nullopt;
    }
  return contents.first ().toObject ().value ("text").toString ();
}

/**
 * @brief Returns the track list that the endpoint holds in @p response.
 *
 * @return The track summaries, or no value when the response is not the
 * answer of a successful call that lists tracks.
 */
[[nodiscard]] inline std::optional<QJsonArray>
tracks_of (const QByteArray &response)
{
  if (detail::status_of (response) != 200)
    {
      return std::nullopt;
    }
  const auto envelope = QJsonDocument::fromJson (detail::body_of (response));
  const auto content =
    envelope.object ().value ("result").toObject ().value ("content").toArray ();
  if (content.isEmpty ())
    {
      return std::nullopt;
    }
  // The text of the result is the report of the operation
  const auto report = QJsonDocument::fromJson (
    content.first ().toObject ().value ("text").toString ().toUtf8 ());
  if (report.isNull ())
    {
      return std::nullopt;
    }
  if (report.object ().value ("status").toString () != "applied")
    {
      return std::nullopt;
    }
  const auto tracks =
    report.object ().value ("result").toObject ().value ("items").toArray ();
  if (tracks.isEmpty ())
    {
      return std::nullopt;
    }
  return tracks;
}

/**
 * @brief Returns the journal that the endpoint holds in @p response.
 *
 * @return The journal entries, oldest first, or no value when the
 * response is not the answer of a successful read of the journal.
 */
[[nodiscard]] inline std::optional<QJsonArray>
journal_entries_of (const QByteArray &response)
{
  if (detail::status_of (response) != 200)
    {
      return std::nullopt;
    }
  const auto envelope = QJsonDocument::fromJson (detail::body_of (response));
  const auto contents =
    envelope.object ().value ("result").toObject ().value ("contents").toArray ();
  if (contents.isEmpty ())
    {
      return std::nullopt;
    }
  // The text of the contents is a JSON object with one member "entries"
  const auto journal = QJsonDocument::fromJson (
    contents.first ().toObject ().value ("text").toString ().toUtf8 ());
  if (!journal.isObject ())
    {
      return std::nullopt;
    }
  return journal.object ().value ("entries").toArray ();
}

/**
 * @brief Runs the application with its MCP endpoint enabled, calls @p
 * probe until it returns true or the run ends, and waits for the end of
 * the run.
 *
 * @param launcher Launcher of the run.
 * @param arguments Command line arguments, without the program name.
 * The run must end by itself, as a run with --quit-after-startup does.
 * @param probe Asks the endpoint on the given port and stores what it
 * needs in the result. Returns true when it has it.
 * @return The run and what the probe stored.
 *
 * The endpoint listens on a port the system chooses. The probe is
 * asked again after every wait of at most kMcpCallInterval, until it
 * has what it needs or the run ends.
 */
template <typename Probe>
[[nodiscard]] McpRunResult
run_with_mcp (const ZrythmLauncher &launcher, QStringList arguments, Probe probe)
{
  McpRunResult result;
  auto         application = launcher.start (
    std::move (arguments), RunOptions{ .environment = mcp_environment () });
  const auto deadline = std::chrono::steady_clock::now () + kQuitAfterStartup;
  while (
    application.is_running () && std::chrono::steady_clock::now () < deadline)
    {
      const auto port = listening_port_in (
        application.standard_output () + application.standard_error ());
      if (port.has_value () && probe (*port, result))
        {
          break;
        }
      application.wait_for_output (kMcpCallInterval);
    }
  result.run = application.wait_for_exit (kQuitAfterStartup);
  return result;
}

/**
 * @brief Runs the application and asks for the track list until the
 * endpoint lists a track. See run_with_mcp().
 */
[[nodiscard]] inline McpRunResult
run_and_list_tracks (const ZrythmLauncher &launcher, QStringList arguments)
{
  return run_with_mcp (
    launcher, std::move (arguments), [] (quint16 port, McpRunResult &result) {
      const auto answer = call_track_list (port);
      if (!answer)
        {
          return false;
        }
      result.last_answer = *answer;
      const auto tracks = tracks_of (*answer);
      if (!tracks)
        {
          return false;
        }
      result.tracks = *tracks;
      return true;
    });
}

} // namespace zrythm::e2e
