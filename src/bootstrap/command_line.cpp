// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "bootstrap/command_line.h"
#include "utils/utf8_string.h"

#include <QDir>
#include <QFileInfo>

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

/**
 * Returns the directory of the project that @p path names: @p path
 * itself when it is a directory, otherwise the directory of the project
 * file.
 */
std::filesystem::path
project_directory (const QString &path)
{
  const QFileInfo file_info (path);
  const auto      directory =
    file_info.isDir ()
      ? file_info.absoluteFilePath ()
      : file_info.absoluteDir ().absolutePath ();
  return utils::Utf8String::from_qstring (directory).to_path ();
}

/** Returns whether @p parser names a project to open or to create. */
bool
project_requested (const QCommandLineParser &parser)
{
  return parser.isSet (u"new-project"_s) || parser.isSet (u"project"_s)
         || !parser.positionalArguments ().isEmpty ();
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
      { u"project"_s, QObject::tr ("Open project"), u"project"_s, u"project"_s },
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

std::expected<void, QString>
validate (const QCommandLineParser &parser)
{
  const auto error = [] (const QString &message) {
    return std::unexpected (message);
  };

  const auto scripts = parser.values (u"script"_s);
  if (scripts.size () > 1)
    {
      return error (QObject::tr ("Give --script only once."));
    }
  if (!scripts.isEmpty () && scripts.front ().trimmed ().isEmpty ())
    {
      return error (QObject::tr ("Option --script needs a file."));
    }
  if (!scripts.isEmpty () && !project_requested (parser))
    {
      return error (
        QObject::tr (
          "Option --script needs --new-project, --project or a project."));
    }

  const auto projects = parser.values (u"project"_s);
  if (!projects.isEmpty () && projects.front ().trimmed ().isEmpty ())
    {
      return error (QObject::tr ("Option --project needs a project."));
    }
  const auto project_arguments = parser.positionalArguments ();
  if (
    !project_arguments.isEmpty ()
    && project_arguments.front ().trimmed ().isEmpty ())
    {
      return error (QObject::tr ("A project argument cannot be empty."));
    }

  const auto new_project_dirs = parser.values (u"new-project"_s);
  if (new_project_dirs.size () > 1)
    {
      return error (QObject::tr ("Give --new-project only once."));
    }
  const auto template_dirs = parser.values (u"new-project-with-template"_s);
  if (template_dirs.size () > 1)
    {
      return error (QObject::tr ("Give --new-project-with-template only once."));
    }
  if (new_project_dirs.isEmpty ())
    {
      if (!template_dirs.isEmpty ())
        {
          return error (
            QObject::tr (
              "Option --new-project-with-template needs --new-project."));
        }
      return {};
    }
  if (new_project_dirs.front ().trimmed ().isEmpty ())
    {
      return error (QObject::tr ("Option --new-project needs a directory."));
    }
  if (parser.isSet (u"project"_s))
    {
      return error (
        QObject::tr (
          "Options --project and --new-project cannot be used together."));
    }
  if (!parser.positionalArguments ().isEmpty ())
    {
      return error (
        QObject::tr (
          "A project argument cannot be used together with --new-project."));
    }
  if (!template_dirs.isEmpty () && template_dirs.front ().trimmed ().isEmpty ())
    {
      return error (
        QObject::tr ("Option --new-project-with-template needs a directory."));
    }

  return {};
}

Request
read (const QCommandLineParser &parser)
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
      request.project_to_open =
        project_directory (trimmed_value (parser, u"project"_s));
    }
  else if (!parser.positionalArguments ().isEmpty ())
    {
      request.project_to_open =
        project_directory (parser.positionalArguments ().front ());
    }

  if (parser.isSet (u"script"_s))
    {
      request.script_file = absolute_path (trimmed_value (parser, u"script"_s));
    }
  if (parser.isSet (u"user-data-dir"_s))
    {
      request.user_data_dir =
        utils::Utf8String::from_qstring (
          trimmed_value (parser, u"user-data-dir"_s))
          .to_path ();
    }

  request.dummy_engine = parser.isSet (u"dummy"_s);
  request.quit_after_startup = parser.isSet (u"quit-after-startup"_s);
  return request;
}

} // namespace zrythm::bootstrap::command_line
