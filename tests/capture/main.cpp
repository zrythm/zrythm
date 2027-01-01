// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

/**
 * @file
 * The capture tool.
 *
 * Without --capture-one, the tool runs every figure in a child process of
 * its own, compares a reduced copy of each image with its golden image,
 * and writes the images of the manual at full size with --update-manual.
 * With --capture-one, the tool is that child: it runs the real
 * application for one figure and writes the image of the figure.
 */

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <expected>
#include <filesystem>
#include <optional>
#include <ranges>
#include <system_error>
#include <utility>
#include <vector>

#include "utils/io_utils.h"
#include "utils/utf8_string.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFile>
#include <QIODevice>
#include <QImage>
#include <QProcess>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>
#include <QtCore/Qt>
#include <QtTypes>

#include "capture/app_capture.h"
#include "capture/figure_check.h"
#include "capture/figure_definition.h"

namespace
{

using namespace zrythm::capture;
using namespace Qt::StringLiterals;

/** @brief Time a child process gets to capture one figure. */
constexpr std::chrono::milliseconds kChildTimeout{ 120'000 };
/** @brief Time a child process gets to start. */
constexpr std::chrono::milliseconds kStartWait{ 30'000 };
/** @brief Time a child process gets to end after it was killed. */
constexpr std::chrono::milliseconds kKillWait{ 5'000 };
/** @brief Number of lines of the log of a child process that a failure
 * prints. */
constexpr qsizetype kLogTailLines = 40;

/** @brief The directories the tool reads and writes. */
struct Directories
{
  std::filesystem::path figures;
  std::filesystem::path goldens;
  std::filesystem::path manual;
};

/** @brief The options of the parent role. */
struct Options
{
  Directories directories;
  /** @brief Directory that keeps the captures, or none. */
  std::optional<std::filesystem::path> captures_dir;
  /** @brief Names of the figures to run, or all when empty. */
  QStringList        only;
  bool               list{};
  FigureCheckOptions check_options;
};

/** @brief A figure definition with its file. */
struct Figure
{
  std::filesystem::path file;
  FigureDefinition      definition;
};

/** @brief Prints @p message on the standard error. */
void
print_error (const QString &message)
{
  QTextStream (stderr) << message << '\n';
}

/** @brief Returns @p path as text, for the arguments of a process. */
QString
to_text (const std::filesystem::path &path)
{
  return zrythm::utils::Utf8String::from_path (path).to_qstring ();
}

/** @brief Returns @p text as a path. */
std::filesystem::path
to_path (const QString &text)
{
  return zrythm::utils::Utf8String::from_qstring (text).to_path ();
}

/** @brief Returns the text of an error of the file system. */
QString
describe_error (const std::error_code &error)
{
  return zrythm::utils::Utf8String::from_utf8_encoded_string (error.message ())
    .to_qstring ();
}

/** @brief Returns the text of a message of the C++ runtime. */
QString
describe_runtime_error (const char * message)
{
  return zrythm::utils::Utf8String::from_utf8_encoded_string (message)
    .to_qstring ();
}

/** @brief Returns @p path as an absolute, normalized path. */
std::filesystem::path
absolute_path (const QString &path)
{
  std::error_code error;
  auto            resolved = std::filesystem::absolute (to_path (path), error);
  if (error)
    resolved = to_path (path);
  return resolved.lexically_normal ();
}

/** @brief Returns the directories given to @p parser, with their
 * defaults. */
Directories
read_directories (const QCommandLineParser &parser)
{
  const auto directory =
    [&parser] (const QString &name, const char * default_path) {
      const auto value = parser.value (name);
      return absolute_path (
        value.isEmpty () ? QString::fromUtf8 (default_path) : value);
    };
  return Directories{
    .figures = directory (u"figures-dir"_s, ZRYTHM_CAPTURE_SOURCE_DIR "/figures"),
    .goldens = directory (u"goldens-dir"_s, ZRYTHM_CAPTURE_SOURCE_DIR "/goldens"),
    .manual = directory (u"manual-dir"_s, ZRYTHM_CAPTURE_MANUAL_DIR),
  };
}

void
add_options (QCommandLineParser &parser)
{
  parser.setApplicationDescription (
    u"Captures the figures of the manual from the real application and "
    "compares them with their golden images."_s);
  parser.addHelpOption ();
  parser.addOption (
    { u"capture-one"_s,
      u"Runs the application for this figure definition file, as the child "
      u"process of the tool."_s,
      u"file"_s });
  parser.addOption (
    { u"state-dir"_s, u"Directory of the run of --capture-one."_s,
      u"directory"_s });
  parser.addOption (
    { u"output"_s, u"File the run of --capture-one writes the image to."_s,
      u"file"_s });
  parser.addOption (
    { u"figures-dir"_s,
      u"Directory of the figure definitions. Default: the figures directory "
      u"of the source tree."_s,
      u"directory"_s });
  parser.addOption (
    { u"goldens-dir"_s,
      u"Directory of the golden images. Default: the goldens directory of "
      u"the source tree."_s,
      u"directory"_s });
  parser.addOption (
    { u"manual-dir"_s,
      u"Directory of the images of the manual. Default: the image directory "
      u"of the manual in the build tree."_s,
      u"directory"_s });
  parser.addOption (
    { u"captures-dir"_s,
      u"Directory that keeps the captured images and the logs of the runs. "
      u"The tool removes them when this option is absent."_s,
      u"directory"_s });
  parser.addOption (
    { u"only"_s,
      u"Runs only the figures with these names, separated by commas."_s,
      u"names"_s });
  parser.addOption ({ u"list"_s, u"Lists the figures and exits."_s });
  parser.addOption (
    { u"update-goldens"_s,
      u"Writes the golden images that are missing or different."_s });
  parser.addOption (
    { u"update-manual"_s,
      u"Writes the images of the manual at full size, the ones that are "
      u"missing or different."_s });
}

/** @brief Reads the options of the parent role from @p parser, after a
 * successful parse(). */
Options
read_options (const QCommandLineParser &parser)
{
  Options options{
    .directories = read_directories (parser),
    .captures_dir = std::nullopt,
    .only = {},
    .list = false,
    .check_options = {},
  };
  if (parser.isSet (u"captures-dir"_s))
    {
      options.captures_dir = absolute_path (parser.value (u"captures-dir"_s));
    }
  if (parser.isSet (u"only"_s))
    {
      options.only = parser.value (u"only"_s).split (u',', Qt::SkipEmptyParts);
    }
  options.list = parser.isSet (u"list"_s);
  options.check_options = FigureCheckOptions{
    .update_goldens = parser.isSet (u"update-goldens"_s),
    .update_manual = parser.isSet (u"update-manual"_s),
  };
  return options;
}

/** @brief The options of the child role. */
struct ChildOptions
{
  std::filesystem::path definition_file;
  std::filesystem::path state_dir;
  std::filesystem::path output;
  Directories           directories;
};

/**
 * @brief Reads the options of the child role.
 *
 * @param parser The parser, after a successful parse().
 * @return The options, or the reason when a required option is missing.
 */
std::expected<ChildOptions, QString>
read_child_options (const QCommandLineParser &parser)
{
  const auto required = [&parser] (const QString &name)
    -> std::expected<std::filesystem::path, QString> {
    if (!parser.isSet (name))
      {
        return std::unexpected (
          u"The option --%1 is required with --capture-one."_s.arg (name));
      }
    return absolute_path (parser.value (name));
  };
  const auto definition = required (u"capture-one"_s);
  if (!definition)
    return std::unexpected (definition.error ());
  const auto state = required (u"state-dir"_s);
  if (!state)
    return std::unexpected (state.error ());
  const auto output = required (u"output"_s);
  if (!output)
    return std::unexpected (output.error ());
  return ChildOptions{
    .definition_file = *definition,
    .state_dir = *state,
    .output = *output,
    .directories = read_directories (parser),
  };
}

/**
 * @brief The child role: runs the application for one figure.
 *
 * @param parser The parser, after a successful parse().
 * @return The exit status.
 */
int
run_child (const QCommandLineParser &parser)
{
  const auto options = read_child_options (parser);
  if (!options)
    {
      print_error (options.error ());
      return EXIT_FAILURE;
    }
  return run_figure_capture (
    FigureCaptureRequest{
      .definition_file = options->definition_file,
      .definitions_root = options->directories.figures,
      .state_dir = options->state_dir,
      .output = options->output,
      .fontconfig_file =
        std::filesystem::path{ ZRYTHM_CAPTURE_SOURCE_DIR } / "fonts.conf",
    });
}

/**
 * @brief Reads every figure definition below @p root.
 *
 * @param root The directory of the figures.
 * @return The figures in path order, and the reason of every file that
 * holds no valid definition.
 */
std::pair<std::vector<Figure>, QStringList>
load_figures (const std::filesystem::path &root)
{
  std::vector<Figure> figures;
  QStringList         problems;
  const auto          files = find_figure_definitions (root);
  if (!files)
    {
      problems.append (files.error ());
      return { std::move (figures), std::move (problems) };
    }
  for (const auto &file : *files)
    {
      auto definition = load_figure_definition (file, root);
      if (!definition)
        {
          problems.append (definition.error ());
          continue;
        }
      figures.push_back (
        Figure{ .file = file, .definition = std::move (*definition) });
    }
  return { std::move (figures), std::move (problems) };
}

/** @brief The outcome of a child process, with the files it wrote. */
struct CaptureRun
{
  /** @brief How the process ended. */
  enum class State
  {
    /** @brief The process ended by itself. */
    Finished,
    /** @brief The process crashed. */
    Crashed,
    /** @brief The process did not start. */
    NotStarted,
    /** @brief The process did not end in time and was killed. */
    TimedOut,
  };

  /** @brief How the process ended. */
  State state{ State::TimedOut };
  /** @brief The exit code of a process that ended by itself. */
  int exit_code{};
  /** @brief The reason a process did not start. */
  QString start_error;
  /** @brief The file of the captured image. */
  std::filesystem::path image_file;
  /** @brief The file with the output of the process. */
  std::filesystem::path log_file;
};

/**
 * @brief Starts a child process for @p definition_file and waits for its
 * end.
 *
 * @param definition_file The definition file of the figure.
 * @param directories The directories the child reads.
 * @param state_dir The directory of the run of the child.
 * @return The run.
 */
CaptureRun
run_capture_process (
  const std::filesystem::path &definition_file,
  const Directories           &directories,
  const std::filesystem::path &state_dir)
{
  CaptureRun run{
    .state = CaptureRun::State::TimedOut,
    .exit_code = {},
    .start_error = {},
    .image_file = state_dir / "capture.png",
    .log_file = state_dir / "capture.log",
  };
  QProcess process;
  process.setProcessChannelMode (QProcess::MergedChannels);
  process.setStandardOutputFile (to_text (run.log_file));
  process.setProcessEnvironment (QProcessEnvironment::systemEnvironment ());
  process.setProgram (QCoreApplication::applicationFilePath ());
  process.setArguments (
    { u"--capture-one"_s, to_text (definition_file), u"--figures-dir"_s,
      to_text (directories.figures), u"--state-dir"_s, to_text (state_dir),
      u"--output"_s, to_text (run.image_file) });
  process.start ();
  // QProcess takes its timeouts as a number of milliseconds
  if (!process.waitForStarted (static_cast<int> (kStartWait.count ())))
    {
      run.state = CaptureRun::State::NotStarted;
      run.start_error = process.errorString ();
      return run;
    }
  if (process.waitForFinished (static_cast<int> (kChildTimeout.count ())))
    {
      if (process.exitStatus () == QProcess::CrashExit)
        {
          run.state = CaptureRun::State::Crashed;
        }
      else
        {
          run.state = CaptureRun::State::Finished;
          run.exit_code = process.exitCode ();
        }
      return run;
    }
  process.kill ();
  process.waitForFinished (static_cast<int> (kKillWait.count ()));
  return run;
}

/** @brief Returns the last lines of the file at @p path. */
QStringList
read_log_tail (const std::filesystem::path &path)
{
  QFile file (to_text (path));
  if (!file.open (QIODevice::ReadOnly))
    return {};
  const auto lines =
    QString::fromUtf8 (file.readAll ()).split (QChar (u'\n'), Qt::SkipEmptyParts);
  return lines.last (std::min (kLogTailLines, lines.size ()));
}

/** @brief Copies @p source to @p directory below @p name when @p
 * directory is set. */
void
keep_file (
  const std::optional<std::filesystem::path> &directory,
  const std::filesystem::path                &name,
  const std::filesystem::path                &source)
{
  std::error_code error;
  if (!directory || !std::filesystem::exists (source, error))
    return;
  const auto target = *directory / name;
  std::filesystem::create_directories (target.parent_path (), error);
  if (error)
    {
      print_error (u"Cannot create %1: %2"_s.arg (
        to_text (target.parent_path ()), describe_error (error)));
      return;
    }
  std::filesystem::copy_file (
    source, target, std::filesystem::copy_options::overwrite_existing, error);
  if (error)
    {
      print_error (u"Cannot keep %1 as %2: %3"_s.arg (
        to_text (source), to_text (target), describe_error (error)));
    }
}

/** @brief Prints the end of the log of a failed capture. */
void
print_log_tail (QTextStream &out, const std::filesystem::path &log_file)
{
  for (const auto &line : read_log_tail (log_file))
    {
      out << u"\n  "_s << line;
    }
  out << '\n';
}

/**
 * @brief Captures @p figure in a child process and checks its image.
 *
 * @param figure The figure.
 * @param options The options of the tool.
 * @return True when the figure failed.
 */
bool
run_figure (const Figure &figure, const Options &options)
{
  const auto &definition = figure.definition;
  const auto &name = definition.name;
  QTextStream out (stdout);
  const auto  paths = make_figure_paths (
    definition, options.directories.goldens, options.directories.manual);
  if (!paths)
    {
      out << u"FAIL "_s << name << u": "_s << paths.error () << '\n';
      return true;
    }
  const auto state_dir =
    zrythm::utils::io::make_tmp_dir (u"zrythm-capture-XXXXXX"_s);
  const auto state_path = to_path (state_dir->path ());
  const auto run =
    run_capture_process (figure.file, options.directories, state_path);
  auto capture_name = to_path (name);
  keep_file (
    options.captures_dir, capture_name.replace_extension ("png"),
    run.image_file);
  keep_file (options.captures_dir, to_path (name).concat (".log"), run.log_file);
  switch (run.state)
    {
    case CaptureRun::State::NotStarted:
      out << u"FAIL "_s << name << u": the capture did not start: "_s
          << run.start_error << '\n';
      return true;
    case CaptureRun::State::TimedOut:
      out
        << u"FAIL "_s << name << u": the capture did not end within "_s
        << QString::number (kChildTimeout.count ()) << u" ms after its start."_s;
      print_log_tail (out, run.log_file);
      return true;
    case CaptureRun::State::Crashed:
      out << u"FAIL "_s << name << u": the capture crashed."_s;
      print_log_tail (out, run.log_file);
      return true;
    case CaptureRun::State::Finished:
      break;
    }
  if (run.exit_code != EXIT_SUCCESS)
    {
      out << u"FAIL "_s << name << u": the capture ended with the exit code "
          << run.exit_code << u'.';
      print_log_tail (out, run.log_file);
      return true;
    }
  const QImage image (to_text (run.image_file));
  if (image.isNull ())
    {
      out << u"FAIL "_s << name << u": the capture wrote no image to "_s
          << to_text (run.image_file) << '\n';
      return true;
    }
  const auto check =
    check_figure (image, definition, *paths, options.check_options);
  const auto label =
    check.outcome == FigureOutcome::Passed ? u"PASS"_s
    : check.outcome == FigureOutcome::Updated
      ? u"UPDATED"_s
      : u"FAIL"_s;
  out << label << u' ' << name;
  if (!check.message.isEmpty ())
    out << u": "_s << check.message;
  out << '\n';
  return check.outcome == FigureOutcome::Failed;
}

/**
 * @brief The parent role: captures every requested figure and checks the
 * images.
 *
 * @param parser The parser, after a successful parse().
 * @return The exit status.
 */
int
run_parent (const QCommandLineParser &parser)
{
  const auto options = read_options (parser);
  auto [figures, problems] = load_figures (options.directories.figures);
  QTextStream out (stdout);
  bool        failed = false;
  for (const auto &problem : problems)
    {
      out << u"FAIL "_s << problem << '\n';
      failed = true;
    }
  if (options.list)
    {
      for (const auto &figure : figures)
        {
          const auto &definition = figure.definition;
          out << definition.name << u": "_s << definition.title;
          if (definition.manual_file_name)
            {
              out << u" (manual: "_s << *definition.manual_file_name << u')';
            }
          out << '\n';
        }
      return failed ? EXIT_FAILURE : EXIT_SUCCESS;
    }
  for (const auto &wanted : options.only)
    {
      const auto known = std::ranges::any_of (figures, [&] (const Figure &f) {
        return f.definition.name == wanted;
      });
      if (!known)
        {
          out << u"FAIL There is no figure named \""_s << wanted << u"\"."_s
              << '\n';
          failed = true;
        }
    }
  for (const auto &figure : figures)
    {
      if (
        !options.only.isEmpty ()
        && !options.only.contains (figure.definition.name))
        continue;
      // Report a figure that throws and continue with the next one
      try
        {
          failed = run_figure (figure, options) || failed;
        }
      catch (const std::exception &error)
        {
          out << u"FAIL "_s << figure.definition.name << u": "_s
              << describe_runtime_error (error.what ()) << '\n';
          failed = true;
        }
    }
  out.flush ();
  return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}

} // namespace

int
main (int argc, char ** argv)
{
  QCoreApplication::setApplicationName (u"zrythm-capture"_s);
  QCommandLineParser parser;
  add_options (parser);
  // parse() takes the program name at index 0, as QCoreApplication::arguments()
  QStringList arguments;
  arguments.append (
    argc > 0 ? QString::fromLocal8Bit (argv[0]) : u"zrythm-capture"_s);
  for (const auto index : std::views::iota (1, argc))
    {
      arguments.append (QString::fromLocal8Bit (argv[index]));
    }
  if (!parser.parse (arguments))
    {
      print_error (parser.errorText ());
      return EXIT_FAILURE;
    }
  if (parser.isSet (u"help"_s))
    parser.showHelp (EXIT_SUCCESS);

  // The child constructs the application of Zrythm, so it has no
  // application object of its own
  if (parser.isSet (u"capture-one"_s))
    return run_child (parser);

  QCoreApplication app (argc, argv);
  return run_parent (parser);
}
