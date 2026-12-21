// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cassert>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "undo/undo_stack.h"
#include "utils/utf8_string.h"

#include <QFuture>
#include <QUuid>

#include "operations/job.h"
#include "operations/operation.h"
#include "operations/operation_environment.h"
#include "operations/transaction_tracker.h"
#include <fmt/format.h>

namespace zrythm::operations
{

class OperationContext;

/**
 * The part of an operation that runs when the asynchronous work it
 * started has ended: it pushes the commands of the edit the work
 * prepared through the context it takes, and returns the final report
 * of the operation, which is applied or an error.
 */
using OperationCompletion = std::function<OperationReport (OperationContext &)>;

/**
 * Builds the final report of an operation whose asynchronous work ended
 * without an error and changes nothing at its end. The report is
 * applied, with the result of the operation, or an error.
 */
using OperationReportBuilder = std::function<OperationReport ()>;

namespace detail
{
/**
 * Runs @p complete, the completion of the operation @p id, and adds
 * what it did to @p report, the report the operation returned when its
 * work started: its commands, the objects it noted and the revision
 * after it, whether it applied or failed. An empty @p complete leaves
 * the report as it is.
 */
void
complete_job_report (
  OperationEnvironment      &env,
  OperationId                id,
  const OperationCompletion &complete,
  OperationReport           &report);

/**
 * Ends @p report, the report of a job, with @p built, the report a
 * builder made when the work of the job ended without an error, and
 * sets the revision after the job to the current revision of the undo
 * history of @p env. An error of @p built replaces the status, the
 * message and the result of @p report; otherwise its result replaces
 * the result of @p report.
 *
 * @pre @p built is applied or an error.
 */
void
complete_report_with (
  OperationEnvironment &env,
  OperationReport       built,
  OperationReport      &report);
} // namespace detail

/**
 * Per-invocation access to the environment for one operation handler
 * or completion.
 *
 * Handlers never touch the undo stack or the models directly: they push
 * commands, move the history and record affected objects through the
 * context, and build their report from it. The dispatcher merges what
 * the context collected into the report the handler returns, and puts
 * the job of the asynchronous work the handler started on it.
 */
class OperationContext
{
public:
  /**
   * The context of one invocation of the operation @p id, made by @p
   * caller or by a caller the dispatch does not name.
   */
  explicit OperationContext (
    OperationEnvironment   &env,
    OperationId             id,
    std::optional<CallerId> caller = std::nullopt)
      : env_ (&env), id_ (id), caller_ (std::move (caller))
  {
  }

  OperationEnvironment &environment () const { return *env_; }

  /** The caller the dispatch named, or no value when it named none. */
  [[nodiscard]] const std::optional<CallerId> &caller () const
  {
    return caller_;
  }

  /**
   * Pushes an undo command (taking ownership) and records its text for
   * the report.
   *
   * The text is recorded only when the stack accepts the command. A
   * refused push is counted instead; a report with refused pushes
   * becomes an error report.
   *
   * @return True when the stack accepted the command.
   */
  [[nodiscard]] bool push_command (std::unique_ptr<commands::Command> cmd)
  {
    const auto text =
      std::string (utils::Utf8String::from_qstring (cmd->text ()).view ());
    if (env_->undo_stack ().push (std::move (cmd)))
      {
        pending_command_texts_.push_back (std::move (text));
        return true;
      }
    ++failed_push_count_;
    return false;
  }

  /**
   * Moves the undo history one step back and returns the text of the
   * command the step moved.
   *
   * Refuses with InvalidState when there is no step to take or a macro
   * or transaction is open, and with Unavailable when the engine
   * refused to run the step with processing paused. The history is
   * unchanged after a refusal.
   */
  [[nodiscard]] std::expected<std::string, utils::RefusalReason>
  undo_last () const
  {
    return step_in_history (true);
  }

  /** Moves the undo history one step forward; see undo_last(). */
  [[nodiscard]] std::expected<std::string, utils::RefusalReason>
  redo_next () const
  {
    return step_in_history (false);
  }

  /** Records an object changed by this invocation. */
  void note_affected (std::string uuid, std::string kind)
  {
    pending_affected_.push_back (
      ObjectRef{ std::move (uuid), std::move (kind) });
  }

  /**
   * Builds the applied report of a handler that started asynchronous
   * work.
   *
   * The report carries @p result. After the handler returned, the
   * dispatcher registers @p work as a job of the operation and puts
   * the job on the report. An invocation starts at most one job.
   */
  template <typename T>
  [[nodiscard]] OperationReport
  job_started (QFuture<T> work, nlohmann::json result = nullptr)
  {
    start_job (std::move (work));
    return applied (std::move (result));
  }

  /**
   * Builds the applied report of a handler that started asynchronous
   * work which ends with an edit.
   *
   * The report carries @p result while the work runs. When the work
   * ended without an error, @p complete runs on the thread of the
   * session and returns the final report of the operation: the
   * commands it pushed and the objects it noted join the report of the
   * job, and its result replaces @p result. An error report from @p
   * complete fails the job with the message of that report; the
   * commands that ran before the error stay in the report of the job.
   * A work that ends with an error or is canceled fails the job without
   * running @p complete.
   *
   * Work that ended successfully before this call runs @p complete in
   * the call and returns its report: the edit lands in the call and
   * the report carries no job.
   */
  template <typename T>
  [[nodiscard]] OperationReport job_started (
    QFuture<T>          work,
    nlohmann::json      result,
    OperationCompletion complete)
  {
    if (work.isFinished () && !work.isCanceled ())
      {
        // the work ended inside the handler
        return complete (*this);
      }
    start_job (std::move (work), std::move (complete));
    return applied (std::move (result));
  }

  /**
   * Builds the applied report of a handler that started asynchronous
   * work whose end changes nothing in the session.
   *
   * The report carries @p result while the work runs. When the work
   * ended without an error, @p build runs on the thread of the session
   * and returns the final report of the operation: applied, with its
   * result, or an error with its message. A work that ends with an
   * error or is canceled fails the job without running @p build.
   *
   * Work that ended successfully before this call runs @p build in the
   * call and returns its report; the report carries no job.
   */
  template <typename T>
  [[nodiscard]] OperationReport job_started (
    QFuture<T>             work,
    nlohmann::json         result,
    OperationReportBuilder build)
  {
    if (work.isFinished () && !work.isCanceled ())
      {
        // the work ended inside the handler
        return build ();
      }
    start_job (std::move (work), std::move (build));
    return applied (std::move (result));
  }

  /** Builds an applied report with an optional result payload. */
  [[nodiscard]] static OperationReport applied (nlohmann::json result = nullptr)
  {
    OperationReport report;
    report.status = OperationStatus::Applied;
    report.result = std::move (result);
    return report;
  }

  /** Builds a refused report from an operation-local reason string. */
  [[nodiscard]] static OperationReport
  refused (utils::RefusalKind kind, std::string reason)
  {
    OperationReport report;
    report.status = OperationStatus::Refused;
    report.refusal_kind = kind;
    report.message = std::move (reason);
    return report;
  }

  /** Builds a refused report from a domain refusal reason. */
  [[nodiscard]] static OperationReport refused (utils::RefusalReason reason)
  {
    OperationReport report;
    report.status = OperationStatus::Refused;
    report.refusal_kind = reason.kind;
    report.message = reason.text.str ();
    return report;
  }

  /** Builds an error report for an operation that failed or ran only partly. */
  [[nodiscard]] static OperationReport error (std::string message)
  {
    OperationReport report;
    report.status = OperationStatus::Error;
    report.message = std::move (message);
    return report;
  }

  /**
   * Returns why @p uuid may not be the target of an Edit, or no value
   * when it may.
   *
   * The undo history is project-scoped: an object that resolves through
   * the session but not through the project registry is application
   * state, and an object that resolves through neither is not
   * registered. @p alternative is the Control operation to suggest for
   * application state, when one exists.
   */
  [[nodiscard]] std::optional<utils::RefusalReason> edit_target_refusal (
    const QUuid               &id,
    const utils::Utf8String   &label,
    std::optional<OperationId> alternative = std::nullopt) const
  {
    const auto &env = environment ();
    if (env.project_object_registry ().contains (id))
      {
        return std::nullopt;
      }
    auto name = label;
    if (name.empty ())
      {
        name =
          utils::Utf8String::from_qstring (id.toString (QUuid::WithoutBraces));
      }
    std::string hint;
    if (alternative.has_value ())
      {
        hint = fmt::format (", use {}", alternative->to_string ());
      }
    if (env.object_registry ().contains (id))
      {
        return utils::RefusalReason{
          utils::RefusalKind::Unsupported,
          utils::Utf8String::from_utf8_encoded_string (
            fmt::format (
              "'{}' is application state: edits are project-scoped{}",
              name.view (), hint))
        };
      }
    return utils::RefusalReason{
      utils::RefusalKind::NotFound,
      utils::Utf8String::from_utf8_encoded_string (
        fmt::format (
          "'{}' is not registered in this session's registry", name.view ()))
    };
  }

  /** Number of commands the stack refused during this invocation. */
  [[nodiscard]] int failed_push_count () const { return failed_push_count_; }

  /** Whether the asynchronous work of this invocation was registered. */
  [[nodiscard]] bool started_job () const
  {
    return static_cast<bool> (start_job_);
  }

  std::vector<std::string> take_command_texts ()
  {
    return std::move (pending_command_texts_);
  }

  std::vector<ObjectRef> take_affected_objects ()
  {
    return std::move (pending_affected_);
  }

  /**
   * Puts the job of the asynchronous work the handler started on @p
   * report.
   *
   * Registers the work with @p jobs as a job of the operation and sets
   * the job member of @p report. Does nothing when the handler started
   * no asynchronous work.
   *
   * @pre @p report is not refused when the handler started asynchronous
   * work: the work runs, so the report states that it started.
   */
  void attach_started_job (JobTracker &jobs, OperationReport &report) const
  {
    if (start_job_)
      {
        assert (!report.refused ());
        report.job = start_job_ (jobs, report);
      }
  }

private:
  /**
   * Registers the asynchronous work @p work, which @p complete
   * finishes when it ended without an error.
   */
  template <typename T>
  void start_job (QFuture<T> work, OperationCompletion complete = {})
  {
    assert (!start_job_);
    // The id holds string views with static storage duration. The
    // environment owns the job tracker, so the completion never
    // outlives the environment
    const bool ends_with_edit = static_cast<bool> (complete);
    start_job_ =
      [id = id_, env = env_, job_work = std::move (work),
       on_complete = std::move (complete), ends_with_edit] (
        JobTracker &jobs, const OperationReport &started) mutable {
        return jobs.start (
          id, started, job_work,
          [env, id, on_complete] (OperationReport &report) {
            detail::complete_job_report (*env, id, on_complete, report);
          },
          env->transactions ().open_id (), ends_with_edit);
      };
  }

  /**
   * Registers the asynchronous work @p work, whose end changes nothing
   * in the session, and @p build, which makes the final report of the
   * operation when the work ended.
   */
  template <typename T>
  void start_job (QFuture<T> work, OperationReportBuilder build)
  {
    assert (!start_job_);
    start_job_ =
      [id = id_, env = env_, job_work = std::move (work),
       report_builder = std::move (build)] (
        JobTracker &jobs, const OperationReport &started) mutable {
        // The end of this work pushes no command
        constexpr bool ends_with_edit = false;
        return jobs.start (
          id, started, job_work,
          [env, report_builder] (OperationReport &report) {
            detail::complete_report_with (*env, report_builder (), report);
          },
          env->transactions ().open_id (), ends_with_edit);
      };
  }

  /**
   * Moves the undo history one step in the direction @p undoing names
   * and returns the text of the command the step moved.
   */
  [[nodiscard]] std::expected<std::string, utils::RefusalReason>
  step_in_history (bool undoing) const
  {
    auto &stack = env_->undo_stack ();
    if (stack.macroActive ())
      {
        return std::unexpected (
          utils::RefusalReason{
            utils::RefusalKind::InvalidState,
            utils::Utf8String::from_utf8_encoded_string (
              "an undo group is open (a macro, a transaction or a step of "
              "a script)") });
      }
    if (!(undoing ? stack.canUndo () : stack.canRedo ()))
      {
        return std::unexpected (
          utils::RefusalReason{
            utils::RefusalKind::InvalidState,
            utils::Utf8String::from_utf8_encoded_string (
              undoing ? "there is nothing to undo" : "there is nothing to redo") });
      }
    // the command the step moves sits next to the history index
    const auto text = utils::Utf8String::from_qstring (
      stack.text (undoing ? stack.index () - 1 : stack.index ()));
    const bool ran = undoing ? stack.undo () : stack.redo ();
    if (!ran)
      {
        return std::unexpected (
          utils::RefusalReason{
            utils::RefusalKind::Unavailable,
            utils::Utf8String::from_utf8_encoded_string (
              fmt::format (
                "the engine refused to run the {} with processing paused; "
                "the history is unchanged",
                undoing ? "undo" : "redo")) });
      }
    return std::string (text.view ());
  }

  OperationEnvironment *   env_;
  OperationId              id_;
  std::optional<CallerId>  caller_;
  std::vector<std::string> pending_command_texts_;
  std::vector<ObjectRef>   pending_affected_;
  int                      failed_push_count_ = 0;
  /**
   * Registers the asynchronous work the handler started; empty when it
   * started none.
   */
  std::function<Job (JobTracker &, const OperationReport &)> start_job_;
};

namespace detail
{

/**
 * Fills @p report with what @p ctx did to the history, and turns a
 * push the stack refused into an error report. @p revision_before is
 * the project revision before the invocation @p ctx belongs to.
 */
[[nodiscard]] inline OperationReport
finalize_report (
  OperationContext     &ctx,
  OperationEnvironment &env,
  std::uint64_t         revision_before,
  OperationReport       report)
{
  report.command_texts = ctx.take_command_texts ();
  report.affected_objects = ctx.take_affected_objects ();
  report.revision_before = revision_before;
  report.revision_after = env.undo_stack ().revision ();
  // a refusal promises the project is unchanged, so a handler that
  // pushed a command and then refused is a bug
  assert (
    report.status != OperationStatus::Refused
    || report.revision_after == report.revision_before);
  // a push the stack refused never ran, so an applied report would
  // claim changes that did not happen
  if (report.status == OperationStatus::Applied && ctx.failed_push_count () > 0)
    {
      report.status = OperationStatus::Error;
      report.message = fmt::format (
        "the undo stack refused {} of the pushed commands; those "
        "commands were not applied, and command_texts lists the ones "
        "that ran",
        ctx.failed_push_count ());
      report.result = nullptr;
      // nothing ran, so no object changed
      if (report.command_texts.empty ())
        {
          report.affected_objects.clear ();
        }
    }
  return report;
}

inline void
complete_job_report (
  OperationEnvironment      &env,
  OperationId                id,
  const OperationCompletion &complete,
  OperationReport           &report)
{
  if (!complete)
    {
      return;
    }
  OperationContext ctx (env, id);
  const auto       revision_before = env.undo_stack ().revision ();
  auto final = finalize_report (ctx, env, revision_before, complete (ctx));
  // a completion completes its operation: it starts no work and never
  // refuses
  assert (!ctx.started_job ());
  assert (!final.refused ());
  // what ran before the completion failed stays in the report
  report.command_texts.append_range (std::move (final.command_texts));
  report.affected_objects.append_range (std::move (final.affected_objects));
  report.revision_after = final.revision_after;
  if (final.failed ())
    {
      report.status = OperationStatus::Error;
      report.message = std::move (final.message);
      report.result = nullptr;
      return;
    }
  report.result = std::move (final.result);
}

inline void
complete_report_with (
  OperationEnvironment &env,
  OperationReport       built,
  OperationReport      &report)
{
  // a builder completes its operation: it never refuses
  assert (!built.refused ());
  report.revision_after = env.undo_stack ().revision ();
  if (built.failed ())
    {
      report.status = OperationStatus::Error;
      report.message = std::move (built.message);
      report.result = nullptr;
      return;
    }
  report.result = std::move (built.result);
}

} // namespace detail

} // namespace zrythm::operations
