// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>

#include <QJSValue>

class QJSEngine;

namespace zrythm::frontends::scripting
{

/** What one call under the watchdog returned. */
struct ScriptEvaluation
{
  /** The value the call returned, or the exception the script threw. */
  QJSValue result;

  /** Whether the watchdog interrupted the engine before the call returned. */
  bool interrupted{};
};

/**
 * Interrupts a script engine whose call runs for too long.
 *
 * A script blocks the thread that runs it, so a timer on that thread
 * cannot fire: a thread of this object waits for the deadline and
 * interrupts the engine. run() starts a run, makes the call and ends
 * the run. The run also ends when the call throws.
 *
 * The owner and the thread share one mutex, and the thread touches the
 * engine only while it holds it. An interrupt therefore cannot land
 * after run() returned, and the owner may destroy the engine then.
 *
 * One run at a time: a call to run() while another run is active is
 * asserted.
 */
class ScriptWatchdog
{
public:
  ScriptWatchdog ();
  ~ScriptWatchdog ();
  ScriptWatchdog (const ScriptWatchdog &) = delete;
  ScriptWatchdog &operator= (const ScriptWatchdog &) = delete;

  /**
   * Calls @p step in @p engine and interrupts the engine when the call
   * runs longer than @p limit.
   *
   * @return What @p step returned, and whether the watchdog
   * interrupted the engine. After an interrupt the result is an error,
   * and the engine accepts scripts again when run() returns.
   *
   * @pre @p limit is greater than zero.
   */
  template <typename Step>
  [[nodiscard]] ScriptEvaluation
  run (QJSEngine &engine, std::chrono::milliseconds limit, Step &&step)
  {
    assert (limit > std::chrono::milliseconds::zero ());
    ScriptEvaluation evaluation;
    // ends the run before the caller lets the engine go out of scope,
    // also when the call throws
    const ArmedRun armed (*this, engine, limit);
    evaluation.result = step ();
    evaluation.interrupted = fired ();
    return evaluation;
  }

private:
  /**
   * The run that one run() call started. Ends the run when it goes
   * out of scope.
   */
  class ArmedRun
  {
  public:
    ArmedRun (
      ScriptWatchdog           &watchdog,
      QJSEngine                &engine,
      std::chrono::milliseconds limit)
        : watchdog_ (watchdog)
    {
      watchdog_.arm (engine, limit);
    }
    ~ArmedRun () { watchdog_.disarm (); }
    ArmedRun (const ArmedRun &) = delete;
    ArmedRun &operator= (const ArmedRun &) = delete;

  private:
    ScriptWatchdog &watchdog_;
  };

  void arm (QJSEngine &engine, std::chrono::milliseconds limit);
  bool disarm ();
  bool fired ();
  void thread_main (std::stop_token stop_token);

  std::mutex                  mutex_;
  std::condition_variable_any condition_;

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
