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
#include <QProcessEnvironment>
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

} // namespace zrythm::e2e
