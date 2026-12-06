// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

/**
 * @file
 * End-to-end tests of the MCP endpoint of the running application: the
 * life cycle of the endpoint with a full and a query token, a client
 * that follows a job of a save, and the official MCP Inspector as a
 * client.
 */

#include <chrono>
#include <cstdlib>
#include <optional>
#include <string>

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

#include "launcher.h"
#include "mcp_client.h"
#include "mcp_inspector.h"
#include <gtest/gtest.h>

namespace zrythm::e2e
{

namespace
{

/** Lines of the application log that a failure message shows. */
inline constexpr int kLogTailLines = 80;

/** The last @p count lines of @p output, without color codes. */
[[nodiscard]] QString
tail_of (const QString &output, int count)
{
  const auto lines = without_color_codes (output).split (u'\n');
  return lines.mid (std::max<qsizetype> (0, lines.size () - count)).join (u'\n');
}

/**
 * A run of the application with a new project and its endpoint enabled
 * on a port the system chooses.
 */
class McpApplication
{
public:
  explicit McpApplication (const ZrythmLauncher &launcher)
      : run_ (launcher.start (
          { QStringLiteral ("--dummy"), QStringLiteral ("--new-project"),
            launcher.make_directory (QStringLiteral ("projects")) },
          RunOptions{ .environment = mcp_environment () }))
  {
  }

  /**
   * Waits for the log line that names the port of the endpoint.
   * Returns the port, or 0 when the run ended or @p bound passed.
   */
  [[nodiscard]] quint16 wait_for_endpoint (std::chrono::milliseconds bound)
  {
    const auto deadline = std::chrono::steady_clock::now () + bound;
    while (run_.is_running () && std::chrono::steady_clock::now () < deadline)
      {
        const auto port = listening_port_in (output ());
        if (port.has_value ())
          {
            return *port;
          }
        run_.wait_for_output (kMcpCallInterval);
      }
    return 0;
  }

  /** The output of the application, read up to the moment of the call. */
  [[nodiscard]] QString output ()
  {
    run_.wait_for_output (std::chrono::milliseconds{ 0 });
    return run_.standard_output () + run_.standard_error ();
  }

  RunningApplication &run () { return run_; }

private:
  RunningApplication run_;
};

/** The value of the member @p name of @p object, or empty. */
[[nodiscard]] QString
text_of (const QJsonObject &object, const char * name)
{
  return object.value (name).toString ();
}

/**
 * The job with the id @p id in @p resource, the text of the jobs
 * resource, or an empty object when the resource holds no such job.
 */
[[nodiscard]] QJsonObject
job_with_id (const QString &resource, const QString &id)
{
  const auto document = QJsonDocument::fromJson (resource.toUtf8 ());
  // A resource that holds no JSON object holds no job.
  if (!document.isObject ())
    {
      return {};
    }
  const auto jobs = document.object ().value ("jobs").toArray ();
  for (const auto &job : jobs)
    {
      const auto object = job.toObject ();
      if (object.value ("id").toString () == id)
        {
          return object;
        }
    }
  return {};
}

/** The result object in the JSON that the Inspector CLI printed. */
[[nodiscard]] QJsonObject
result_printed_by (const InspectorRun &run, const QByteArray &secret)
{
  const auto document = QJsonDocument::fromJson (run.standard_output.toUtf8 ());
  if (!document.isObject ())
    {
      ADD_FAILURE ()
        << "the Inspector printed no JSON object\n"
        << run.describe (secret);
      return {};
    }
  return document.object ().value ("result").toObject ();
}

} // namespace

class McpEndToEndTest : public ::testing::Test
{
protected:
  ZrythmLauncher launcher_;
};

// The endpoint lists its tools, checks the revision of an edit, keeps
// the grants of the tokens, and the full token ends the run through
// app_quit
TEST_F (McpEndToEndTest, EndpointChecksRevisionsAndGrantsAndEndsByTheQuitTool)
{
  McpApplication application (launcher_);
  const auto     port = application.wait_for_endpoint (kQuitAfterStartup);
  ASSERT_GT (port, 0)
    << "the endpoint did not start\n"
    << to_utf8 (tail_of (application.output (), kLogTailLines));
  const QByteArray full_token (kFullSecret);
  const QByteArray query_token (kQuerySecret);

  // tools/list names the tools of the operations
  const auto tools = list_tools (port, full_token);
  ASSERT_TRUE (tools.ok ()) << tools.describe ();
  for (const auto &name : { kTrackListTool, kTrackSetNameTool, kAppQuitTool })
    {
      EXPECT_TRUE (tools.tool_names ().contains (QString::fromUtf8 (name)))
        << name;
    }

  // A query returns the tracks and the revision of the project
  const auto before = call_tool (port, full_token, kTrackListTool);
  ASSERT_TRUE (before.ok ())
    << before.describe () << "\n"
    << to_utf8 (tail_of (application.output (), kLogTailLines));
  const auto items =
    before.report.value ("result").toObject ().value ("items").toArray ();
  ASSERT_FALSE (items.isEmpty ()) << before.describe ();
  const auto track = items.first ().toObject ();
  const auto track_uuid = track.value ("uuid").toString ();
  const auto revision = before.report.value ("revision_after").toInteger ();
  ASSERT_GE (revision, 0) << before.describe ();

  // An edit with the revision the query returned lands and moves the
  // revision
  const auto edited = call_tool (
    port, full_token, kTrackSetNameTool,
    {
      { "track",             track_uuid                     },
      { "new_name",          "Renamed over MCP"             },
      { "expected_revision", static_cast<double> (revision) }
  });
  ASSERT_TRUE (edited.ok ())
    << edited.describe () << "\n"
    << to_utf8 (tail_of (application.output (), kLogTailLines));
  const auto edited_revision =
    edited.report.value ("revision_after").toInteger ();
  EXPECT_GT (edited_revision, revision) << edited.describe ();

  // The next query sees the edit at the new revision
  const auto after = call_tool (port, full_token, kTrackListTool);
  ASSERT_TRUE (after.ok ())
    << after.describe () << "\n"
    << to_utf8 (tail_of (application.output (), kLogTailLines));
  EXPECT_EQ (
    after.report.value ("revision_after").toInteger (), edited_revision);
  auto renamed = false;
  for (
    const auto &item :
    after.report.value ("result").toObject ().value ("items").toArray ())
    {
      const auto object = item.toObject ();
      if (object.value ("uuid").toString () == track_uuid)
        {
          renamed = object.value ("name").toString () == "Renamed over MCP";
        }
    }
  EXPECT_TRUE (renamed) << after.describe ();

  // An edit without the revision is refused
  const auto missing = call_tool (
    port, full_token, kTrackSetNameTool,
    {
      { "track",    track_uuid           },
      { "new_name", "Without a revision" }
  });
  EXPECT_TRUE (missing.is_error ()) << missing.describe ();
  EXPECT_EQ (text_of (missing.report, "refusal_kind"), "missing_revision");

  // An edit with the revision from before the first edit is refused
  const auto stale = call_tool (
    port, full_token, kTrackSetNameTool,
    {
      { "track",             track_uuid                     },
      { "new_name",          "With a stale revision"        },
      { "expected_revision", static_cast<double> (revision) }
  });
  EXPECT_TRUE (stale.is_error ()) << stale.describe ();
  EXPECT_EQ (text_of (stale.report, "refusal_kind"), "stale_revision");

  // The query token cannot edit, and it still queries
  const auto query_edit = call_tool (
    port, query_token, kTrackSetNameTool,
    {
      { "track",             track_uuid                            },
      { "new_name",          "By the query token"                  },
      { "expected_revision", static_cast<double> (edited_revision) }
  });
  EXPECT_TRUE (query_edit.is_error ()) << query_edit.describe ();
  EXPECT_NE (query_edit.text.indexOf ("grant"), -1) << query_edit.describe ();
  EXPECT_TRUE (call_tool (port, query_token, kTrackListTool).ok ());

  // The query token cannot quit, and the application keeps serving
  const auto query_quit = call_tool (port, query_token, kAppQuitTool);
  EXPECT_TRUE (query_quit.is_error ()) << query_quit.describe ();
  EXPECT_NE (query_quit.text.indexOf ("grant"), -1) << query_quit.describe ();
  EXPECT_TRUE (call_tool (port, full_token, kTrackListTool).ok ());

  // A wrong secret is refused before the protocol
  EXPECT_EQ (call_tool (port, "wrong-secret", kTrackListTool).http_status, 401);
  EXPECT_EQ (call_tool (port, "wrong-secret", kAppQuitTool).http_status, 401);

  // The full token ends the run through app_quit: the client gets the
  // result, then the application exits with success
  const auto quit = call_tool (port, full_token, kAppQuitTool);
  ASSERT_TRUE (quit.ok ())
    << quit.describe () << "\n"
    << to_utf8 (tail_of (application.output (), kLogTailLines));
  EXPECT_EQ (text_of (quit.report, "status"), "applied");
  const auto run = application.run ().wait_for_exit (kQuitAfterStartup);
  expect_exit_code (run, EXIT_SUCCESS);
  EXPECT_EQ (
    count_lines_holding (
      without_color_codes (run.standard_output + run.standard_error),
      QStringLiteral ("Quitting with exit status 0")),
    1);
}

// The report of project_save carries a job, the jobs resource shows the
// end of the save, and job_get agrees with the resource
TEST_F (McpEndToEndTest, AClientReadsTheJobOfASave)
{
  McpApplication application (launcher_);
  const auto     port = application.wait_for_endpoint (kQuitAfterStartup);
  ASSERT_GT (port, 0)
    << "the endpoint did not start\n"
    << to_utf8 (tail_of (application.output (), kLogTailLines));
  const QByteArray full_token (kFullSecret);
  const QByteArray query_token (kQuerySecret);

  // The full token starts a save, and the report carries the job. The
  // endpoint answers before the project of the run is open, and the
  // save is refused until it is, so the call goes on until it applies.
  const auto save = [&] {
    return call_tool (port, full_token, kProjectSaveTool);
  };
  auto       saved = save ();
  const auto open_deadline =
    std::chrono::steady_clock::now () + kQuitAfterStartup;
  while (
    !saved.ok () && application.run ().is_running ()
    && std::chrono::steady_clock::now () < open_deadline)
    {
      application.run ().wait_for_output (kMcpCallInterval);
      saved = save ();
    }
  ASSERT_TRUE (saved.ok ())
    << saved.describe () << "\n"
    << to_utf8 (tail_of (application.output (), kLogTailLines));
  const auto job = saved.report.value ("job").toObject ();
  const auto job_id = job.value ("id").toString ();
  ASSERT_FALSE (job_id.isEmpty ()) << saved.describe ();
  EXPECT_EQ (text_of (job, "kind"), "project.save");
  EXPECT_EQ (text_of (job, "state"), "running");

  // The query token reads the jobs resource until the job ended. The
  // reads go on until the resource shows the end or the bound passes.
  const auto  deadline = std::chrono::steady_clock::now () + kMcpAnswerTimeout;
  QString     resource;
  QJsonObject ended;
  while (
    application.run ().is_running () && ended.isEmpty ()
    && std::chrono::steady_clock::now () < deadline)
    {
      const auto text = read_resource (port, query_token, kJobsUri);
      ASSERT_TRUE (text.has_value ())
        << "the endpoint did not read the jobs resource\n"
        << to_utf8 (tail_of (application.output (), kLogTailLines));
      resource = *text;
      const auto current = job_with_id (resource, job_id);
      if (!current.isEmpty () && text_of (current, "state") != "running")
        {
          ended = current;
        }
      else
        {
          application.run ().wait_for_output (kMcpCallInterval);
        }
    }
  EXPECT_EQ (text_of (ended, "state"), "succeeded")
    << "the jobs resource holds:\n"
    << to_utf8 (resource) << "\n"
    << to_utf8 (tail_of (application.output (), kLogTailLines));

  // job_get agrees with the resource
  const QJsonObject arguments{
    { "id", job_id }
  };
  const auto report = call_tool (port, query_token, kJobGetTool, arguments);
  ASSERT_TRUE (report.ok ())
    << report.describe () << "\n"
    << to_utf8 (tail_of (application.output (), kLogTailLines));
  EXPECT_EQ (text_of (report.report, "status"), "applied") << report.describe ();
  EXPECT_EQ (
    text_of (report.report.value ("job").toObject (), "state"), "succeeded")
    << report.describe ();

  // The run ends through the tool, as in the life cycle test
  const auto quit = call_tool (port, full_token, kAppQuitTool);
  ASSERT_TRUE (quit.ok ()) << quit.describe ();
  expect_exit_code (
    application.run ().wait_for_exit (kQuitAfterStartup), EXIT_SUCCESS);
}

// The CLI of the official MCP Inspector lists the tools and calls a
// query with the token, and a call without the token fails
TEST_F (McpEndToEndTest, InspectorCliListsCallsAndRefusesACallWithoutToken)
{
  if (!inspector_is_configured ())
    {
      GTEST_SKIP () << kInspectorCommandVariable << " is not set";
    }
  McpApplication application (launcher_);
  const auto     port = application.wait_for_endpoint (kQuitAfterStartup);
  ASSERT_GT (port, 0)
    << "the endpoint did not start\n"
    << to_utf8 (tail_of (application.output (), kLogTailLines));
  const QByteArray full_token (kFullSecret);
  const auto       storage =
    launcher_.make_directory (QStringLiteral ("inspector-storage"));

  const auto list = run_inspector (
    launcher_, storage, port, { "--method", "tools/list" }, full_token);
  ASSERT_TRUE (list.finished) << list.describe (full_token);
  ASSERT_EQ (list.exit_code, 0) << list.describe (full_token);
  QStringList listed;
  for (
    const auto &tool :
    result_printed_by (list, full_token).value ("tools").toArray ())
    {
      listed << tool.toObject ().value ("name").toString ();
    }
  for (const auto &name : { kTrackListTool, kTrackSetNameTool, kAppQuitTool })
    {
      EXPECT_TRUE (listed.contains (QString::fromUtf8 (name)))
        << name << "\n"
        << list.describe (full_token);
    }

  // The report of the query is the text of the result
  const auto call = run_inspector (
    launcher_, storage, port,
    { "--method", "tools/call", "--tool-name", kTrackListTool,
      "--tool-args-json", "{}" },
    full_token);
  ASSERT_TRUE (call.finished) << call.describe (full_token);
  EXPECT_EQ (call.exit_code, 0) << call.describe (full_token);
  const auto call_result = result_printed_by (call, full_token);
  const auto report_text =
    call_result.value ("content")
      .toArray ()
      .first ()
      .toObject ()
      .value ("text")
      .toString ();
  const auto report = QJsonDocument::fromJson (report_text.toUtf8 ()).object ();
  EXPECT_EQ (text_of (report, "status"), "applied")
    << call.describe (full_token);
  EXPECT_FALSE (
    report.value ("result").toObject ().value ("items").toArray ().isEmpty ())
    << call.describe (full_token);

  // A call without the token fails: the server asks for authentication
  const auto unauthenticated = run_inspector (
    launcher_, storage, port,
    { "--method", "tools/call", "--tool-name", kTrackListTool,
      "--tool-args-json", "{}" });
  ASSERT_TRUE (unauthenticated.finished) << unauthenticated.describe ({});
  EXPECT_EQ (unauthenticated.exit_code, kInspectorAuthRequiredExitCode)
    << unauthenticated.describe ({});
  EXPECT_NE (unauthenticated.standard_error.indexOf ("auth_required"), -1)
    << unauthenticated.describe ({});

  const auto modern = run_inspector (
    launcher_, storage, port,
    { "--method", "tools/list", "--protocol-era", "modern" }, full_token);
  ASSERT_TRUE (modern.finished) << modern.describe (full_token);
  EXPECT_EQ (modern.exit_code, 0) << modern.describe (full_token);
  EXPECT_FALSE (
    result_printed_by (modern, full_token).value ("tools").toArray ().isEmpty ())
    << modern.describe (full_token);

  // The run ends through the tool, as in the life cycle test
  const auto quit = call_tool (port, full_token, kAppQuitTool);
  ASSERT_TRUE (quit.ok ()) << quit.describe ();
  expect_exit_code (
    application.run ().wait_for_exit (kQuitAfterStartup), EXIT_SUCCESS);
}

} // namespace zrythm::e2e
