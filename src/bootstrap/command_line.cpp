// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "zrythm-config.h"

#include <cstdlib>
#include <iostream>
#include <ranges>

#include "bootstrap/command_line.h"
#include "bootstrap/verify_installation.h"
#include "structure/project/project_directory.h"
#include "utils/utf8_string.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QObject>
#include <QStringList>

using namespace Qt::StringLiterals;

namespace zrythm::bootstrap::command_line
{

namespace
{

/** Returns the value of @p option without surrounding whitespace. */
QString
trimmed_value (const QCommandLineParser &parser, const QString &option)
{
  return parser.value (option).trimmed ();
}

/**
 * Returns @p path as an absolute path. A relative path is taken from
 * the working directory.
 */
std::filesystem::path
absolute_path (const QString &path)
{
  return utils::Utf8String::from_qstring (QFileInfo (path).absoluteFilePath ())
    .to_path ();
}

/** Returns @p string as a path. */
std::filesystem::path
path_of (const QString &string)
{
  return utils::Utf8String::from_qstring (string).to_path ();
}

/** Returns whether @p parser names a project to open or to create. */
bool
project_requested (const QCommandLineParser &parser)
{
  return parser.isSet (u"new-project"_s) || parser.isSet (u"project"_s)
         || !parser.positionalArguments ().isEmpty ();
}

/** Returns whether any value of @p values is empty or blank. */
bool
has_blank_value (const QStringList &values)
{
  return std::ranges::any_of (values, [] (const QString &value) {
    return value.trimmed ().isEmpty ();
  });
}

/** Returns the message of the first rule @p parser breaks, or none. */
std::optional<QString>
validate (const QCommandLineParser &parser)
{
  const auto scripts = parser.values (u"script"_s);
  if (scripts.size () > 1)
    {
      return QObject::tr ("Give --script only once.");
    }
  if (has_blank_value (scripts))
    {
      return QObject::tr ("Option --script needs a file.");
    }
  if (!scripts.isEmpty () && !project_requested (parser))
    {
      return QObject::tr (
        "Option --script needs --new-project, --project or a project.");
    }

  const auto projects = parser.values (u"project"_s);
  const auto project_arguments = parser.positionalArguments ();
  if (projects.size () > 1)
    {
      return QObject::tr ("Give --project only once.");
    }
  if (has_blank_value (projects))
    {
      return QObject::tr ("Option --project needs a project.");
    }
  if (has_blank_value (project_arguments))
    {
      return QObject::tr ("A project argument cannot be empty.");
    }
  if (!projects.isEmpty () && !project_arguments.isEmpty ())
    {
      return QObject::tr (
        "A project argument cannot be used together with --project.");
    }

  const auto new_project_dirs = parser.values (u"new-project"_s);
  const auto template_dirs = parser.values (u"new-project-with-template"_s);
  if (new_project_dirs.size () > 1)
    {
      return QObject::tr ("Give --new-project only once.");
    }
  if (template_dirs.size () > 1)
    {
      return QObject::tr ("Give --new-project-with-template only once.");
    }
  if (!new_project_dirs.isEmpty ())
    {
      if (has_blank_value (new_project_dirs))
        {
          return QObject::tr ("Option --new-project needs a directory.");
        }
      if (parser.isSet (u"project"_s))
        {
          return QObject::tr (
            "Options --project and --new-project cannot be used together.");
        }
      if (!project_arguments.isEmpty ())
        {
          return QObject::tr (
            "A project argument cannot be used together with --new-project.");
        }
    }
  if (!template_dirs.isEmpty ())
    {
      if (new_project_dirs.isEmpty ())
        {
          return QObject::tr (
            "Option --new-project-with-template needs --new-project.");
        }
      if (has_blank_value (template_dirs))
        {
          return QObject::tr (
            "Option --new-project-with-template needs a directory.");
        }
    }

  const auto user_data_dirs = parser.values (u"user-data-dir"_s);
  if (user_data_dirs.size () > 1)
    {
      return QObject::tr ("Give --user-data-dir only once.");
    }
  if (has_blank_value (user_data_dirs))
    {
      return QObject::tr ("Option --user-data-dir needs a directory.");
    }

  return std::nullopt;
}

/** Returns what @p parser asks for. Call it on a parser that validate ()
 * accepted. */
Request
read_request (const QCommandLineParser &parser)
{
  Request request;

  // validate () admits at most one project request
  if (parser.isSet (u"new-project"_s))
    {
      request.new_project_parent_dir =
        absolute_path (trimmed_value (parser, u"new-project"_s));
      if (parser.isSet (u"new-project-with-template"_s))
        {
          request.new_project_template_dir = absolute_path (
            trimmed_value (parser, u"new-project-with-template"_s));
        }
    }
  else if (parser.isSet (u"project"_s))
    {
      request.project_to_open = structure::project::resolve_project_directory (
        path_of (trimmed_value (parser, u"project"_s)));
    }
  else if (!parser.positionalArguments ().isEmpty ())
    {
      request.project_to_open = structure::project::resolve_project_directory (
        path_of (parser.positionalArguments ().front ()));
    }

  if (parser.isSet (u"script"_s))
    {
      request.script_file = absolute_path (trimmed_value (parser, u"script"_s));
    }
  if (parser.isSet (u"user-data-dir"_s))
    {
      request.user_data_dir =
        absolute_path (trimmed_value (parser, u"user-data-dir"_s));
    }

  request.dummy_engine = parser.isSet (u"dummy"_s);
  request.quit_after_startup = parser.isSet (u"quit-after-startup"_s);
  return request;
}

} // namespace

bool
requests_project (const Request &request)
{
  return request.project_to_open.has_value ()
         || request.new_project_parent_dir.has_value ();
}

void
add_options (QCommandLineParser &parser)
{
  parser.setApplicationDescription (u"Zrythm Digital Audio Workstation"_s);
  parser.addHelpOption ();
  parser.addVersionOption ();

  parser.addOptions (
    {
      { u"project"_s, QObject::tr ("Open project"), u"project"_s },
      {
       u"new-project"_s, QObject::tr ("Create a new project in the given directory, then open it"),
       u"directory"_s, },
      { u"new-project-with-template"_s,
       QObject::tr (
          "Create the new project from the project in the given directory, "
          "together with --new-project"),
       u"directory"_s },
      { u"script"_s,
       QObject::tr (
          "Run the JavaScript file against the project once the project is "
          "loaded, together with --new-project, --project or a project "
          "argument. With --quit-after-startup, the application exits with "
          "status 1 when the script fails, is stopped or cannot be read"),
       u"file"_s },
      { u"user-data-dir"_s,
       QObject::tr (
          "Keep settings, data and caches in the given directory instead "
          "of the system locations"),
       u"directory"_s },
      {
       u"dummy"_s, QObject::tr ("Use dummy audio/midi engine"),
       },
      {
       u"quit-after-startup"_s, QObject::tr (
          "Exit %1 seconds after startup. Exit with status 1 when the "
          "project could not be loaded or created, when startup is not "
          "finished after %2 seconds, or when the script given with "
          "--script did not run to its end")
          .arg (static_cast<int> (kQuitAfterStartupDelay.count ()))
          .arg (static_cast<int> (kStartupTimeLimit.count ())),
       },
  });

  parser.addPositionalArgument (
    u"project"_s,
    QObject::tr ("Project file (.zpj) or project directory to open"),
    u"[project]"_s);
}

std::expected<Request, QString>
read (const QCommandLineParser &parser)
{
  if (const auto refusal = validate (parser))
    {
      return std::unexpected (*refusal);
    }
  return read_request (parser);
}

Request
parse (QCoreApplication &app)
{
  app.setApplicationName (u"Zrythm"_s);
  app.setApplicationVersion (QString::fromUtf8 (PACKAGE_VERSION));
  app.setOrganizationName (u"Zrythm.org"_s);
  app.setOrganizationDomain (u"zrythm.org"_s);

  QCommandLineParser parser;
  add_options (parser);
  parser.process (app);
  auto request = read (parser);
  if (!request)
    {
      QCommandLineParser::showMessageAndExit (
        QCommandLineParser::MessageType::Error,
        app.applicationName () + ": " + request.error () + '\n', EXIT_FAILURE);
    }
  return std::move (*request);
}

std::optional<int>
run_installation_check (int argc, char ** argv)
{
  QCommandLineParser verify_parser;
  verify_parser.addOption (
    { QStringLiteral ("verify-installation"),
      QObject::tr ("Verify that the installation is complete, then exit") });
  QStringList args;
  for (const auto i : std::views::iota (0, argc))
    {
      args << QString::fromUtf8 (argv[i]);
    }
  verify_parser.parse (args);
  if (!verify_parser.isSet (u"verify-installation"_s))
    {
      return std::nullopt;
    }

  const auto result = verify_installation ();
  if (!result)
    {
      std::cerr
        << "installation check failed: " << result.error ().view () << std::endl;
      return EXIT_FAILURE;
    }
  std::cout << "installation OK" << std::endl;
  return EXIT_SUCCESS;
}

} // namespace zrythm::bootstrap::command_line
