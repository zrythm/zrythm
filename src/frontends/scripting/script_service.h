// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <chrono>
#include <filesystem>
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
  /** The script did not end in time and was stopped. */
  Interrupted,
  /** The script file could not be read. */
  NotRead,
};

/** The outcome of one script run. */
struct ScriptRunResult
{
  ScriptOutcome outcome{ ScriptOutcome::Completed };

  /** The exception's message, or why the file could not be read. */
  std::string message;

  /** The line of the exception in the script, or 0. */
  int line{};

  /**
   * One sentence that says what happened to the script in @p file, for
   * the log and the user.
   */
  [[nodiscard]] std::string describe (const std::filesystem::path &file) const;
};

/**
 * Runs JavaScript scripts against the operations of a session.
 *
 * A script sees one global object, "zrythm": one function per
 * registered operation, and zrythm.call(id, args, expectedRevision) for
 * an id built at run time. Each call returns the operation report as
 * plain data. A script receives no model object, so every edit it makes
 * goes through an operation and into the undo history.
 *
 * Each run gets a new engine and runs on the calling thread. A script
 * that does not end within the timeout is interrupted from the
 * watchdog thread, and the calling thread continues.
 * One service serves the application. The caller names the session with
 * the dispatcher of that session.
 */
class ScriptService
{
public:
  ScriptService ();
  ~ScriptService ();
  ScriptService (const ScriptService &) = delete;
  ScriptService &operator= (const ScriptService &) = delete;

  /** Sets how long a script may run before it is interrupted. */
  void set_timeout (std::chrono::milliseconds timeout);
  [[nodiscard]] std::chrono::milliseconds timeout () const;

  /**
   * Runs the JavaScript file @p file against the operations that @p
   * dispatcher dispatches.
   */
  [[nodiscard]] ScriptRunResult run_file (
    const operations::OperationDispatcher &dispatcher,
    const std::filesystem::path           &file);

  /**
   * Runs @p source as a script against the operations that @p
   * dispatcher dispatches. @p file_name appears in error positions.
   */
  [[nodiscard]] ScriptRunResult run (
    const operations::OperationDispatcher &dispatcher,
    std::string_view                       source,
    std::string_view                       file_name);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace zrythm::frontends::scripting
