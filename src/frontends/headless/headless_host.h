// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
#include <filesystem>
#include <memory>

#include "bootstrap/session.h"
#include "utils/qt.h"

#include <QObject>
#include <QString>

#include "operations/operation.h"
#include "operations/operation_environment.h"

/**
 * @addtogroup headless
 *
 * @{
 */

namespace zrythm::bootstrap::command_line
{
struct Request;
}

namespace zrythm::bootstrap
{
class ActiveSessionManager;
class ApplicationCore;
}

namespace zrythm::frontends::headless
{

/**
 * @brief The host without a user interface: it runs the project of its
 * command line and ends the run.
 *
 * The host opens or creates the requested project on the dummy audio
 * and MIDI hardware, runs the script requested with --script against it
 * once it is open, and serves the MCP endpoint of the session. The run
 * ends a fixed delay after startup with --quit-after-startup, when the
 * requested script ended, or when an operation asks the host to quit
 * through app.quit. An operation asks the host to open another project
 * in place of the open one through project.load.
 *
 * The exit status is EXIT_FAILURE when the requested project fails to
 * load or to be created, when a save of the project fails, when
 * startup does not end within command_line::kStartupTimeLimit (the
 * limit applies to every run), when the script did not run to its end,
 * or when work is still in progress when a quit reaches the quit wait
 * limit.
 *
 * The host needs the QCoreApplication of the process: create the host
 * after the application object and destroy it before that object.
 */
class HeadlessHost final : public QObject
{
  Q_OBJECT

public:
  /**
   * @brief Checks that the run @p request asks for can start.
   *
   * @return No value, or the message for the user when @p request
   * names no project to open or to create.
   */
  [[nodiscard]] static std::expected<void, QString>
  check_request (const bootstrap::command_line::Request &request);

  /**
   * @brief Prepares the run that @p request asks for.
   *
   * The requested project is opened or created, and the requested
   * script runs, once the event loop of the application runs.
   *
   * @param request The command line of the run. check_request()
   * accepts it.
   * @param parent Parent object.
   *
   * @throw ZrythmException When the installation is incomplete, the
   * user data directory cannot be used, a location cannot be given, or
   * the log cannot be started.
   * @throw std::runtime_error When a metronome sample cannot be read.
   */
  explicit HeadlessHost (
    const bootstrap::command_line::Request &request,
    QObject *                               parent = nullptr);
  ~HeadlessHost () override;
  Q_DISABLE_COPY_MOVE (HeadlessHost)

private:
  /**
   * @brief Creates the services of the run and the connections that
   * end it.
   */
  void initialize (const bootstrap::command_line::Request &request);

  /**
   * @brief Builds a session whose project lives in @p project_dir.
   *
   * The project runs on the dummy audio and MIDI hardware, opens no
   * plugin window and records nothing. The session asks the host to
   * quit and to open another project in place of its own.
   *
   * Main thread only.
   */
  [[nodiscard]] utils::QObjectUniquePtr<bootstrap::Session>
  make_session (const std::filesystem::path &project_dir);

  /** Opens or creates the project of the command line. */
  void open_requested_project ();

  /**
   * @brief Runs the script requested with --script when the requested
   * project is open, and drops it when that project fails to open.
   */
  void setup_script_run ();

  /**
   * @brief Runs the script file @p script_file against the project of
   * @p session through app.run_script, and ends the run with the
   * report of the job of the call.
   *
   * A file that cannot be read ends the run at once.
   */
  void run_requested_script (
    bootstrap::Session          &session,
    const std::filesystem::path &script_file);

  /**
   * @brief Logs the outcome in @p report of the run of @p script_file,
   * ends the run with a failure when the script did not run to its
   * end, and goes on with the quit.
   */
  void finish_script_run (
    const operations::OperationReport &report,
    const std::filesystem::path       &script_file);

  /**
   * @brief Ends the run with EXIT_FAILURE when startup is not over
   * within the startup time limit.
   *
   * Startup is over when the requested project is open.
   */
  void start_startup_limit ();

  /**
   * @brief Starts the countdown to the quit that follows the end of
   * startup.
   *
   * startup_finished() starts the countdown.
   */
  void setup_quit_after_startup ();

  /**
   * @brief Ends startup for the quit after startup.
   *
   * Stops the startup time limit and starts the countdown to the quit
   * when --quit-after-startup was given. Later calls do nothing.
   */
  void startup_finished ();

  /**
   * @brief Ends the run with EXIT_FAILURE because startup did not end
   * within the startup time limit.
   */
  void startup_time_limit_reached ();

  /**
   * @brief Quits when no work is in progress.
   *
   * The host leaves the event loop at once when neither project work
   * nor a script run is in progress, and otherwise when the last one
   * in progress ends. A quit that waits longer than the quit wait
   * limit ends the run anyway, with a warning and with EXIT_FAILURE.
   * Later requests do nothing.
   */
  void request_quit ();

  /**
   * @brief Lets the requested quit go on when no work is in progress.
   *
   * Work in progress is a script run whose report did not reach the
   * host, or a project creation, load or save. The call returns while
   * the job of the run or the script service is busy: the end of the
   * run makes the call again. Otherwise finish_quit() runs when no
   * project work is in progress, which is at once when none is.
   */
  void quit_when_work_ends ();

  /**
   * @brief Leaves the event loop with the exit status.
   *
   * The first call ends the run; later calls do nothing.
   */
  void finish_quit ();

  /**
   * @brief The hook that ends the run when a session operation asks
   * for it.
   *
   * The hook returns before the run ends: the quit starts on a later
   * event loop iteration, which leaves the caller time to send the
   * reply of the request that asked for it.
   */
  [[nodiscard]] zrythm::operations::QuitRequest quit_request () const;

  class Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace zrythm::frontends::headless

/**
 * @}
 */
