// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cstdlib>

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

#include "launcher.h"
#include "mcp_client.h"

namespace zrythm::e2e
{

namespace
{

/**
 * Writes @p source to the file @p name below the temporary tree of
 * @p launcher and returns the absolute path of the file.
 */
QString
write_script (
  const ZrythmLauncher &launcher,
  const QString        &name,
  const QString        &source)
{
  return launcher.write_file (name, source);
}

/**
 * Returns the arguments that create a project in @p parent_dir, run
 * @p script against it, and quit after the startup.
 */
QStringList
script_arguments (const QString &parent_dir, const QString &script)
{
  return {
    QStringLiteral ("--dummy"),       QStringLiteral ("--quit-after-startup"),
    QStringLiteral ("--new-project"), parent_dir,
    QStringLiteral ("--script"),      script,
  };
}

/** The kinds of the journal entries whose command texts hold @p text. */
QStringList
kinds_of_entries_naming (const QJsonArray &journal, const QString &text)
{
  const auto is_text = [&text] (const auto &command_text) {
    return command_text.toString () == text;
  };
  QStringList kinds;
  for (const auto &entry : journal)
    {
      const auto object = entry.toObject ();
      if (
        std::ranges::any_of (object.value ("command_texts").toArray (), is_text))
        {
          kinds << object.value ("kind").toString ();
        }
    }
  return kinds;
}

/** Reads the journal until it holds the push of a "Rename Track". */
bool
wait_for_the_rename (quint16 port, McpRunResult &result)
{
  const auto answer = call_read_journal (port);
  if (!answer)
    {
      return false;
    }
  result.last_answer = *answer;
  const auto entries = journal_entries_of (*answer);
  if (!entries)
    {
      return false;
    }
  result.journal = *entries;
  return kinds_of_entries_naming (*entries, QStringLiteral ("Rename Track"))
    .contains (QStringLiteral ("push"));
}

} // namespace

class ScriptTest : public ::testing::Test
{
protected:
  ZrythmLauncher launcher_;
};

// --script runs the script once the requested project is loaded: the
// edit of the script enters the undo history, and the history.undo of
// the script is refused because the step of the script is open
TEST_F (ScriptTest, EditsTheProjectAndCannotUndoInsideTheRun)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  const auto script = write_script (
    launcher_, QStringLiteral ("rename_and_undo.js"), QStringLiteral (R"js(
const tracks = zrythm.track.list ();
const track = tracks.result.items[0];
const renamed = zrythm.track.set_name (
  { track: track.uuid, new_name: "Renamed by the script" },
  tracks.revision_after);
const undone = zrythm.history.undo (renamed.revision_after);
if (undone.status !== "refused")
  throw new Error ("the undo inside the run was not refused");
)js"));

  const auto run = run_with_mcp (
    launcher_, script_arguments (parent_dir, script), wait_for_the_rename);

  expect_exit_code (run.run, EXIT_SUCCESS);
  EXPECT_EQ (
    count_lines_holding (
      run.run.standard_output, QStringLiteral ("ran to its end")),
    1)
    << run.run.describe ();
  // the journal holds the push of the edit and no undo
  EXPECT_EQ (
    kinds_of_entries_naming (run.journal, QStringLiteral ("Rename Track")),
    (QStringList{ QStringLiteral ("push") }))
    << run.run.describe () << run.describe_journal ();
}

// A script that does not end is stopped at the timeout of the script
// service, and the application quits with a failure
TEST_F (ScriptTest, ScriptThatDoesNotEndIsStoppedAndExitsWithFailure)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  const auto script = write_script (
    launcher_, QStringLiteral ("endless.js"),
    QStringLiteral ("while (true) {}"));

  const auto result =
    launcher_.run (script_arguments (parent_dir, script), kQuitAfterStartup);

  expect_exit_code (result, EXIT_FAILURE);
  EXPECT_EQ (
    count_lines_holding (result.standard_output, QStringLiteral ("was stopped")),
    1)
    << result.describe ();
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("Startup did not finish within")),
    0)
    << result.describe ();
}

// A script that throws makes the application exit with a failure, and
// the log names the line and the message of the error. A relative path
// is taken from the working directory
TEST_F (ScriptTest, ScriptThatThrowsExitsWithFailure)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  write_script (
    launcher_, QStringLiteral ("working-dir/throws.js"),
    QStringLiteral ("throw new Error (\"boom\");"));

  const auto result = launcher_.run (
    script_arguments (parent_dir, QStringLiteral ("throws.js")),
    kQuitAfterStartup);

  expect_exit_code (result, EXIT_FAILURE);
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("failed at line 1")),
    1)
    << result.describe ();
  EXPECT_EQ (
    count_lines_holding (result.standard_output, QStringLiteral ("boom")), 1)
    << result.describe ();
}

// An edit without the expected revision is refused and leaves the
// project as it is; the run ends with success
TEST_F (ScriptTest, EditWithoutTheRevisionIsRefused)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  const auto script = write_script (
    launcher_, QStringLiteral ("no_revision.js"), QStringLiteral (R"js(
const first = zrythm.track.list ().result.items[0];
const refused = zrythm.track.set_name (
  { track: first.uuid, new_name: "Without a revision" });
const after = zrythm.track.list ().result.items[0];
zrythm.app.log ({
  message: "set_name without a revision: " + refused.status + " ("
           + refused.refusal_kind + "); name unchanged: "
           + (first.name === after.name) });
)js"));

  const auto result =
    launcher_.run (script_arguments (parent_dir, script), kQuitAfterStartup);

  expect_exit_code (result, EXIT_SUCCESS);
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output,
      QStringLiteral (
        "set_name without a revision: refused (missing_revision); name unchanged: true")),
    1)
    << result.describe ();
}

// A script that starts playback and then edits the structure runs its
// edits through the undo stack of the session while the engine
// processes: every edit applies, and the run ends with success
TEST_F (ScriptTest, EditsTheStructureWhileTheEngineRuns)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  const auto script = write_script (
    launcher_, QStringLiteral ("structure_edits.js"), QStringLiteral (R"js(
const before = zrythm.track.list ();
const played = zrythm.transport.play (before.revision_after);
const first = zrythm.track.add ({ type: "Audio" }, played.revision_after);
const second = zrythm.track.add ({ type: "Audio" }, first.revision_after);
const removed = zrythm.track.remove (
  { tracks: [first.result.track] }, second.revision_after);
const after = zrythm.track.list ();
zrythm.app.log ({
  message: "edits while playing: " + played.status + ", " + first.status
           + ", " + second.status + ", " + removed.status
           + "; tracks added: "
           + (after.result.items.length - before.result.items.length)
});
)js"));

  const auto result =
    launcher_.run (script_arguments (parent_dir, script), kQuitAfterStartup);

  expect_exit_code (result, EXIT_SUCCESS);
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output,
      QStringLiteral (
        "edits while playing: applied, applied, applied, applied; tracks added: 1")),
    1)
    << result.describe ();
}

// --script without a project to open or create is refused before the
// event loop starts
TEST_F (ScriptTest, ScriptOptionNeedsAProject)
{
  const auto result = launcher_.run (
    {
      QStringLiteral ("--dummy"),
      QStringLiteral ("--quit-after-startup"),
      QStringLiteral ("--script"),
      QStringLiteral ("rename.js"),
    },
    kExitsWithoutEventLoop);

  expect_exit_code (result, EXIT_FAILURE);
  EXPECT_TRUE (result.standard_error.contains (QStringLiteral ("--script")))
    << result.describe ();
}

// --script given twice is refused before a project is created
TEST_F (ScriptTest, ScriptOptionGivenTwiceExitsWithFailure)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  const auto result = launcher_.run (
    {
      QStringLiteral ("--dummy"),
      QStringLiteral ("--quit-after-startup"),
      QStringLiteral ("--new-project"),
      parent_dir,
      QStringLiteral ("--script"),
      QStringLiteral ("first.js"),
      QStringLiteral ("--script"),
      QStringLiteral ("second.js"),
    },
    kExitsWithoutEventLoop);

  expect_exit_code (result, EXIT_FAILURE);
  EXPECT_TRUE (result.standard_error.contains (QStringLiteral ("--script")))
    << result.describe ();
  EXPECT_TRUE (ZrythmLauncher::tree_entries (parent_dir).isEmpty ())
    << to_utf8 (parent_dir);
}

// An empty or blank value of --script is refused before a project is
// created
TEST_F (ScriptTest, ScriptOptionWithoutFileExitsWithFailure)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  for (const auto &file : { QString{}, QStringLiteral ("   ") })
    {
      const auto result = launcher_.run (
        script_arguments (parent_dir, file), kExitsWithoutEventLoop);

      expect_exit_code (result, EXIT_FAILURE);
      EXPECT_TRUE (result.standard_error.contains (QStringLiteral ("--script")))
        << result.describe ();
      EXPECT_TRUE (ZrythmLauncher::tree_entries (parent_dir).isEmpty ())
        << to_utf8 (parent_dir);
    }
}

// A script file that does not exist makes the application exit with a
// failure
TEST_F (ScriptTest, MissingScriptFileExitsWithFailure)
{
  const auto parent_dir = launcher_.make_directory (QStringLiteral ("projects"));
  const auto missing =
    launcher_.make_directory (QStringLiteral ("scripts"))
    + QStringLiteral ("/missing.js");

  const auto result =
    launcher_.run (script_arguments (parent_dir, missing), kQuitAfterStartup);

  expect_exit_code (result, EXIT_FAILURE);
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("could not be read")),
    1)
    << result.describe ();
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("Startup did not finish within")),
    0)
    << result.describe ();
}

// A project that does not load drops the script: the script does not
// run, and the log says so
TEST_F (ScriptTest, AFailedLoadDropsTheScript)
{
  const auto missing_project =
    launcher_.make_directory (QStringLiteral ("missing-project"))
    + QStringLiteral ("/missing.zpj");
  const auto script = write_script (
    launcher_, QStringLiteral ("list.js"),
    QStringLiteral ("zrythm.track.list ();"));

  const auto result = launcher_.run (
    {
      QStringLiteral ("--dummy"),
      QStringLiteral ("--quit-after-startup"),
      QStringLiteral ("--project"),
      missing_project,
      QStringLiteral ("--script"),
      script,
    },
    kQuitAfterStartup);

  expect_exit_code (result, EXIT_FAILURE);
  EXPECT_EQ (
    count_lines_holding (result.standard_output, QStringLiteral ("was not run")),
    1)
    << result.describe ();
  EXPECT_EQ (
    count_lines_holding (
      result.standard_output, QStringLiteral ("ran to its end")),
    0)
    << result.describe ();
}

} // namespace zrythm::e2e
