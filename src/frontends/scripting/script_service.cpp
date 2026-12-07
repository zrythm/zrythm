// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <chrono>
#include <expected>
#include <optional>
#include <string>
#include <utility>

#include "frontends/scripting/registry_bridge.h"
#include "frontends/scripting/script_service.h"
#include "frontends/scripting/script_watchdog.h"
#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/utf8_string.h"

#include <QByteArray>
#include <QJSEngine>
#include <QJSValueList>
#include <QObject>
#include <QString>
#include <QThread>
#include <QTimer>

#include "operations/job.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_report_json.h"
#include "operations/param_types.h"
#include <nlohmann/json.hpp>

namespace zrythm::frontends::scripting
{

namespace
{

/**
 * Steps the generator of a run.
 *
 * The arguments are the generator, the value the step resumes at, and
 * the JSON text of a report that replaces the value. One of the last
 * two is undefined.
 *
 * The result holds done and value, or thrown with the exception the
 * step threw. A script can throw any value, so the function catches
 * the exception: the host cannot tell a thrown value from a yielded
 * one.
 */
constexpr auto kStepFunction = R"js(
(function (generator, value, json) {
  try {
    const step = generator.next (json === undefined ? value : JSON.parse (json));
    return { done: step.done, value: step.value };
  } catch (error) {
    return { thrown: error };
  }
}))js";

/**
 * The base line number of the wrapped source. The wrapper puts one
 * line before the source, so the base 0 makes the engine report the
 * lines of the user's script.
 */
constexpr int kBaseLine = 0;

/** @p source as the body of a generator function. */
QString
wrapped (const QString &source)
{
  return QStringLiteral ("(function* __script () {\n") + source
         + QStringLiteral ("\n})");
}

/** The UTF-8 text of @p json. */
QString
json_text (const nlohmann::json &json)
{
  return utils::Utf8String::from_utf8_encoded_string (json.dump ()).to_qstring ();
}

/**
 * The id of the job @p value names, or no value when @p value is not
 * a report that carries a job.
 */
std::optional<QString>
job_id_of (const QJSValue &value)
{
  if (!value.isObject () || value.isArray ())
    {
      return std::nullopt;
    }
  const auto job = value.property (QStringLiteral ("job"));
  if (!job.isObject ())
    {
      return std::nullopt;
    }
  const auto id = job.property (QStringLiteral ("id"));
  if (!id.isString ())
    {
      return std::nullopt;
    }
  return id.toString ();
}

/** Why a run was stopped after @p timeout of running time, as a
 * message. */
std::string
stopped_for_running_time_message (std::chrono::milliseconds timeout)
{
  return utils::Utf8String::from_qstring (
           QObject::tr ("it did not end within %1 milliseconds")
             .arg (timeout.count ()))
    .str ();
}

/** The result of a run whose script threw @p error. */
ScriptRunResult
failed (const QJSValue &error)
{
  return {
    ScriptOutcome::Failed,
    utils::Utf8String::from_qstring (error.toString ()).str (),
    error.isError () ? error.property (QStringLiteral ("lineNumber")).toInt () : 0
  };
}

} // namespace

struct ScriptService::Impl
{
  Impl ();

  ScriptWatchdog watchdog;

  /**
   * How long the steps of a run may take together before the watchdog
   * interrupts the engine.
   */
  std::chrono::milliseconds timeout{ ScriptService::kDefaultTimeout };

  /** How long a run may wait for one job before it is stopped. */
  std::chrono::milliseconds wait_timeout{ ScriptService::kDefaultWaitTimeout };

  /** The thread that runs the service. */
  QThread * const thread{ QThread::currentThread () };

  /** Whether the report of a run waits for the event loop. */
  bool report_pending{};

  /**
   * Receives the queued reports of the runs. The destruction of the
   * object drops a report that was not delivered.
   */
  QObject report_context;

  /** Counts the wait of the run in progress. */
  QTimer wait_timer;

  class Run;

  /** The run in progress, or null. */
  std::unique_ptr<Run> run;

  /**
   * Ends the run in progress and reports @p result to its callback
   * from the event loop of the thread.
   */
  void end_run (ScriptRunResult result);

  /**
   * Reports @p result to @p on_ended from the event loop of the
   * thread.
   */
  void report_later (ScriptRunCallback on_ended, ScriptRunResult result);
};

/**
 * One run of a script: its engine, its steps and, between two steps,
 * its wait for a job.
 *
 * A run ends in finish(), which destroys it.
 */
class ScriptService::Impl::Run : public QObject
{
public:
  Run (
    Impl                                  &service,
    const operations::OperationDispatcher &dispatcher,
    QString                                file_name,
    ScriptRunCallback                      on_ended)
      : service_ (service), dispatcher_ (dispatcher),
        file_name_ (std::move (file_name)), on_ended_ (std::move (on_ended))
  {
    engine_ = std::make_unique<QJSEngine> ();
    install_registry_bridge (*engine_, dispatcher_.registry (), dispatcher_);
    step_function_ = engine_->evaluate (QString::fromUtf8 (kStepFunction));
    // The session ends while the run waits for a job, between two steps
    const auto ended = [this] () { session_ended (); };
    QObject::connect (&dispatcher_, &QObject::destroyed, this, ended);
    QObject::connect (&jobs (), &QObject::destroyed, this, ended);
    QObject::connect (&wait_timer (), &QTimer::timeout, this, &Run::wait_ended);
  }

  Run (const Run &) = delete;
  Run &operator= (const Run &) = delete;

  /** Compiles @p source and runs the first step. */
  void start (const QString &source)
  {
    const QString program = wrapped (source);
    auto          compiled = under_watch ([&] {
      return engine_->evaluate (program, file_name_, kBaseLine);
    });
    if (!compiled.has_value ())
      {
        finish (compiled.error ());
        return;
      }
    // The compilation reports syntax errors and nothing else
    if (compiled->isError ())
      {
        finish (failed (*compiled));
        return;
      }
    auto generator = under_watch ([&] {
      return compiled->call (QJSValueList{});
    });
    if (!generator.has_value ())
      {
        finish (generator.error ());
        return;
      }
    // the call of a generator function returns its generator
    assert (generator->isObject ());
    generator_ = *generator;
    resume_with (QJSValue (), QString ());
  }

  /** The callback of the run, for the one who ends the run. */
  [[nodiscard]] ScriptRunCallback take_callback ()
  {
    return std::exchange (on_ended_, nullptr);
  }

private:
  /** The jobs of the session of the run. */
  [[nodiscard]] operations::JobTracker &jobs () const
  {
    return dispatcher_.environment ().jobs ();
  }

  /** The timer that bounds the wait of the run. */
  [[nodiscard]] QTimer &wait_timer () const { return service_.wait_timer; }

  /**
   * The report of the call that started the job with the id @p id, as
   * it is now, or no value when the tracker holds no job with the id.
   */
  [[nodiscard]] std::optional<operations::OperationReport>
  report_of (const QString &id) const
  {
    return jobs ().report_of (utils::Utf8String::from_qstring (id).view ());
  }

  /**
   * Calls @p step in the engine under the watchdog, with the running
   * time the run has left. A wait for a job takes no running time.
   *
   * @return What @p step returned, or the end of the run when the run
   * has no running time left or the watchdog interrupted the engine.
   */
  template <typename Step>
  [[nodiscard]] std::expected<QJSValue, ScriptRunResult>
  under_watch (Step &&step)
  {
    const auto left = service_.timeout - running_time_;
    if (left <= std::chrono::steady_clock::duration::zero ())
      {
        return std::unexpected (stopped_for_running_time ());
      }
    const auto started = std::chrono::steady_clock::now ();
    const auto evaluation = service_.watchdog.run (
      *engine_,
      std::max (
        std::chrono::ceil<std::chrono::milliseconds> (left),
        std::chrono::milliseconds{ 1 }),
      std::forward<Step> (step));
    running_time_ += std::chrono::steady_clock::now () - started;
    if (evaluation.interrupted)
      {
        return std::unexpected (stopped_for_running_time ());
      }
    return evaluation.result;
  }

  /** Why the run was stopped after its running time. */
  [[nodiscard]] ScriptRunResult stopped_for_running_time () const
  {
    return {
      ScriptOutcome::Interrupted,
      stopped_for_running_time_message (service_.timeout), 0
    };
  }

  /**
   * Runs the step that resumes at @p value or at the report in the
   * JSON text @p json, and each step that follows at once, until the
   * script ends or waits for a job.
   *
   * A yield of the report of a job the session knows evaluates to the
   * report of the job after the job ended. Any other yielded value
   * evaluates to itself.
   */
  void resume_with (QJSValue value, QString json)
  {
    while (true)
      {
        auto stepped = under_watch ([&] {
          return step_function_.call (
            { generator_, value,
              json.isEmpty () ? QJSValue () : QJSValue (json) });
        });
        if (!stepped.has_value ())
          {
            finish (stepped.error ());
            return;
          }
        assert (stepped->isObject ());
        if (stepped->hasProperty (QStringLiteral ("thrown")))
          {
            finish (failed (stepped->property (QStringLiteral ("thrown"))));
            return;
          }
        if (stepped->property (QStringLiteral ("done")).toBool ())
          {
            finish (ScriptRunResult{});
            return;
          }
        const QJSValue yielded = stepped->property (QStringLiteral ("value"));
        const auto     job_id = job_id_of (yielded);
        if (job_id.has_value ())
          {
            const auto report = report_of (*job_id);
            if (report.has_value ())
              {
                // report_of() carries the job in its current state
                if (!report->job->ended ())
                  {
                    wait_for (*job_id);
                    return;
                  }
                value = QJSValue ();
                json = json_text (operations::report_to_json (*report));
                continue;
              }
          }
        // Any other value evaluates to itself: also a report of a job
        // the session does not know
        value = yielded;
        json = QString ();
      }
  }

  /** Waits for the end of the job with the id @p job_id. */
  void wait_for (const QString &job_id)
  {
    awaited_job_ = job_id;
    // The job started in the step that yielded its report: the run
    // hears its end
    job_connection_ = QObject::connect (
      &jobs (), &operations::JobTracker::jobChanged, this, &Run::job_changed);
    wait_timer ().start (service_.wait_timeout);
  }

  /** Goes on with the run when the awaited job ended. */
  void job_changed (const QString &id)
  {
    if (awaited_job_.isEmpty () || id != awaited_job_)
      {
        return;
      }
    const auto report = report_of (id);
    if (!report.has_value () || !report->job->ended ())
      {
        return;
      }
    QObject::disconnect (job_connection_);
    wait_timer ().stop ();
    awaited_job_.clear ();
    resume_with (QJSValue (), json_text (operations::report_to_json (*report)));
  }

  /** Ends the run: the wait of the run exceeded the wait timeout. */
  void wait_ended ()
  {
    finish (
      { ScriptOutcome::Interrupted,
        utils::Utf8String::from_qstring (
          QObject::tr ("it waited longer than %1 milliseconds for a job")
            .arg (service_.wait_timeout.count ()))
          .str (),
        0 });
  }

  /**
   * Ends the run: the session of the run ended. The session ends
   * between two steps, so a run that waits ends here.
   */
  void session_ended ()
  {
    finish (
      { ScriptOutcome::Interrupted,
        utils::Utf8String::from_qstring (
          QObject::tr ("the session ended while it waited for a job"))
          .str (),
        0 });
  }

  /** Ends the run with @p result. The call destroys this run. */
  void finish (ScriptRunResult result)
  {
    service_.end_run (std::move (result));
  }

  Impl                                  &service_;
  const operations::OperationDispatcher &dispatcher_;
  const QString                          file_name_;
  ScriptRunCallback                      on_ended_;

  /** The time the steps of the run took so far. */
  std::chrono::steady_clock::duration running_time_{};

  /** The connection to the jobs of the session, while the run waits. */
  QMetaObject::Connection job_connection_;

  /** The id of the awaited job; empty while the run runs no wait. */
  QString awaited_job_;

  std::unique_ptr<QJSEngine> engine_;

  // Declared after the engine, so that they are destroyed before it
  QJSValue step_function_;
  QJSValue generator_;
};

// Defined after Run: the exception cleanup of the constructor body
// destroys run, which needs the complete type
ScriptService::Impl::Impl ()
{
  wait_timer.setSingleShot (true);
}

void
ScriptService::Impl::end_run (ScriptRunResult result)
{
  wait_timer.stop ();
  const auto on_ended = run->take_callback ();
  run.reset ();
  report_later (std::move (on_ended), std::move (result));
}

void
ScriptService::Impl::report_later (
  ScriptRunCallback on_ended,
  ScriptRunResult   result)
{
  report_pending = true;
  QTimer::singleShot (
    std::chrono::milliseconds{ 0 }, &report_context,
    [this, callback = std::move (on_ended), result] {
      // The callback may start the next run: the service is free
      // before the callback runs
      report_pending = false;
      callback (result);
    });
}

ScriptService::ScriptService () : impl_ (std::make_unique<Impl> ()) { }

ScriptService::~ScriptService ()
{
  // A run that is in progress ends here. Its callback does not run: a
  // report that waits for the event loop is dropped with the
  // destruction of report_context
  impl_->run.reset ();
}

void
ScriptService::set_timeout (std::chrono::milliseconds timeout)
{
  impl_->timeout = timeout;
}

std::chrono::milliseconds
ScriptService::timeout () const
{
  return impl_->timeout;
}

void
ScriptService::set_wait_timeout (std::chrono::milliseconds timeout)
{
  impl_->wait_timeout = timeout;
}

std::chrono::milliseconds
ScriptService::wait_timeout () const
{
  return impl_->wait_timeout;
}

bool
ScriptService::running () const
{
  return impl_->run != nullptr || impl_->report_pending;
}

void
ScriptService::check_start (const ScriptRunCallback &on_ended) const
{
  assert (on_ended);
  // one run at a time
  assert (!running ());
  assert (QThread::currentThread () == impl_->thread);
}

std::string
ScriptRunResult::describe (const std::filesystem::path &file) const
{
  const auto name = utils::Utf8String::from_path (file).to_qstring ();
  const auto text =
    utils::Utf8String::from_utf8_encoded_string (message).to_qstring ();
  QString sentence;
  switch (outcome)
    {
    case ScriptOutcome::Completed:
      sentence = QObject::tr ("script '%1' ran to its end").arg (name);
      break;
    case ScriptOutcome::Failed:
      sentence =
        line > 0
          ? QObject::tr ("script '%1' failed at line %2: %3")
              .arg (name, QString::number (line), text)
          : QObject::tr ("script '%1' failed: %2").arg (name, text);
      break;
    case ScriptOutcome::Interrupted:
      sentence = QObject::tr ("script '%1' was stopped: %2").arg (name, text);
      break;
    case ScriptOutcome::NotRead:
      sentence =
        QObject::tr ("script file '%1' could not be read: %2").arg (name, text);
      break;
    }
  return utils::Utf8String::from_qstring (sentence).str ();
}

void
ScriptService::run_file (
  const operations::OperationDispatcher &dispatcher,
  const std::filesystem::path           &file,
  ScriptRunCallback                      on_ended)
{
  check_start (on_ended);
  QByteArray bytes;
  try
    {
      bytes = utils::io::read_file_contents (file);
    }
  catch (const utils::ZrythmException &e)
    {
      const auto reason = e.what_string ();
      impl_->report_later (
        std::move (on_ended),
        { ScriptOutcome::NotRead, std::string (reason.view ()), 0 });
      return;
    }
  const std::string_view source{
    bytes.constData (), static_cast<std::size_t> (bytes.size ())
  };
  if (!operations::is_valid_utf8 (source))
    {
      impl_->report_later (
        std::move (on_ended),
        { ScriptOutcome::NotRead,
          utils::Utf8String::from_qstring (
            QObject::tr ("the file is not UTF-8 text"))
            .str (),
          0 });
      return;
    }
  const auto file_name = utils::Utf8String::from_path (file);
  run (dispatcher, source, file_name.view (), std::move (on_ended));
}

void
ScriptService::run (
  const operations::OperationDispatcher &dispatcher,
  std::string_view                       source,
  std::string_view                       file_name,
  ScriptRunCallback                      on_ended)
{
  check_start (on_ended);
  impl_->run = std::make_unique<Impl::Run> (
    *impl_, dispatcher,
    utils::Utf8String::from_utf8_encoded_string (file_name).to_qstring (),
    std::move (on_ended));
  // The run may end inside start(); its report waits for the event
  // loop then
  impl_->run->start (
    utils::Utf8String::from_utf8_encoded_string (source).to_qstring ());
}

} // namespace zrythm::frontends::scripting
