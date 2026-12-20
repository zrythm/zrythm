// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <chrono>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "utils/utf8_string.h"

#include "operations/operation_dispatcher.h"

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
};

/** The outcome of one script run. */
struct ScriptRunResult
{
  ScriptOutcome outcome{ ScriptOutcome::Completed };

  /** The exception's message, or why the script was stopped. */
  std::string message;

  /** The line of the exception in the script, or 0. */
  int line{};

  /**
   * The JSON text of the value the script returned at its top level,
   * or empty when it returned nothing. A run that did not complete
   * carries nothing.
   */
  std::string return_value_json;

  /**
   * One sentence that says what happened to the script named @p name,
   * for the log and the user.
   */
  [[nodiscard]] std::string describe (std::string_view name) const;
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
 * Everything the script edits from the start of the run or from a wait
 * to the next wait is one undo step, "Run Script '<name>'". A step that
 * pushes nothing adds nothing to the history. A step that fails, because
 * the script threw, returned a value that is not plain data, or was
 * stopped, is reverted: the history then holds what it held before the
 * step. A step that went before a wait stays.
 *
 * A script groups edits across waits with transaction.begin,
 * transaction.commit and transaction.abort. The call to begin ends the
 * step in progress, and the transaction stays open across waits until
 * the script ends it. A run that ends commits a transaction the script
 * left open, and a run that fails or is stopped reverts it.
 *
 * A run owns the group of the undo history while it holds one: during
 * its steps, and across a wait while one of its transactions is open.
 * While it does, the edits of every other caller are refused with
 * InvalidState, and the message names the script.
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

/**
 * Checks the syntax of the script @p source without running it.
 * Returns no value when the script parses, and its first syntax error
 * otherwise.
 */
[[nodiscard]] std::optional<operations::ScriptSyntaxError>
check_script_syntax (std::string_view source);

/**
 * Reads the source of the script file @p file, or returns the reason
 * when the file cannot be read or is not UTF-8 text.
 */
[[nodiscard]] std::expected<std::string, utils::Utf8String>
read_script_source (const std::filesystem::path &file);

/**
 * The operations::ScriptRunStarter that runs the scripts with @p
 * service. A run while the service is busy is refused with
 * InvalidState.
 */
[[nodiscard]] operations::ScriptRunStarter
make_script_run_starter (ScriptService &service);

/** The request that checks scripts with check_script_syntax(). */
[[nodiscard]] operations::ScriptCheckRequest
make_script_check_request ();

} // namespace zrythm::frontends::scripting
