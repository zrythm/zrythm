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
#include <QPromise>
#include <QString>
#include <QThread>
#include <QTimer>

#include "operations/job.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_report_json.h"
#include "operations/param_types.h"
#include "operations/transaction_tracker.h"
#include <fmt/format.h>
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
    .outcome = ScriptOutcome::Failed,
    .message = utils::Utf8String::from_qstring (error.toString ()).str (),
    .line =
      error.isError () ? error.property (QStringLiteral ("lineNumber")).toInt () : 0
  };
}

/**
 * The name of the caller of a run of the script file @p file_name, as
 * the messages of the operations write it.
 */
std::string
caller_name (const QString &file_name)
{
  return fmt::format (
    "the script '{}'", utils::Utf8String::from_qstring (file_name).view ());
}

/**
 * The JSON text of the plain data @p value holds, or the reason when
 * @p value is not plain data. An undefined value, what a script
 * returns when it returns nothing, gives empty text.
 */
std::expected<std::string, std::string>
returned_json_text (QJSEngine &engine, const QJSValue &value)
{
  if (value.isUndefined ())
    {
      return std::string{};
    }
  auto json = scripting_detail::script_value_to_json (engine, value);
  if (!json.has_value ())
    {
      return std::unexpected (json.error ());
    }
  return json->dump ();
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
        jobs_ (dispatcher_.environment ().jobs ()),
        groups_ (dispatcher_.environment ().transactions ()),
        file_name_ (std::move (file_name)), on_ended_ (std::move (on_ended)),
        caller_ (operations::make_caller (caller_name (file_name_)))
  {
    engine_ = std::make_unique<QJSEngine> ();
    install_registry_bridge (
      *engine_, dispatcher_.registry (), dispatcher_, caller_,
      [this] () -> std::optional<std::string> {
        // The run ends after the step returned: its engine is in use here
        step_failure_ = ensure_step ();
        return step_failure_;
      });
    step_function_ = engine_->evaluate (QString::fromUtf8 (kStepFunction));
    // The session ends while the run waits for a job, between two steps
    const auto ended = [this] () { session_ended (); };
    QObject::connect (&dispatcher_, &QObject::destroyed, this, ended);
    QObject::connect (&jobs_, &QObject::destroyed, this, ended);
    QObject::connect (&wait_timer (), &QTimer::timeout, this, &Run::wait_ended);
  }

  /**
   * A run that ends without a report, because the service was
   * destroyed, reverts the group it has.
   */
  ~Run () override { end_run_groups (false); }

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
  /** The label of the undo step of the run. */
  [[nodiscard]] QString undo_label () const
  {
    return QObject::tr ("Run Script '%1'").arg (file_name_);
  }

  /**
   * Makes sure the run has a group on the tracker: the transaction it
   * began, or an undo step under the name of the script.
   *
   * @return The message of the tracker's refusal, or no value when the
   * run has a group.
   */
  [[nodiscard]] std::optional<std::string> ensure_step ()
  {
    auto ensured = groups_.ensure_script_step (undo_label (), caller_);
    if (ensured.has_value ())
      {
        return std::nullopt;
      }
    return ensured.error ().text.str ();
  }

  /**
   * Ends the group of the run on the tracker: committed when @p
   * succeeded is true, reverted otherwise.
   *
   * @return False when a group of the run was open and the stack
   * refused to end it that way. The tracker logs the refusal.
   */
  bool end_run_groups (bool succeeded)
  {
    return groups_.end_of_run (caller_, succeeded);
  }

  /** The failed run whose undo step could not be committed. */
  [[nodiscard]] static ScriptRunResult step_not_committed ()
  {
    return {
      .outcome = ScriptOutcome::Failed,
      .message =
        utils::Utf8String::from_qstring (
          QObject::tr (
            "the undo step of the script could not be committed, so the run ended"))
          .str (),
      .line = 0
    };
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
    return jobs_.report_of (utils::Utf8String::from_qstring (id).view ());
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
      .outcome = ScriptOutcome::Interrupted,
      .message = stopped_for_running_time_message (service_.timeout),
      .line = 0
    };
  }

  /**
   * Runs the step that resumes at @p value or at the report in the
   * JSON text @p json, and each step that follows at once, until the
   * script ends or waits for a job.
   *
   * The edits of the run sit in its group on the tracker. A step is
   * committed when the script ends or waits, and reverted when the
   * script fails or is stopped in the call. A transaction of the script
   * is committed when the run ends, and reverted when the run fails or
   * is stopped.
   *
   * The run ends as failed, with the reason of the tracker, when the
   * tracker gives it no group at its start or for a call of the
   * script.
   *
   * A yield of the report of a job the session knows evaluates to the
   * report of the job after the job ended. Any other yielded value
   * evaluates to itself.
   */
  void resume_with (QJSValue value, QString json)
  {
    if (const auto failure = ensure_step (); failure.has_value ())
      {
        finish (
          { .outcome = ScriptOutcome::Failed, .message = *failure, .line = 0 });
        return;
      }
    while (true)
      {
        auto stepped = under_watch ([&] {
          return step_function_.call (
            { generator_, value,
              json.isEmpty () ? QJSValue () : QJSValue (json) });
        });
        if (!stepped.has_value ())
          {
            end_run_groups (false);
            finish (stepped.error ());
            return;
          }
        assert (stepped->isObject ());
        if (stepped->hasProperty (QStringLiteral ("thrown")))
          {
            end_run_groups (false);
            finish (failed (stepped->property (QStringLiteral ("thrown"))));
            return;
          }
        // The tracker refused a group to a call of the script
        if (step_failure_.has_value ())
          {
            end_run_groups (false);
            finish (
              { .outcome = ScriptOutcome::Failed,
                .message = step_failure_.value (),
                .line = 0 });
            return;
          }
        if (stepped->property (QStringLiteral ("done")).toBool ())
          {
            finish_with_returned (stepped->property (QStringLiteral ("value")));
            return;
          }
        if (wait_when_a_job_runs (*stepped, value, json))
          {
            return;
          }
      }
  }

  /**
   * Ends the undo step with the value the script returned at its top
   * level, and the run with it. A value that is not plain data reverts
   * the group of the run and fails the run. A group that could not be
   * committed fails the run too.
   */
  void finish_with_returned (const QJSValue &returned_value)
  {
    auto       returned = returned_json_text (*engine_, returned_value);
    const bool plain_data = returned.has_value ();
    const bool group_ended = end_run_groups (plain_data);
    if (!plain_data)
      {
        finish (
          { .outcome = ScriptOutcome::Failed,
            .message =
              "the script returned a value that is not plain data ("
              + returned.error () + ")",
            .line = 0 });
        return;
      }
    if (!group_ended)
      {
        finish (step_not_committed ());
        return;
      }
    ScriptRunResult result;
    result.return_value_json = std::move (*returned);
    finish (std::move (result));
  }

  /**
   * Goes on with the run at the value the step @p stepped yielded, or
   * makes the run wait when that value is the report of a job that
   * still runs. Returns whether the run waits.
   *
   * A wait commits the undo step of the run. A transaction of the
   * script stays open across the wait.
   */
  bool
  wait_when_a_job_runs (const QJSValue &stepped, QJSValue &value, QString &json)
  {
    const QJSValue yielded = stepped.property (QStringLiteral ("value"));
    const auto     job_id = job_id_of (yielded);
    if (job_id.has_value ())
      {
        const auto report = report_of (*job_id);
        if (report.has_value ())
          {
            // report_of() carries the job in its current state
            if (!report->job->ended ())
              {
                if (groups_.commit_script_step ())
                  {
                    wait_for (*job_id);
                  }
                else
                  {
                    end_run_groups (false);
                    finish (step_not_committed ());
                  }
                return true;
              }
            value = QJSValue ();
            json = json_text (operations::report_to_json (*report));
            return false;
          }
      }
    // Any other value evaluates to itself: also a report of a job
    // the session does not know
    value = yielded;
    json = QString ();
    return false;
  }

  /** Waits for the end of the job with the id @p job_id. */
  void wait_for (const QString &job_id)
  {
    awaited_job_ = job_id;
    // The job started in the step that yielded its report: the run
    // hears its end
    job_connection_ = QObject::connect (
      &jobs_, &operations::JobTracker::jobChanged, this, &Run::job_changed);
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
    end_run_groups (false);
    finish (
      { .outcome = ScriptOutcome::Interrupted,
        .message =
          utils::Utf8String::from_qstring (
            QObject::tr ("it waited longer than %1 milliseconds for a job")
              .arg (service_.wait_timeout.count ()))
            .str (),
        .line = 0 });
  }

  /**
   * Ends the run: the session of the run ended. The session ends
   * between two steps, so a run that waits ends here.
   */
  void session_ended ()
  {
    // A commit needs no cooperation of the engine, which is stopping
    end_run_groups (true);
    finish (
      { .outcome = ScriptOutcome::Interrupted,
        .message =
          utils::Utf8String::from_qstring (
            QObject::tr ("the session ended while it waited for a job"))
            .str (),
        .line = 0 });
  }

  /** Ends the run with @p result. The call destroys this run. */
  void finish (ScriptRunResult result)
  {
    service_.end_run (std::move (result));
  }

  Impl                                  &service_;
  const operations::OperationDispatcher &dispatcher_;
  /** The jobs of the session of the run. */
  operations::JobTracker &jobs_;
  /** The groups of the undo history of the session of the run. */
  operations::TransactionTracker &groups_;
  const QString                   file_name_;
  ScriptRunCallback               on_ended_;
  /** The caller the run dispatches its calls as. */
  const operations::CallerId caller_;
  /** Why the tracker refused a group to the last call of the script;
   * empty when it refused none. */
  std::optional<std::string> step_failure_;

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
ScriptRunResult::describe (std::string_view name) const
{
  const auto name_text =
    utils::Utf8String::from_utf8_encoded_string (name).to_qstring ();
  const auto text =
    utils::Utf8String::from_utf8_encoded_string (message).to_qstring ();
  QString sentence;
  switch (outcome)
    {
    case ScriptOutcome::Completed:
      sentence = QObject::tr ("script '%1' ran to its end").arg (name_text);
      break;
    case ScriptOutcome::Failed:
      sentence =
        line > 0
          ? QObject::tr ("script '%1' failed at line %2: %3")
              .arg (name_text, QString::number (line), text)
          : QObject::tr ("script '%1' failed: %2").arg (name_text, text);
      break;
    case ScriptOutcome::Interrupted:
      sentence =
        QObject::tr ("script '%1' was stopped: %2").arg (name_text, text);
      break;
    }
  return utils::Utf8String::from_qstring (sentence).str ();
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

std::optional<operations::ScriptSyntaxError>
check_script_syntax (std::string_view source)
{
  QJSEngine engine;
  // Evaluating the wrapped source creates the function and reports the
  // syntax errors; nothing in the body runs
  const auto compiled = engine.evaluate (
    wrapped (utils::Utf8String::from_utf8_encoded_string (source).to_qstring ()),
    QStringLiteral ("script"), kBaseLine);
  if (!compiled.isError ())
    {
      return std::nullopt;
    }
  return operations::ScriptSyntaxError{
    .message =
      utils::Utf8String::from_qstring (
        compiled.property (QStringLiteral ("message")).toString ())
        .str (),
    .line = compiled.property (QStringLiteral ("lineNumber")).toInt ()
  };
}

operations::ScriptRunStarter
make_script_run_starter (ScriptService &service)
{
  return
    [&service] (
      const operations::OperationDispatcher &dispatcher,
      std::string_view source, std::string_view name)
      -> std::expected<operations::ScriptRunStart, utils::RefusalReason> {
      if (service.running ())
        {
          return std::unexpected (
            utils::RefusalReason{
              .kind = utils::RefusalKind::InvalidState,
              .text = utils::Utf8String::from_utf8_encoded_string (
                "a script is running already") });
        }
      auto promise = std::make_shared<QPromise<QString>> ();
      promise->start ();
      auto future = promise->future ();
      service.run (
        dispatcher, source, name,
        [promise,
         script_name = std::string (name)] (const ScriptRunResult &result) {
          if (result.outcome == ScriptOutcome::Completed)
            {
              promise->addResult (
                utils::Utf8String::from_utf8_encoded_string (
                  result.return_value_json)
                  .to_qstring ());
            }
          else
            {
              promise->setException (
                std::make_exception_ptr (
                  utils::ZrythmException (result.describe (script_name))));
            }
          promise->finish ();
        });
      return operations::ScriptRunStart{ .end = std::move (future) };
    };
}

operations::ScriptCheckRequest
make_script_check_request ()
{
  return [] (std::string_view source) { return check_script_syntax (source); };
}

std::expected<std::string, utils::Utf8String>
read_script_source (const std::filesystem::path &file)
{
  try
    {
      const auto             bytes = utils::io::read_file_contents (file);
      const std::string_view text{
        bytes.constData (), static_cast<std::size_t> (bytes.size ())
      };
      if (!operations::is_valid_utf8 (text))
        {
          return std::unexpected (
            utils::Utf8String::from_qstring (
              QObject::tr ("the file is not UTF-8 text")));
        }
      return std::string (text);
    }
  catch (const utils::ZrythmException &e)
    {
      return std::unexpected (e.what_string ());
    }
}

} // namespace zrythm::frontends::scripting
