// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>

#include "frontends/scripting/script_watchdog.h"

#include <QJSEngine>

namespace zrythm::frontends::scripting
{

/**
 * The run that one evaluate() call started. Ends the run when it goes
 * out of scope.
 */
class ScriptWatchdog::ArmedRun
{
public:
  ArmedRun (ScriptWatchdog &watchdog, QJSEngine &engine) : watchdog_ (watchdog)
  {
    watchdog_.arm (engine);
  }
  ~ArmedRun () { watchdog_.disarm (); }
  ArmedRun (const ArmedRun &) = delete;
  ArmedRun &operator= (const ArmedRun &) = delete;

private:
  ScriptWatchdog &watchdog_;
};

ScriptWatchdog::ScriptWatchdog ()
    : thread_ ([this] (std::stop_token stop_token) { thread_main (stop_token); })
{
}

ScriptWatchdog::~ScriptWatchdog ()
{
  thread_.request_stop ();
  condition_.notify_all ();
  thread_.join ();
}

void
ScriptWatchdog::set_timeout (std::chrono::milliseconds timeout)
{
  timeout_ = timeout;
}

std::chrono::milliseconds
ScriptWatchdog::timeout () const
{
  return timeout_;
}

void
ScriptWatchdog::arm (QJSEngine &engine)
{
  std::lock_guard lock (mutex_);
  // one run at a time
  assert (engine_ == nullptr);
  engine_ = &engine;
  deadline_ = std::chrono::steady_clock::now () + timeout_;
  fired_ = false;
  ++generation_;
  condition_.notify_all ();
}

bool
ScriptWatchdog::disarm ()
{
  std::lock_guard lock (mutex_);
  QJSEngine *     engine = engine_;
  engine_ = nullptr;
  ++generation_;
  condition_.notify_all ();
  const bool interrupted = fired_;
  fired_ = false;
  if (interrupted)
    {
      // the engine refuses every script until it is enabled again
      engine->setInterrupted (false);
    }
  return interrupted;
}

bool
ScriptWatchdog::fired ()
{
  std::lock_guard lock (mutex_);
  return fired_;
}

ScriptEvaluation
ScriptWatchdog::
  evaluate (QJSEngine &engine, const QString &source, const QString &file_name)
{
  ScriptEvaluation evaluation;
  // ends the run before the caller lets the engine go out of scope, also
  // when the evaluation throws
  const ArmedRun armed (*this, engine);
  evaluation.result = engine.evaluate (source, file_name, 1, &evaluation.stack);
  evaluation.interrupted = fired ();
  return evaluation;
}

void
ScriptWatchdog::thread_main (std::stop_token stop_token)
{
  std::unique_lock lock (mutex_);
  while (!stop_token.stop_requested ())
    {
      condition_.wait (lock, stop_token, [this] { return engine_ != nullptr; });
      if (engine_ == nullptr)
        {
          // stopping: there is no run to watch
          continue;
        }
      const auto watched = generation_;
      // waits until the deadline or until the run ends
      condition_.wait_until (lock, stop_token, deadline_, [this, watched] {
        return generation_ != watched;
      });
      if (generation_ != watched || stop_token.stop_requested ())
        {
          // the run ended, or the watchdog is stopping
          continue;
        }
      engine_->setInterrupted (true);
      fired_ = true;
      // the engine stays interrupted until the owner ends the run
      condition_.wait (lock, stop_token, [this, watched] {
        return generation_ != watched;
      });
    }
}

} // namespace zrythm::frontends::scripting
