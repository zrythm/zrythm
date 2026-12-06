// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

/**
 * @file
 * End-to-end tests of the host without a display: a run needs a
 * project, ends by itself, and reports how it ended.
 */

#include <chrono>
#include <cstdlib>
#include <optional>

#include <QDir>
#include <QFile>
#include <QIODevice>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStringList>

#include "launcher.h"
#include "mcp_client.h"

namespace zrythm::e2e
{

namespace
{

/**
 * Returns the arguments that create a project in @p parent_dir and
 * quit after the startup.
 */
QStringList
new_project_arguments (const QString &parent_dir)
{
  return {
    QStringLiteral ("--quit-after-startup"),
    QStringLiteral ("--new-project"),
    parent_dir,
  };
}

/** Returns the directory of the project that --new-project creates in
 * @p parent_dir. */
QString
created_project_dir (const QString &parent_dir)
{
  return parent_dir + QStringLiteral ("/Untitled Project");
}

/** Returns @p path with forward slashes, as a string literal of a
 * script holds it on every platform. */
QString
script_path_text (const QString &path)
{
  QString text = path;
  text.replace (QChar (u'\\'), QChar (u'/'));
  return text;
}

/** The ports that the log lines in @p output name as listening ports
 * of an endpoint, in order. */
QList<quint16>
listening_ports_in (const QString &output)
{
  static const QRegularExpression pattern (
    QStringLiteral ("MCP endpoint listening on 127\\.0\\.0\\.1:(\\d+)"));
  QList<quint16> ports;
  auto           matches = pattern.globalMatch (output);
  while (matches.hasNext ())
    {
      ports.append (matches.next ().captured (1).toUShort ());
    }
  return ports;
}

} // namespace

class HeadlessTest : public ::testing::Test
{
protected:
  ZrythmLauncher launcher_{ ZrythmLauncher::Host::Headless };
};

// --version prints the name and the version, and --help lists the
// options; both exit with success
TEST_F (HeadlessTest, VersionAndHelpExitWithSuccess)
{
  const auto version =
    launcher_.run ({ QStringLiteral ("--version") }, kExitsWithoutEventLoop);
  expect_exit_code (version, EXIT_SUCCESS);
  EXPECT_TRUE (version.standard_output.startsWith (QStringLiteral ("Zrythm ")))
    << version.describe ();
  EXPECT_TRUE (version.standard_output.contains (
    QString::fromUtf8 (ZRYTHM_E2E_APP_VERSION)))
    << version.describe ();

  const auto help =
    launcher_.run ({ QStringLiteral ("--help") }, kExitsWithoutEventLoop);
  expect_exit_code (help, EXIT_SUCCESS);
  for (
    const auto &option :
    { "--project <project>", "--new-project <directory>", "--script <file>",
      "--quit-after-startup" })
    {
      EXPECT_TRUE (help.standard_output.contains (QString::fromUtf8 (option)))
        << option << "\n"
        << help.describe ();
    }
}

// A run with no project is refused before the event loop, also with a
// token that would enable the MCP endpoint
TEST_F (HeadlessTest, RunWithoutProjectIsRefused)
{
  for (const auto &environment : { QProcessEnvironment{}, mcp_environment () })
    {
      const auto result =
        launcher_
          .start (
            { QStringLiteral ("--quit-after-startup") },
            RunOptions{ .environment = environment })
          .wait_for_exit (kExitsWithoutEventLoop);
      expect_exit_code (result, EXIT_FAILURE);
      EXPECT_TRUE (
        result.standard_error.contains (QStringLiteral ("--new-project")))
        << result.describe ();
      EXPECT_TRUE (result.standard_error.contains (QStringLiteral ("--project")))
        << result.describe ();
      EXPECT_EQ (
        count_lines_holding (
          result.standard_output, QStringLiteral ("Shutting down...")),
        0)
        << result.describe ();
    }
}

// --new-project creates a project that a later run opens; both runs end
// by themselves with success
TEST_F (HeadlessTest, CreatesAProjectThatLoads)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));

  const auto created =
    launcher_.run (new_project_arguments (parent_dir), kQuitAfterStartup);
  expect_exit_code (created, EXIT_SUCCESS);
  EXPECT_FALSE (has_error_lines (created.standard_output))
    << created.describe ();
  EXPECT_EQ (
    count_lines_holding (
      created.standard_output, QStringLiteral ("seconds after startup")),
    1)
    << created.describe ();
  EXPECT_EQ (
    count_lines_holding (
      created.standard_output, QStringLiteral ("Quitting with exit status 0")),
    1)
    << created.describe ();
  const QDir project_dir (created_project_dir (parent_dir));
  ASSERT_TRUE (
    QFile::exists (project_dir.filePath (QStringLiteral ("project.zpj"))))
    << to_utf8 (project_dir.absolutePath ());

  const auto opened = launcher_.run (
    {
      QStringLiteral ("--quit-after-startup"),
      QStringLiteral ("--project"),
      project_dir.absolutePath (),
    },
    kQuitAfterStartup);
  expect_exit_code (opened, EXIT_SUCCESS);
  EXPECT_FALSE (has_error_lines (opened.standard_output)) << opened.describe ();
  EXPECT_EQ (
    count_lines_holding (
      opened.standard_output, QStringLiteral ("Loading project from")),
    1)
    << opened.describe ();
}

// A project that does not exist ends the run with a failure
TEST_F (HeadlessTest, MissingProjectEndsTheRunWithFailure)
{
  const auto missing_project =
    launcher_.make_directory (QStringLiteral ("missing-project"))
    + QStringLiteral ("/missing.zpj");

  const auto result = launcher_.run (
    {
      QStringLiteral ("--quit-after-startup"),
      QStringLiteral ("--project"),
      missing_project,
    },
    kQuitAfterStartup);
  expect_exit_code (result, EXIT_FAILURE);
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("Loading project from")),
    1)
    << result.describe ();
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("Quitting with exit status 1")),
    1)
    << result.describe ();
}

// A --new-project that is refused ends the run with a failure
TEST_F (HeadlessTest, RefusedCreationEndsTheRunWithFailure)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  ASSERT_NO_FATAL_FAILURE (expect_exit_code (
    launcher_.run (new_project_arguments (parent_dir), kQuitAfterStartup),
    EXIT_SUCCESS));

  const auto second =
    launcher_.run (new_project_arguments (parent_dir), kQuitAfterStartup);
  expect_exit_code (second, EXIT_FAILURE);
  EXPECT_EQ (
    count_lines_holding (
      second.standard_output, QStringLiteral ("a project already exists at")),
    1)
    << second.describe ();
  EXPECT_EQ (
    count_lines_holding (
      second.standard_output, QStringLiteral ("Quitting with exit status 1")),
    1)
    << second.describe ();
}

// A requested script runs once the project is open, and the run ends
// when the script ended, without --quit-after-startup
TEST_F (HeadlessTest, ScriptEndsTheRun)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  const auto script = launcher_.write_file (
    QStringLiteral ("list_and_log.js"), QStringLiteral (R"js(
const tracks = zrythm.track.list ();
zrythm.app.log ({
  message: "tracks in the project: " + tracks.result.items.length });
)js"));

  const auto result = launcher_.run (
    {
      QStringLiteral ("--new-project"),
      parent_dir,
      QStringLiteral ("--script"),
      script,
    },
    kQuitAfterStartup);
  expect_exit_code (result, EXIT_SUCCESS);
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("ran to its end")),
    1)
    << result.describe ();
  // The script saw the tracks of the open project
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("tracks in the project: ")),
    1)
    << result.describe ();
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("Quitting with exit status 0")),
    1)
    << result.describe ();
}

// A script that throws ends the run with a failure, and the log names
// the line of the error
TEST_F (HeadlessTest, ScriptThatThrowsEndsTheRunWithFailure)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  const auto script = launcher_.write_file (
    QStringLiteral ("throws.js"),
    QStringLiteral ("throw new Error (\"boom\");"));

  const auto result = launcher_.run (
    {
      QStringLiteral ("--new-project"),
      parent_dir,
      QStringLiteral ("--script"),
      script,
    },
    kQuitAfterStartup);
  expect_exit_code (result, EXIT_FAILURE);
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("failed at line 1")),
    1)
    << result.describe ();
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("Quitting with exit status 1")),
    1)
    << result.describe ();
}

// A script that does not end is stopped at the timeout of the script
// service, and the run ends with a failure. The quit after startup and
// that timeout are both 5 seconds, so the quit is requested around the
// moment the script is stopped. The quit waits for the outcome of the
// script in either order
TEST_F (HeadlessTest, ScriptThatDoesNotEndIsStoppedAndExitsWithFailure)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  const auto script = launcher_.write_file (
    QStringLiteral ("endless.js"), QStringLiteral ("while (true) {}"));

  const auto result = launcher_.run (
    {
      QStringLiteral ("--quit-after-startup"),
      QStringLiteral ("--new-project"),
      parent_dir,
      QStringLiteral ("--script"),
      script,
    },
    kQuitAfterStartup);

  expect_exit_code (result, EXIT_FAILURE);
  // The outcome of the script reached the host before the quit went on
  EXPECT_EQ (
    count_lines_holding (result.standard_output, QStringLiteral ("was stopped")),
    1)
    << result.describe ();
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("Quitting with exit status 1")),
    1)
    << result.describe ();
}

// A script that asks for another project ends the open one and opens
// the other; the run ends with success once the other project is open
TEST_F (HeadlessTest, ScriptLoadsAnotherProject)
{
  const auto other_parent =
    launcher_.make_directory (QStringLiteral ("other-projects"));
  ASSERT_NO_FATAL_FAILURE (expect_exit_code (
    launcher_.run (new_project_arguments (other_parent), kQuitAfterStartup),
    EXIT_SUCCESS));
  const auto script = launcher_.write_file (
    QStringLiteral ("load_another_project.js"),
    QStringLiteral (R"js(
const loaded = zrythm.project.load ({
  path: "%1", discard_unsaved_changes: true });
if (loaded.status !== "applied")
  throw new Error ("the load was refused: " + loaded.message);
)js")
      .arg (script_path_text (created_project_dir (other_parent))));

  const auto result = launcher_.run (
    {
      QStringLiteral ("--new-project"),
      launcher_.make_directory (QStringLiteral ("projects")),
      QStringLiteral ("--script"),
      script,
    },
    kQuitAfterStartup);

  expect_exit_code (result, EXIT_SUCCESS);
  EXPECT_FALSE (has_error_lines (result.standard_output)) << result.describe ();
  // The run creates its own project, then the script loads the other
  // one: a load is the only step that reports itself this way
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("Loading project from")),
    1)
    << result.describe ();
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("ran to its end")),
    1)
    << result.describe ();
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("Quitting with exit status 0")),
    1)
    << result.describe ();
}

// A script that edits the project and saves it ends a run with
// success after the save, and a later run on the saved project sees
// the edit
TEST_F (HeadlessTest, ScriptSavesTheProjectForALaterRun)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  const auto edit_and_save = launcher_.write_file (
    QStringLiteral ("edit_and_save.js"), QStringLiteral (R"js(
const tracks = zrythm.track.list ();
const renamed = zrythm.track.set_name (
  { track: tracks.result.items[0].uuid, new_name: "Saved By Script" },
  tracks.revision_after);
if (renamed.status !== "applied")
  throw new Error ("the edit was refused: " + renamed.message);
const saved = zrythm.project.save ();
if (saved.status !== "applied")
  throw new Error ("the save was refused: " + saved.message);
)js"));
  const auto list_first_track = launcher_.write_file (
    QStringLiteral ("list_first_track.js"), QStringLiteral (R"js(
const tracks = zrythm.track.list ();
zrythm.app.log ({ message: "first track: " + tracks.result.items[0].name });
)js"));
  const auto project_dir = created_project_dir (parent_dir);

  const auto saved = launcher_.run (
    {
      QStringLiteral ("--new-project"),
      parent_dir,
      QStringLiteral ("--script"),
      edit_and_save,
    },
    kQuitAfterStartup);

  expect_exit_code (saved, EXIT_SUCCESS);
  EXPECT_FALSE (has_error_lines (saved.standard_output)) << saved.describe ();
  EXPECT_EQ (
    count_lines_holding (
      saved.standard_output, QStringLiteral ("ran to its end")),
    1)
    << saved.describe ();

  const auto reopened = launcher_.run (
    {
      QStringLiteral ("--project"),
      project_dir,
      QStringLiteral ("--script"),
      list_first_track,
    },
    kQuitAfterStartup);

  expect_exit_code (reopened, EXIT_SUCCESS);
  EXPECT_EQ (
    count_lines_holding (
      reopened.standard_output,
      QStringLiteral ("[app.log] first track: Saved By Script")),
    1)
    << reopened.describe ();
}

// A script waits for a save with yield and reads the outcome of the
// save; a later run on the saved project sees the edit
TEST_F (HeadlessTest, ScriptWaitsForASaveAndReadsItsOutcome)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  const auto edit_save_and_wait = launcher_.write_file (
    QStringLiteral ("edit_save_and_wait.js"), QStringLiteral (R"js(
const tracks = zrythm.track.list ();
const renamed = zrythm.track.set_name (
  { track: tracks.result.items[0].uuid, new_name: "Saved With Yield" },
  tracks.revision_after);
if (renamed.status !== "applied")
  throw new Error ("the edit was refused: " + renamed.message);
const saving = zrythm.project.save ();
if (saving.status !== "applied")
  throw new Error ("the save was refused: " + saving.message);
zrythm.app.log ({
  message: "save started: " + saving.status + ", job: " + saving.job.state });
const saved = yield saving;
zrythm.app.log ({
  message: "save ended: " + saved.status + ", job: " + saved.job.state });
if (saved.status !== "applied")
  throw new Error ("the save failed: " + saved.message);
)js"));
  const auto list_first_track = launcher_.write_file (
    QStringLiteral ("list_first_track.js"), QStringLiteral (R"js(
const tracks = zrythm.track.list ();
zrythm.app.log ({ message: "first track: " + tracks.result.items[0].name });
)js"));
  const auto project_dir = created_project_dir (parent_dir);

  const auto saved = launcher_.run (
    {
      QStringLiteral ("--new-project"),
      parent_dir,
      QStringLiteral ("--script"),
      edit_save_and_wait,
    },
    kQuitAfterStartup);

  expect_exit_code (saved, EXIT_SUCCESS);
  EXPECT_FALSE (has_error_lines (saved.standard_output)) << saved.describe ();
  EXPECT_EQ (
    count_lines_holding (
      saved.standard_output,
      QStringLiteral ("[app.log] save started: applied, job: running")),
    1)
    << saved.describe ();
  EXPECT_EQ (
    count_lines_holding (
      saved.standard_output,
      QStringLiteral ("[app.log] save ended: applied, job: succeeded")),
    1)
    << saved.describe ();
  EXPECT_EQ (
    count_lines_holding (
      saved.standard_output, QStringLiteral ("ran to its end")),
    1)
    << saved.describe ();

  const auto reopened = launcher_.run (
    {
      QStringLiteral ("--project"),
      project_dir,
      QStringLiteral ("--script"),
      list_first_track,
    },
    kQuitAfterStartup);

  expect_exit_code (reopened, EXIT_SUCCESS);
  EXPECT_EQ (
    count_lines_holding (
      reopened.standard_output,
      QStringLiteral ("[app.log] first track: Saved With Yield")),
    1)
    << reopened.describe ();
}

// A script that saves the project to another directory writes a copy
// that a later run opens with the edits of the first run; in that run
// a Save As onto the open project is refused
TEST_F (HeadlessTest, ScriptSavesTheProjectToAnotherDirectory)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  const auto copy_dir = parent_dir + QStringLiteral ("/Saved Copy");
  const auto edit_and_save_as = launcher_.write_file (
    QStringLiteral ("edit_and_save_as.js"),
    QStringLiteral (R"js(
const tracks = zrythm.track.list ();
const renamed = zrythm.track.set_name (
  { track: tracks.result.items[0].uuid, new_name: "Saved Elsewhere" },
  tracks.revision_after);
if (renamed.status !== "applied")
  throw new Error ("the edit was refused: " + renamed.message);
const saved = zrythm.project.save_as ({ path: "%1", overwrite: false });
if (saved.status !== "applied")
  throw new Error ("the save was refused: " + saved.message);
)js")
      .arg (script_path_text (copy_dir)));
  const auto check_the_copy = launcher_.write_file (
    QStringLiteral ("check_the_copy.js"),
    QStringLiteral (R"js(
const tracks = zrythm.track.list ();
zrythm.app.log ({ message: "first track: " + tracks.result.items[0].name });
const onto_the_open_project = zrythm.project.save_as ({
  path: "%1", overwrite: false });
if (onto_the_open_project.refusal_kind !== "invalid_parameter")
  throw new Error ("expected invalid_parameter, got: "
    + onto_the_open_project.status + " " + onto_the_open_project.message);
)js")
      .arg (script_path_text (copy_dir)));

  const auto saved = launcher_.run (
    {
      QStringLiteral ("--new-project"),
      parent_dir,
      QStringLiteral ("--script"),
      edit_and_save_as,
    },
    kQuitAfterStartup);

  expect_exit_code (saved, EXIT_SUCCESS);
  EXPECT_FALSE (has_error_lines (saved.standard_output)) << saved.describe ();

  const auto reopened = launcher_.run (
    {
      QStringLiteral ("--project"),
      copy_dir,
      QStringLiteral ("--script"),
      check_the_copy,
    },
    kQuitAfterStartup);

  expect_exit_code (reopened, EXIT_SUCCESS);
  EXPECT_FALSE (has_error_lines (reopened.standard_output))
    << reopened.describe ();
  // The copy holds the edit, and its directory is the project of the run
  EXPECT_EQ (
    count_lines_holding (
      reopened.standard_output,
      QStringLiteral ("[app.log] first track: Saved Elsewhere")),
    1)
    << reopened.describe ();
  EXPECT_EQ (
    count_lines_holding (
      reopened.standard_output, QStringLiteral ("ran to its end")),
    1)
    << reopened.describe ();
}

// A run with the MCP endpoint keeps running until the quit tool ends
// it with success
TEST_F (HeadlessTest, QuitToolEndsAnMcpRun)
{
  auto run = launcher_.start (
    {
      QStringLiteral ("--new-project"),
      launcher_.make_directory (QStringLiteral ("projects")),
    },
    RunOptions{ .environment = mcp_environment () });
  const auto deadline = std::chrono::steady_clock::now () + kQuitAfterStartup;
  auto       port = std::optional<quint16>{};
  while (
    run.is_running () && std::chrono::steady_clock::now () < deadline
    && !port.has_value ())
    {
      port = listening_port_in (run.standard_output () + run.standard_error ());
      if (!port.has_value ())
        {
          run.wait_for_output (kMcpCallInterval);
        }
    }
  ASSERT_TRUE (port.has_value ())
    << "the endpoint did not start\n"
    << to_utf8 (run.standard_output () + run.standard_error ());

  const auto quit = call_tool (*port, QByteArray (kFullSecret), kAppQuitTool);
  ASSERT_TRUE (quit.ok ()) << quit.describe ();

  const auto result = run.wait_for_exit (kQuitAfterStartup);
  expect_exit_code (result, EXIT_SUCCESS);
  EXPECT_EQ (
    count_lines_holding (
      without_color_codes (result.standard_output + result.standard_error),
      QStringLiteral ("Quitting with exit status 0")),
    1)
    << result.describe ();
}

// The reply of a project_load call reaches the client before the open
// project ends, and the project that was opened is served by an
// endpoint of its own
TEST_F (HeadlessTest, ProjectLoadToolRepliesAndTheNewProjectServesOn)
{
  const auto other_parent =
    launcher_.make_directory (QStringLiteral ("other-projects"));
  ASSERT_NO_FATAL_FAILURE (expect_exit_code (
    launcher_.run (new_project_arguments (other_parent), kQuitAfterStartup),
    EXIT_SUCCESS));
  auto run = launcher_.start (
    {
      QStringLiteral ("--new-project"),
      launcher_.make_directory (QStringLiteral ("projects")),
    },
    RunOptions{ .environment = mcp_environment () });
  // Waits for the log of the run to name @p count listening ports and
  // returns the last one
  const auto wait_for_port = [&] (qsizetype count) {
    const auto deadline = std::chrono::steady_clock::now () + kQuitAfterStartup;
    while (run.is_running () && std::chrono::steady_clock::now () < deadline)
      {
        const auto ports =
          listening_ports_in (run.standard_output () + run.standard_error ());
        if (ports.size () >= count)
          {
            return std::optional<quint16>{ ports.last () };
          }
        run.wait_for_output (kMcpCallInterval);
      }
    return std::optional<quint16>{};
  };
  const auto first_port = wait_for_port (1);
  ASSERT_TRUE (first_port.has_value ())
    << "the endpoint did not start\n"
    << to_utf8 (run.standard_output () + run.standard_error ());

  // The endpoint answers before the project of the run is open, and
  // the load is refused until it is. The call that applies must get
  // its reply.
  const auto load = [&] {
    return call_tool (
      *first_port, QByteArray (kFullSecret), QByteArray ("project_load"),
      QJsonObject{
        { "path",                    created_project_dir (other_parent) },
        { "discard_unsaved_changes", true                               }
    });
  };
  auto       loaded = load ();
  const auto deadline = std::chrono::steady_clock::now () + kQuitAfterStartup;
  while (
    loaded.report.value ("status").toString () != QStringLiteral ("applied")
    && run.is_running () && std::chrono::steady_clock::now () < deadline)
    {
      run.wait_for_output (kMcpCallInterval);
      loaded = load ();
    }
  EXPECT_EQ (
    loaded.report.value ("status").toString (), QStringLiteral ("applied"))
    << loaded.describe ();

  const auto second_port = wait_for_port (2);
  ASSERT_TRUE (second_port.has_value ())
    << "the endpoint of the opened project did not start\n"
    << to_utf8 (run.standard_output () + run.standard_error ());
  const auto tracks = call_tool (
    *second_port, QByteArray (kFullSecret), QByteArray (kTrackListTool));
  EXPECT_EQ (
    tracks.report.value ("status").toString (), QStringLiteral ("applied"))
    << tracks.describe ();
  const auto quit =
    call_tool (*second_port, QByteArray (kFullSecret), kAppQuitTool);
  ASSERT_TRUE (quit.ok ()) << quit.describe ();

  const auto result = run.wait_for_exit (kQuitAfterStartup);
  expect_exit_code (result, EXIT_SUCCESS);
  EXPECT_FALSE (has_error_lines (result.standard_output + result.standard_error))
    << result.describe ();
}

// A save that fails in the host ends the run with a failure
TEST_F (HeadlessTest, ScriptWhoseSaveFailsEndsTheRunWithFailure)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  const auto read_only = launcher_.make_directory (QStringLiteral ("read-only"));
  // Gives the permissions back for the removal of the directory of the run
  struct Permissions
  {
    QString path;
    ~Permissions ()
    {
      QFile::setPermissions (
        path,
        QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    }
  } permissions{ read_only };
  EXPECT_TRUE (
    QFile::setPermissions (
      read_only, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
  // A user that may write anyway cannot make the save fail this way
  if (
    QFile probe (read_only + QStringLiteral ("/probe"));
    probe.open (QIODevice::WriteOnly))
    {
      GTEST_SKIP ()
        << "this user writes to a directory without write "
           "permission";
    }
  const auto script = launcher_.write_file (
    QStringLiteral ("save_into_read_only.js"),
    QStringLiteral (R"js(
const saved = zrythm.project.save_as ({
  path: "%1", overwrite: false });
if (saved.status !== "applied")
  throw new Error ("the save was refused: " + saved.message);
)js")
      .arg (script_path_text (read_only + QStringLiteral ("/Copy"))));

  const auto result = launcher_.run (
    {
      QStringLiteral ("--new-project"),
      parent_dir,
      QStringLiteral ("--script"),
      script,
    },
    kQuitAfterStartup);

  expect_exit_code (result, EXIT_FAILURE);
  EXPECT_EQ (
    count_lines_holding (
      without_color_codes (result.standard_output + result.standard_error),
      QStringLiteral ("Quitting with exit status 1")),
    1)
    << result.describe ();
}

} // namespace zrythm::e2e
