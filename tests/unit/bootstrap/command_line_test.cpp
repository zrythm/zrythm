// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense
#include "zrythm-config.h"

#include <cstdlib>

#include "bootstrap/command_line.h"
#include "utils/utf8_string.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QStringList>

#include "helpers/scoped_qcoreapplication.h"

#include <gtest/gtest.h>

using namespace Qt::StringLiterals;

namespace zrythm::bootstrap::command_line
{

namespace
{

/** Parses @p arguments with a parser that holds the options. */
void
parse_arguments (QCommandLineParser &parser, const QStringList &arguments)
{
  add_options (parser);
  const auto parsed = parser.parse (arguments);
  EXPECT_TRUE (parsed)
    << utils::Utf8String::from_qstring (parser.errorText ()).view ();
}

/** Returns the message of read () for arguments it refuses. */
QString
refusal_of (const QStringList &arguments)
{
  QCommandLineParser parser;
  parse_arguments (parser, arguments);
  const auto result = read (parser);
  EXPECT_FALSE (result.has_value ());
  return result ? QString{} : result.error ();
}

/** Returns the request of read () for arguments it accepts. */
Request
request_of (const QStringList &arguments)
{
  QCommandLineParser parser;
  parse_arguments (parser, arguments);
  const auto result = read (parser);
  EXPECT_TRUE (result.has_value ());
  return result ? *result : Request{};
}

/** Returns @p path, a relative path, resolved from the working directory. */
std::filesystem::path
in_working_directory (const QString &path)
{
  return utils::Utf8String::from_qstring (QDir::currentPath ()).to_path ()
         / utils::Utf8String::from_qstring (path).to_path ();
}

const QStringList kApplication{ u"zrythm"_s };

} // namespace

// --script given twice is refused
TEST (CommandLineTest, ScriptGivenTwiceIsRefused)
{
  EXPECT_EQ (
    refusal_of (
      { u"zrythm"_s, u"--script"_s, u"a.js"_s, u"--script"_s, u"b.js"_s,
        u"--project"_s, u"p"_s }),
    u"Give --script only once."_s);
}

// --script without a file is refused
TEST (CommandLineTest, ScriptWithoutFileIsRefused)
{
  EXPECT_EQ (
    refusal_of ({ u"zrythm"_s, u"--script"_s, u""_s, u"--project"_s, u"p"_s }),
    u"Option --script needs a file."_s);
}

// --script without a project to open or create is refused
TEST (CommandLineTest, ScriptWithoutProjectIsRefused)
{
  EXPECT_EQ (
    refusal_of ({ u"zrythm"_s, u"--script"_s, u"a.js"_s }),
    u"Option --script needs --new-project, --project or a project."_s);
}

// --project without a project is refused
TEST (CommandLineTest, ProjectWithoutPathIsRefused)
{
  EXPECT_EQ (
    refusal_of ({ u"zrythm"_s, u"--project"_s, u""_s }),
    u"Option --project needs a project."_s);
}

// --project given twice is refused
TEST (CommandLineTest, ProjectGivenTwiceIsRefused)
{
  EXPECT_EQ (
    refusal_of ({ u"zrythm"_s, u"--project"_s, u"a"_s, u"--project"_s, u"b"_s }),
    u"Give --project only once."_s);
}

// Every project argument is checked, also a later one
TEST (CommandLineTest, BlankLaterProjectArgumentIsRefused)
{
  EXPECT_EQ (
    refusal_of ({ u"zrythm"_s, u"a"_s, u" "_s }),
    u"A project argument cannot be empty."_s);
}

// A project argument together with --project is refused
TEST (CommandLineTest, ProjectArgumentAndProjectAreRefused)
{
  EXPECT_EQ (
    refusal_of ({ u"zrythm"_s, u"--project"_s, u"a"_s, u"b"_s }),
    u"A project argument cannot be used together with --project."_s);
}

// An empty project argument is refused
TEST (CommandLineTest, EmptyProjectArgumentIsRefused)
{
  EXPECT_EQ (
    refusal_of ({ u"zrythm"_s, u""_s }),
    u"A project argument cannot be empty."_s);
}

// --new-project given twice is refused
TEST (CommandLineTest, NewProjectGivenTwiceIsRefused)
{
  EXPECT_EQ (
    refusal_of (
      { u"zrythm"_s, u"--new-project"_s, u"a"_s, u"--new-project"_s, u"b"_s }),
    u"Give --new-project only once."_s);
}

// --new-project-with-template given twice is refused
TEST (CommandLineTest, TemplateGivenTwiceIsRefused)
{
  EXPECT_EQ (
    refusal_of (
      { u"zrythm"_s, u"--new-project"_s, u"p"_s, u"--new-project-with-template"_s,
        u"a"_s, u"--new-project-with-template"_s, u"b"_s }),
    u"Give --new-project-with-template only once."_s);
}

// --new-project-with-template without --new-project is refused
TEST (CommandLineTest, TemplateWithoutNewProjectIsRefused)
{
  EXPECT_EQ (
    refusal_of ({ u"zrythm"_s, u"--new-project-with-template"_s, u"t"_s }),
    u"Option --new-project-with-template needs --new-project."_s);
}

// --new-project without a directory is refused
TEST (CommandLineTest, NewProjectWithoutDirectoryIsRefused)
{
  EXPECT_EQ (
    refusal_of ({ u"zrythm"_s, u"--new-project"_s, u""_s }),
    u"Option --new-project needs a directory."_s);
}

// --project together with --new-project is refused
TEST (CommandLineTest, ProjectAndNewProjectAreRefused)
{
  EXPECT_EQ (
    refusal_of (
      { u"zrythm"_s, u"--project"_s, u"p"_s, u"--new-project"_s, u"d"_s }),
    u"Options --project and --new-project cannot be used together."_s);
}

// A project argument together with --new-project is refused
TEST (CommandLineTest, ProjectArgumentAndNewProjectAreRefused)
{
  EXPECT_EQ (
    refusal_of ({ u"zrythm"_s, u"p"_s, u"--new-project"_s, u"d"_s }),
    u"A project argument cannot be used together with --new-project."_s);
}

// --new-project-with-template without a directory is refused
TEST (CommandLineTest, TemplateWithoutDirectoryIsRefused)
{
  EXPECT_EQ (
    refusal_of (
      { u"zrythm"_s, u"--new-project"_s, u"d"_s,
        u"--new-project-with-template"_s, u""_s }),
    u"Option --new-project-with-template needs a directory."_s);
}

// --user-data-dir without a directory is refused
TEST (CommandLineTest, UserDataDirWithoutDirectoryIsRefused)
{
  EXPECT_EQ (
    refusal_of ({ u"zrythm"_s, u"--user-data-dir"_s, u""_s }),
    u"Option --user-data-dir needs a directory."_s);
}

// --user-data-dir given twice is refused
TEST (CommandLineTest, UserDataDirGivenTwiceIsRefused)
{
  EXPECT_EQ (
    refusal_of (
      { u"zrythm"_s, u"--user-data-dir"_s, u"a"_s, u"--user-data-dir"_s,
        u"b"_s }),
    u"Give --user-data-dir only once."_s);
}

// A command line without options requests nothing
TEST (CommandLineTest, BareCommandLineRequestsNothing)
{
  const auto request = request_of (kApplication);
  EXPECT_FALSE (requests_project (request));
  EXPECT_FALSE (request.project_to_open.has_value ());
  EXPECT_FALSE (request.new_project_parent_dir.has_value ());
  EXPECT_FALSE (request.new_project_template_dir.has_value ());
  EXPECT_FALSE (request.script_file.has_value ());
  EXPECT_FALSE (request.user_data_dir.has_value ());
  EXPECT_FALSE (request.dummy_engine);
  EXPECT_FALSE (request.quit_after_startup);
}

// A project path that is not an existing directory is taken as a
// project file and resolves to its directory
TEST (CommandLineTest, ReadsTheProjectFileAsItsDirectory)
{
  const auto request =
    request_of ({ u"zrythm"_s, u"--project"_s, u"songs/song.zpj"_s });
  ASSERT_TRUE (request.project_to_open.has_value ());
  EXPECT_EQ (*request.project_to_open, in_working_directory (u"songs"_s));
  EXPECT_TRUE (requests_project (request));
}

// A project argument that is a directory names the project directory
TEST (CommandLineTest, ReadsTheProjectArgument)
{
  const auto directory = QDir::tempPath ();
  const auto request = request_of ({ u"zrythm"_s, directory });
  ASSERT_TRUE (request.project_to_open.has_value ());
  EXPECT_EQ (
    *request.project_to_open,
    utils::Utf8String::from_qstring (directory).to_path ());
}

// --new-project and --new-project-with-template are read as absolute paths
TEST (CommandLineTest, ReadsTheNewProjectAndItsTemplate)
{
  const auto request = request_of (
    { u"zrythm"_s, u"--new-project"_s, u"songs/new"_s,
      u"--new-project-with-template"_s, u"templates/rock"_s });
  EXPECT_FALSE (request.project_to_open.has_value ());
  ASSERT_TRUE (request.new_project_parent_dir.has_value ());
  EXPECT_EQ (
    *request.new_project_parent_dir, in_working_directory (u"songs/new"_s));
  ASSERT_TRUE (request.new_project_template_dir.has_value ());
  EXPECT_EQ (
    *request.new_project_template_dir,
    in_working_directory (u"templates/rock"_s));
  EXPECT_TRUE (requests_project (request));
}

// --script, --user-data-dir, --dummy and --quit-after-startup are read
TEST (CommandLineTest, ReadsTheScriptAndTheFlags)
{
  const auto request = request_of (
    { u"zrythm"_s, u"--project"_s, u"p"_s, u"--script"_s, u"scripts/a.js"_s,
      u"--user-data-dir"_s, u"data"_s, u"--dummy"_s, u"--quit-after-startup"_s });
  ASSERT_TRUE (request.script_file.has_value ());
  EXPECT_EQ (*request.script_file, in_working_directory (u"scripts/a.js"_s));
  ASSERT_TRUE (request.user_data_dir.has_value ());
  EXPECT_EQ (*request.user_data_dir, in_working_directory (u"data"_s));
  EXPECT_TRUE (request.dummy_engine);
  EXPECT_TRUE (request.quit_after_startup);
}

// parse() sets the identity that the --version output and the settings
// use, and reads the arguments of the application
TEST (CommandLineTest, ParseSetsTheIdentityAndReadsTheArguments)
{
  int                                  argc = 3;
  char                                 arg0[] = "zrythm";
  char                                 arg1[] = "--project";
  char                                 arg2[] = "songs/song.zpj";
  char *                               argv[] = { arg0, arg1, arg2, nullptr };
  test_helpers::ScopedQCoreApplication app (argc, argv);

  const auto request = parse (*QCoreApplication::instance ());

  EXPECT_EQ (QCoreApplication::applicationName (), u"Zrythm"_s);
  EXPECT_EQ (
    QCoreApplication::applicationVersion (),
    QString::fromUtf8 (PACKAGE_VERSION));
  EXPECT_EQ (QCoreApplication::organizationName (), u"Zrythm.org"_s);
  EXPECT_EQ (QCoreApplication::organizationDomain (), u"zrythm.org"_s);
  ASSERT_TRUE (request.project_to_open.has_value ());
  EXPECT_EQ (*request.project_to_open, in_working_directory (u"songs"_s));
}

// Without --verify-installation, run_installation_check() runs no
// check
TEST (CommandLineTest, InstallationCheckRunsNothingWithoutTheOption)
{
  int    argc = 1;
  char   arg0[] = "zrythm";
  char * argv[] = { arg0, nullptr };

  EXPECT_EQ (run_installation_check (argc, argv), std::nullopt);
}

// With --verify-installation, run_installation_check() passes in a
// complete build tree
TEST (CommandLineTest, InstallationCheckPassesInACompleteBuildTree)
{
  int    argc = 2;
  char   arg0[] = "zrythm";
  char   arg1[] = "--verify-installation";
  char * argv[] = { arg0, arg1, nullptr };

  EXPECT_EQ (run_installation_check (argc, argv), EXIT_SUCCESS);
}

} // namespace zrythm::bootstrap::command_line
