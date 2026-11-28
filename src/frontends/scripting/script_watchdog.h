// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <stop_token>
#include <thread>

#include <QJSValue>
#include <QString>
#include <QStringList>

class QJSEngine;

namespace zrythm::frontends::scripting
{

/** What one evaluation of a script returned. */
struct ScriptEvaluation
{
  /** The value of the last expression, or the exception the script threw. */
  QJSValue result;

  /**
   * The frames of the exception the script threw. Empty when the script
   * threw none, or threw a syntax error that carries no position.
   */
  QStringList stack;

  /** Whether the watchdog interrupted the engine before the script ended. */
  bool interrupted{};
};

/**
 * Interrupts a script engine whose script runs for too long.
 *
 * A script blocks the thread that evaluates it, so a timer on that
 * thread cannot fire: a thread of this object waits for the deadline and
 * interrupts the engine. evaluate() starts a run, evaluates the script
 * and ends the run. The run also ends when the evaluation throws.
 *
 * The owner and the thread share one mutex, and the thread touches the
 * engine only while it holds it. An interrupt therefore cannot land
 * after evaluate() returned, and the owner may destroy the engine then.
 *
 * One run at a time: a call to evaluate() while another run is active
 * is asserted.
 */
class ScriptWatchdog
{
public:
  /** How long a script may run before it is interrupted. */
  static constexpr std::chrono::milliseconds kDefaultTimeout{ 5000 };

  ScriptWatchdog ();
  ~ScriptWatchdog ();
  ScriptWatchdog (const ScriptWatchdog &) = delete;
  ScriptWatchdog &operator= (const ScriptWatchdog &) = delete;

  /**
   * Sets how long the runs of evaluate() may take before they are
   * interrupted. The owner thread calls this and timeout().
   */
  void set_timeout (std::chrono::milliseconds timeout);
  [[nodiscard]] std::chrono::milliseconds timeout () const;

  /**
   * Evaluates @p source in @p engine, as QJSEngine::evaluate does, and
   * interrupts the engine when the script runs longer than the timeout.
   * @p file_name appears in error positions.
   *
   * Returns what the evaluation returned. When the watchdog interrupted
   * the engine, the result is an error and interrupted is true. The
   * engine accepts scripts again when evaluate() returns.
   */
  [[nodiscard]] ScriptEvaluation
  evaluate (QJSEngine &engine, const QString &source, const QString &file_name);

private:
  class ArmedRun;

  void arm (QJSEngine &engine);
  bool disarm ();
  bool fired ();
  void thread_main (std::stop_token stop_token);

  std::mutex                  mutex_;
  std::condition_variable_any condition_;
  std::chrono::milliseconds   timeout_{ kDefaultTimeout };

  /** The engine of the armed run, or null. */
  QJSEngine * engine_{};

  /** When the armed run is due for an interrupt. */
  std::chrono::steady_clock::time_point deadline_{};

  /**
   * Counts the arming and the ending of runs. The thread compares it to
   * tell the run it watches from a run armed since.
   */
  std::uint64_t generation_{};

  /** Whether the watchdog interrupted the armed run. */
  bool fired_{};

  std::jthread thread_;
};

} // namespace zrythm::frontends::scripting
