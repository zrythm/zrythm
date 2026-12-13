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
#include <fmt/format.h>

namespace zrythm::operations
{

/**
 * Per-invocation access to the environment for one operation handler.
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
  explicit OperationContext (OperationEnvironment &env, OperationId id)
      : env_ (&env), id_ (id)
  {
  }

  OperationEnvironment &environment () const { return *env_; }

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
    assert (!start_job_);
    // the id holds string views with static storage duration
    start_job_ =
      [id = id_, job_work = std::move (work)] (
        JobTracker &jobs, const OperationReport &started) {
        return jobs.start (id, started, job_work);
      };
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
              "an undo macro or transaction is open") });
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
  std::vector<std::string> pending_command_texts_;
  std::vector<ObjectRef>   pending_affected_;
  int                      failed_push_count_ = 0;
  /**
   * Registers the asynchronous work the handler started; empty when it
   * started none.
   */
  std::function<Job (JobTracker &, const OperationReport &)> start_job_;
};

} // namespace zrythm::operations
