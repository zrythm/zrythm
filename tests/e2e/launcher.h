// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#ifndef ZRYTHM_TESTS_E2E_LAUNCHER_H
#define ZRYTHM_TESTS_E2E_LAUNCHER_H

/**
 * @file
 * Starts an application, with or without a display, as a subprocess and
 * reports how the run ended.
 *
 * Every run gets a private user data directory, a private home directory
 * and a private working directory below one temporary tree, so a run does
 * not read or write the files of the user who runs the tests. The
 * output of a run goes to files in the same tree.
 */

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <ranges>
#include <stdexcept>
#include <string>

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <gtest/gtest.h>

namespace zrythm::e2e
{

/** Time for a run that ends before the event loop starts. */
inline constexpr auto kExitsWithoutEventLoop = std::chrono::seconds{ 30 };

/**
 * Time for a run with --quit-after-startup. The application quits by
 * itself within its startup limit (60 s) and its quit delay (5 s).
 */
inline constexpr auto kQuitAfterStartup = std::chrono::seconds{ 100 };

/** Time the launcher waits after terminate() and after kill(). */
inline constexpr auto kEndWait = std::chrono::seconds{ 5 };

/** Returns @p duration in milliseconds, the unit of the waits of QProcess. */
[[nodiscard]] inline int
to_msecs (std::chrono::milliseconds duration)
{
  return static_cast<int> (duration.count ());
}

/** Removes the color codes of the log from @p text. */
[[nodiscard]] inline QString
without_color_codes (QString text)
{
  static const QRegularExpression color_codes{
    QStringLiteral ("\x1b\\[[0-9;]*m")
  };
  return text.remove (color_codes);
}

/** Counts the lines of @p output that hold @p text. */
[[nodiscard]] inline int
count_lines_holding (const QString &output, const QString &text)
{
  return static_cast<int> (
    std::ranges::count_if (output.split (u'\n'), [&text] (const QString &line) {
      return line.contains (text);
    }));
}

/** True when @p output holds a log line of error or critical level. */
[[nodiscard]] inline bool
has_error_lines (const QString &output)
{
  const auto plain_output = without_color_codes (output);
  return count_lines_holding (plain_output, QStringLiteral ("[error]")) > 0
         || count_lines_holding (plain_output, QStringLiteral ("[critical]")) > 0;
}

/** True when @p output holds a QML error: a line that reports a
 * TypeError or a ReferenceError. */
[[nodiscard]] inline bool
has_qml_error_lines (const QString &output)
{
  const auto plain_output = without_color_codes (output);
  return count_lines_holding (plain_output, QStringLiteral ("TypeError")) > 0
         || count_lines_holding (plain_output, QStringLiteral ("ReferenceError"))
              > 0;
}

/** Returns @p text in UTF-8, for the messages of GoogleTest. */
[[nodiscard]] inline std::string
to_utf8 (const QString &text)
{
  return text.toUtf8 ().toStdString ();
}

/** Output and end state of one run of the application. */
struct RunResult
{
  /** True when the operating system started the application. */
  bool                 started{};
  QProcess::ExitStatus exit_status{};
  int                  exit_code{};
  /** True when the launcher ended the application at the deadline. */
  bool                      ended_by_launcher{};
  std::chrono::milliseconds deadline{};
  QString                   standard_output;
  QString                   standard_error;
  QStringList               arguments;

  /** Returns the arguments, how the run ended and both outputs. */
  [[nodiscard]] std::string describe () const;
};

/**
 * Checks that the application started and ended by itself with @p
 * expected. Prints the run when a check fails.
 */
inline void
expect_exit_code (const RunResult &result, int expected)
{
  EXPECT_TRUE (result.started) << result.describe ();
  EXPECT_FALSE (result.ended_by_launcher) << result.describe ();
  EXPECT_EQ (result.exit_status, QProcess::NormalExit) << result.describe ();
  EXPECT_EQ (result.exit_code, expected) << result.describe ();
}

inline std::string
RunResult::describe () const
{
  QString text = QStringLiteral ("Arguments:");
  for (const auto &argument : arguments)
    {
      text += QStringLiteral (" \"%1\"").arg (argument);
    }
  text += u'\n';
  if (!started)
    {
      text += QStringLiteral ("The application did not start.\n");
    }
  else if (ended_by_launcher)
    {
      text +=
        QStringLiteral (
          "The application did not exit within %1 ms; the launcher "
          "terminated it.\n")
          .arg (to_msecs (deadline));
    }
  else
    {
      text +=
        QStringLiteral ("Exit status: %1, exit code: %2\n")
          .arg (
            exit_status == QProcess::NormalExit
              ? QStringLiteral ("normal")
              : QStringLiteral ("crash"))
          .arg (exit_code);
    }
  text += QStringLiteral ("--- Standard output ---\n");
  text += without_color_codes (standard_output);
  text += QStringLiteral ("\n--- Standard error ---\n");
  text += without_color_codes (standard_error);
  return to_utf8 (text);
}

/** What a run gets besides its arguments. */
struct RunOptions
{
  /**
   * The value of @c --user-data-dir. Empty stands for the private
   * directory of the launcher.
   */
  QString user_data_dir;

  /** Variables of this run, on top of the environment of the
   * launcher. */
  QProcessEnvironment environment;
};

/**
 * @brief A run of the application in progress.
 *
 * The constructor starts the application. The destructor ends the
 * application when it still runs, so no run outlives its object.
 *
 * The application writes its output to files. A pipe would fill while
 * the test waits on something else, and the application would block on
 * its next line of output.
 */
class RunningApplication
{
public:
  /**
   * @brief Starts the application.
   *
   * @param program The executable of the application.
   * @param environment The environment of the run.
   * @param working_directory The directory the application starts in.
   * @param standard_output_file The file the standard output goes to.
   * @param standard_error_file The file the standard error goes to.
   * @param arguments The command line arguments, without the program
   * name.
   */
  RunningApplication (
    const QString             &program,
    const QProcessEnvironment &environment,
    const QString             &working_directory,
    const QString             &standard_output_file,
    const QString             &standard_error_file,
    QStringList                arguments);
  ~RunningApplication ();

  RunningApplication (const RunningApplication &) = delete;
  RunningApplication &operator= (const RunningApplication &) = delete;

  /** True while the application runs. */
  [[nodiscard]] bool is_running () const;

  /** The standard output the application wrote so far. */
  [[nodiscard]] QString standard_output () const;

  /** The standard error the application wrote so far. */
  [[nodiscard]] QString standard_error () const;

  /**
   * @brief Waits for the end of the application, at most @p bound,
   * then reads what the application wrote.
   *
   * @return True when the application wrote something new. False when
   * nothing new arrived or it ended. The output so far is readable
   * after the call either way.
   */
  bool wait_for_output (std::chrono::milliseconds bound);

  /**
   * @brief Waits for the end of the application until @p deadline,
   * counted from the start of the run.
   *
   * When the application still runs at @p deadline, the launcher ends
   * it and the result says so.
   */
  [[nodiscard]] RunResult wait_for_exit (std::chrono::milliseconds deadline);

private:
  /** Reads what the application wrote since the last call. */
  void collect_output ();

  /** Ends the application: terminate, then kill. */
  void end ();

  std::unique_ptr<QProcess>             process_;
  std::chrono::steady_clock::time_point start_time_;
  QFile                                 standard_output_file_;
  QFile                                 standard_error_file_;
  QByteArray                            standard_output_;
  QByteArray                            standard_error_;
  RunResult                             result_;
};

/**
 * @brief Starts the application with private directories.
 *
 * The directories live in one temporary tree that is removed when the
 * launcher is destroyed.
 */
class ZrythmLauncher
{
public:
  /** The executable a run starts. */
  enum class Host
  {
    /** The application with the user interface. */
    Gui,
    /** The host without a display. */
    Headless,
  };

  /**
   * @brief Starts the application of @p host.
   */
  explicit ZrythmLauncher (Host host = Host::Gui);
  ZrythmLauncher (const ZrythmLauncher &) = delete;
  ZrythmLauncher &operator= (const ZrythmLauncher &) = delete;

  /**
   * @brief Starts the application and returns the run in progress.
   *
   * @param arguments Command line arguments, without the program name.
   * @param options The user data directory and the environment of the
   * run.
   * @return The run in progress.
   *
   * The run gets @c --user-data-dir with its user data directory, and
   * the application starts in the private working directory of the
   * launcher.
   */
  [[nodiscard]] RunningApplication
  start (QStringList arguments, RunOptions options = {}) const;

  /**
   * @brief Runs the application and waits for its end.
   *
   * @param arguments Command line arguments, without the program name.
   * @param deadline Time from the start of the run the application
   * gets to exit.
   * @return The output and the end state of the run.
   *
   * The run gets the private user data directory of the launcher.
   */
  [[nodiscard]] RunResult
  run (QStringList arguments, std::chrono::milliseconds deadline) const;

  /** @brief Same, with @p user_data_dir as the value of @c --user-data-dir. */
  [[nodiscard]] RunResult run (
    QStringList               arguments,
    std::chrono::milliseconds deadline,
    const QString            &user_data_dir) const;

  /** Creates an empty directory below the temporary tree. */
  [[nodiscard]] QString make_directory (const QString &name) const;

  /** Creates an empty file below the temporary tree. */
  [[nodiscard]] QString make_file (const QString &name) const;

  /**
   * @brief Creates the file @p name below the temporary tree with
   * the UTF-8 encoding of @p contents.
   *
   * @return The absolute path of the file.
   */
  [[nodiscard]] QString
  write_file (const QString &name, const QString &contents) const;

  /** Returns the private directory of the settings, data and caches. */
  [[nodiscard]] QString user_data_dir () const;

  /** Returns the private home directory of the runs. */
  [[nodiscard]] QString home_dir () const;

  /** Returns the working directory of the runs. */
  [[nodiscard]] QString working_dir () const;

  /**
   * @brief Returns the environment of the runs.
   *
   * It is environment_from() applied to the environment of this
   * process. A subprocess that should see the directories of the runs
   * runs in it.
   */
  [[nodiscard]] QProcessEnvironment environment () const;

  /**
   * @brief Returns @p base as the environment of the runs.
   *
   * The result has no ZRYTHM_* variable of @p base: a run gets such a
   * variable from the launcher and from its RunOptions only. The
   * platform is offscreen, the plugin scan is off, and the home and
   * the XDG directories are the private directories of the runs.
   */
  [[nodiscard]] QProcessEnvironment
  environment_from (const QProcessEnvironment &base) const;

  /**
   * @brief Predicate for the entries tree_entries() leaves out.
   *
   * Returns true to leave the entry out. The argument is the path of
   * the entry relative to the listed directory.
   */
  using TreeEntryFilter = std::function<bool (const QString &relative_path)>;

  /**
   * @brief Returns one line per entry below @p directory.
   *
   * A line holds the relative path, the size and the modification time
   * in milliseconds of one entry. Hidden entries are included and the
   * lines are sorted.
   *
   * @param ignore Entries for which it returns true are left out.
   */
  [[nodiscard]] static QStringList
  tree_entries (const QString &directory, const TreeEntryFilter &ignore = {});

  Host          host_;
  QTemporaryDir temp_dir_;
  QString       user_data_dir_;
  QString       home_dir_;
  QString       working_dir_;
  /** Numbers the output files of the runs. */
  mutable std::atomic<int> run_count_{ 0 };
};

inline ZrythmLauncher::ZrythmLauncher (Host host)
    : host_ (host),
      temp_dir_ (QDir::tempPath () + QStringLiteral ("/zrythm-e2e-XXXXXX"))
{
  if (!temp_dir_.isValid ())
    {
      throw std::runtime_error (
        "Cannot create the temporary tree of the end-to-end tests");
    }
  const auto root = temp_dir_.path ();
  user_data_dir_ = root + QStringLiteral ("/user-data");
  home_dir_ = root + QStringLiteral ("/home");
  working_dir_ = root + QStringLiteral ("/working-dir");

  const QDir dir;
  for (const auto &path : { user_data_dir_, home_dir_, working_dir_ })
    {
      if (!dir.mkpath (path))
        {
          throw std::runtime_error (
            "Cannot create a directory in the temporary tree of the "
            "end-to-end tests");
        }
    }
#if defined(Q_OS_LINUX)
  // the directories of the XDG variables, see environment()
  for (const auto &relative_path : { "/.config", "/.local/share", "/.cache" })
    {
      if (!dir.mkpath (home_dir_ + relative_path))
        {
          throw std::runtime_error (
            "Cannot create a directory in the temporary tree of the "
            "end-to-end tests");
        }
    }
#endif
}

inline RunningApplication::RunningApplication (
  const QString             &program,
  const QProcessEnvironment &environment,
  const QString             &working_directory,
  const QString             &standard_output_file,
  const QString             &standard_error_file,
  QStringList                arguments)
    : process_ (std::make_unique<QProcess> ()),
      start_time_ (std::chrono::steady_clock::now ())
{
  result_.arguments = arguments;
  process_->setStandardOutputFile (standard_output_file);
  process_->setStandardErrorFile (standard_error_file);
  process_->setProcessEnvironment (environment);
  process_->setWorkingDirectory (working_directory);
  process_->start (program, arguments);
  result_.started = process_->waitForStarted ();
  standard_output_file_.setFileName (standard_output_file);
  standard_error_file_.setFileName (standard_error_file);
  if (
    !standard_output_file_.open (QIODevice::ReadOnly)
    || !standard_error_file_.open (QIODevice::ReadOnly))
    {
      // the destructor of a constructor that throws does not run
      end ();
      throw std::runtime_error (
        "Cannot open the output files of the end-to-end run");
    }
  if (!result_.started)
    {
      // the start may have timed out after the application was created
      end ();
    }
}

inline RunningApplication::~RunningApplication ()
{
  if (process_ != nullptr && is_running ())
    {
      end ();
    }
}

inline bool
RunningApplication::is_running () const
{
  // The state of the process changes only while a wait runs, so a wait
  // without a timeout refreshes it.
  return !process_->waitForFinished (0);
}

inline QString
RunningApplication::standard_output () const
{
  return QString::fromUtf8 (standard_output_);
}

inline QString
RunningApplication::standard_error () const
{
  return QString::fromUtf8 (standard_error_);
}

inline bool
RunningApplication::wait_for_output (std::chrono::milliseconds bound)
{
  const auto size_before = standard_output_.size () + standard_error_.size ();
  process_->waitForFinished (to_msecs (bound));
  collect_output ();
  return standard_output_.size () + standard_error_.size () != size_before;
}

inline RunResult
RunningApplication::wait_for_exit (std::chrono::milliseconds deadline)
{
  const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds> (
    deadline - (std::chrono::steady_clock::now () - start_time_));
  const std::chrono::milliseconds no_time{ 0 };
  if (!process_->waitForFinished (to_msecs (std::max (remaining, no_time))))
    {
      result_.ended_by_launcher = true;
      end ();
    }
  result_.deadline = deadline;
  collect_output ();
  result_.exit_status = process_->exitStatus ();
  result_.exit_code = process_->exitCode ();
  return result_;
}

inline void
RunningApplication::collect_output ()
{
  // Each file is read from where the last call ended.
  standard_output_ += standard_output_file_.readAll ();
  standard_error_ += standard_error_file_.readAll ();
  result_.standard_output = QString::fromUtf8 (standard_output_);
  result_.standard_error = QString::fromUtf8 (standard_error_);
}

inline void
RunningApplication::end ()
{
  process_->terminate ();
  process_->waitForFinished (to_msecs (kEndWait));
  process_->kill ();
  process_->waitForFinished (to_msecs (kEndWait));
}

inline RunningApplication
ZrythmLauncher::start (QStringList arguments, RunOptions options) const
{
  const auto user_data_dir =
    options.user_data_dir.isEmpty () ? user_data_dir_ : options.user_data_dir;
  arguments.prepend (user_data_dir);
  arguments.prepend (QStringLiteral ("--user-data-dir"));

  auto run_environment = environment ();
  run_environment.insert (options.environment);
  const auto program = QString::fromUtf8 (
    host_ == Host::Gui ? ZRYTHM_E2E_APP_PATH : ZRYTHM_E2E_HEADLESS_APP_PATH);
  const auto run_number = run_count_++;
  return RunningApplication (
    program, run_environment, working_dir_,
    temp_dir_.filePath (
      QStringLiteral ("run-%1-standard-output.log").arg (run_number)),
    temp_dir_.filePath (
      QStringLiteral ("run-%1-standard-error.log").arg (run_number)),
    std::move (arguments));
}

inline RunResult
ZrythmLauncher::run (QStringList arguments, std::chrono::milliseconds deadline)
  const
{
  return start (std::move (arguments)).wait_for_exit (deadline);
}

inline RunResult
ZrythmLauncher::run (
  QStringList               arguments,
  std::chrono::milliseconds deadline,
  const QString            &user_data_dir) const
{
  return start (std::move (arguments), RunOptions{ .user_data_dir = user_data_dir })
    .wait_for_exit (deadline);
}

inline QString
ZrythmLauncher::make_directory (const QString &name) const
{
  const QDir dir;
  const auto path = temp_dir_.filePath (name);
  if (!dir.mkpath (path))
    {
      throw std::runtime_error (
        "Cannot create a directory in the temporary tree of the "
        "end-to-end tests");
    }
  return path;
}

inline QString
ZrythmLauncher::make_file (const QString &name) const
{
  const QDir dir;
  const auto path = temp_dir_.filePath (name);
  dir.mkpath (QFileInfo (path).path ());
  QFile file (path);
  if (!file.open (QIODevice::WriteOnly))
    {
      throw std::runtime_error (
        "Cannot create a file in the temporary tree of the end-to-end tests");
    }
  return path;
}

inline QString
ZrythmLauncher::write_file (const QString &name, const QString &contents) const
{
  const auto path = make_file (name);
  QFile      file (path);
  if (
    !file.open (QIODevice::WriteOnly | QIODevice::Truncate)
    || file.write (contents.toUtf8 ()) < 0)
    {
      throw std::runtime_error (
        "Cannot write a file in the temporary tree of the end-to-end tests");
    }
  return path;
}

inline QString
ZrythmLauncher::user_data_dir () const
{
  return user_data_dir_;
}

inline QString
ZrythmLauncher::home_dir () const
{
  return home_dir_;
}

inline QString
ZrythmLauncher::working_dir () const
{
  return working_dir_;
}

inline QStringList
ZrythmLauncher::tree_entries (
  const QString         &directory,
  const TreeEntryFilter &ignore)
{
  QStringList  entries;
  QDirIterator it (
    directory, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot,
    QDirIterator::Subdirectories);
  const QDir base (directory);
  while (it.hasNext ())
    {
      it.next ();
      const auto path = it.filePath ();
      const auto relative_path = base.relativeFilePath (path);
      if (ignore && ignore (relative_path))
        continue;
      // An NTFS directory listing can hold an outdated size and
      // modification time of a recently changed entry, so both are
      // read from the entry itself
      const QFileInfo entry_info (path);
      entries
        << QStringLiteral ("%1, %2, %3")
             .arg (
               relative_path, QString::number (entry_info.size ()),
               QString::number (entry_info.lastModified ().toMSecsSinceEpoch ()));
    }
  entries.sort ();
  return entries;
}

inline QProcessEnvironment
ZrythmLauncher::environment () const
{
  return environment_from (QProcessEnvironment::systemEnvironment ());
}

inline QProcessEnvironment
ZrythmLauncher::environment_from (const QProcessEnvironment &base) const
{
  auto env = base;
  // names are compared without case: Windows reads them that way
  for (const auto &name : env.keys ())
    {
      if (name.startsWith (QStringLiteral ("ZRYTHM_"), Qt::CaseInsensitive))
        {
          env.remove (name);
        }
    }
  env.insert (QStringLiteral ("QT_QPA_PLATFORM"), QStringLiteral ("offscreen"));
  env.insert (QStringLiteral ("ZRYTHM_FATAL_DIALOG"), QStringLiteral ("0"));
  env.insert (QStringLiteral ("ZRYTHM_SKIP_PLUGIN_SCAN"), QStringLiteral ("1"));
#if defined(Q_OS_WIN)
  // the installed application does not include the offscreen platform
  // plugin; the Qt installation also holds it
  env.insert (
    QStringLiteral ("QT_PLUGIN_PATH"),
    QString::fromUtf8 (ZRYTHM_E2E_QT_PLUGINS_DIR));
#else
  env.insert (QStringLiteral ("HOME"), home_dir_);
#endif
#if defined(Q_OS_LINUX)
  env.insert (
    QStringLiteral ("XDG_CONFIG_HOME"), home_dir_ + QStringLiteral ("/.config"));
  env.insert (
    QStringLiteral ("XDG_DATA_HOME"),
    home_dir_ + QStringLiteral ("/.local/share"));
  env.insert (
    QStringLiteral ("XDG_CACHE_HOME"), home_dir_ + QStringLiteral ("/.cache"));
#endif
  return env;
}

} // namespace zrythm::e2e

#endif // ZRYTHM_TESTS_E2E_LAUNCHER_H
