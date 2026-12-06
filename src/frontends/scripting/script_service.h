// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace zrythm::operations
{
class OperationDispatcher;
} // namespace zrythm::operations

namespace zrythm::frontends::scripting
{

/** How a script run ended. */
enum class ScriptOutcome
{
  /** The script ran to its end. */
  Completed,
  /** The script threw an exception. */
  Failed,
  /**
   * The script was stopped: its steps took longer than the timeout, a
   * wait for a job exceeded the wait timeout, or its session ended
   * while it waited for a job.
   */
  Interrupted,
  /** The script file could not be read. */
  NotRead,
};

/** The outcome of one script run. */
struct ScriptRunResult
{
  ScriptOutcome outcome{ ScriptOutcome::Completed };

  /**
   * The exception's message, why the script was stopped, or why the
   * file could not be read.
   */
  std::string message;

  /** The line of the exception in the script, or 0. */
  int line{};

  /**
   * One sentence that says what happened to the script in @p file, for
   * the log and the user.
   */
  [[nodiscard]] std::string describe (const std::filesystem::path &file) const;
};

/** Receives the result of a script run. */
using ScriptRunCallback = std::function<void (ScriptRunResult)>;

/**
 * Runs JavaScript scripts against the operations of a session.
 *
 * A script sees one global object, "zrythm": one function per
 * registered operation, and zrythm.call(id, args, expectedRevision) for
 * an id built at run time. Each call returns the operation report as
 * plain data. A script receives no model object, so every edit it makes
 * goes through an operation and into the undo history.
 *
 * A report that carries a job names asynchronous work that ends after
 * the call returned. A script waits for that work with yield:
 *
 *     const saved = yield zrythm.project.save ();
 *
 * The yield evaluates to the report of the call once the job ended: an
 * error report after the job failed or was canceled. A yield of any
 * other value evaluates to that value.
 *
 * Each run gets a new engine and takes place on the calling thread, in
 * steps: a step runs from the start or from a yield to the next yield
 * or to the end of the script. After a wait, the event loop of the
 * calling thread resumes the run. The steps of a run may take
 * timeout() together before the watchdog thread interrupts the engine,
 * and one wait may take wait_timeout().
 *
 * The source is the body of a generator function: a return at the top
 * level ends the script, and what the script declares at its top level
 * is local to the run.
 *
 * One service serves the application. The caller names the session with
 * the dispatcher of that session. The service is used on one thread,
 * and that thread runs an event loop.
 */
class ScriptService
{
public:
  /**
   * How long the steps of a run may take together before the watchdog
   * interrupts the engine.
   */
  static constexpr std::chrono::milliseconds kDefaultTimeout{ 5000 };

  /** How long a run may wait for one job before it is stopped. */
  static constexpr std::chrono::milliseconds kDefaultWaitTimeout{ 30000 };

  ScriptService ();
  ~ScriptService ();
  ScriptService (const ScriptService &) = delete;
  ScriptService &operator= (const ScriptService &) = delete;

  /** Sets how long the steps of a run may take together before the
   * watchdog interrupts the engine. */
  void set_timeout (std::chrono::milliseconds timeout);

  /** How long the steps of a run may take together before the watchdog
   * interrupts the engine. */
  [[nodiscard]] std::chrono::milliseconds timeout () const;

  /** Sets how long a run may wait for one job before it is stopped. */
  void set_wait_timeout (std::chrono::milliseconds timeout);

  /** How long a run may wait for one job before it is stopped. */
  [[nodiscard]] std::chrono::milliseconds wait_timeout () const;

  /**
   * Whether the service is busy: a run is in progress, which means it
   * runs its steps or waits for a job, or the report of a run waits
   * for the event loop. The service is free again when the callback
   * runs.
   */
  [[nodiscard]] bool running () const;

  /**
   * Runs the JavaScript file @p file against the operations that @p
   * dispatcher dispatches, as run() does. The file must hold UTF-8
   * text.
   *
   * @p on_ended receives the result of the run: the outcome NotRead
   * when the file could not be read.
   */
  void run_file (
    const operations::OperationDispatcher &dispatcher,
    const std::filesystem::path           &file,
    ScriptRunCallback                      on_ended);

  /**
   * Runs @p source as a script against the operations that @p
   * dispatcher dispatches. @p file_name appears in error positions.
   *
   * @p on_ended receives the result of the run exactly once, from the
   * event loop of the calling thread. It never runs inside this call.
   * It does not run when the service is destroyed before the event
   * loop delivered the report.
   *
   * @pre The service is not busy.
   * @pre @p on_ended is not empty.
   * @pre The dispatcher and the jobs of its environment stay alive
   * while the run is in progress, or end while the run waits for a
   * job.
   */
  void run (
    const operations::OperationDispatcher &dispatcher,
    std::string_view                       source,
    std::string_view                       file_name,
    ScriptRunCallback                      on_ended);

private:
  /** Checks the preconditions of run() for a run with @p on_ended. */
  void check_start (const ScriptRunCallback &on_ended) const;

  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace zrythm::frontends::scripting
