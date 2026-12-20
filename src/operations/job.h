// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

#include "utils/qfuture_outcome.h"
#include "utils/utf8_string.h"

#include <QFuture>
#include <QFutureWatcher>
#include <QObject>
#include <QString>

#include "operations/operation.h"

namespace zrythm::operations
{

/** A job of the tracker, with the number of its start. */
struct JobEntry
{
  /**
   * The number of the start of the job: the first job of a tracker
   * has the number 1 and each next job counts up.
   */
  std::uint64_t ordinal{};
  Job           job;
};

/**
 * The jobs of one session: the asynchronous work its operations
 * started.
 *
 * A job is registered with the report its operation returned, and the
 * tracker follows the future of the work. When the future ends, the
 * job gets its end state and jobChanged is emitted.
 *
 * The tracker keeps the running jobs and the last ended_jobs_limit
 * ended jobs. A job it dropped is not found.
 *
 * The tracker is not synchronized: start(), report_of(), find() and
 * revision() are used on one thread.
 */
class JobTracker : public QObject
{
  Q_OBJECT

public:
  /** The number of ended jobs the tracker keeps. */
  static constexpr std::size_t ended_jobs_limit = 100;

  explicit JobTracker (QObject * parent = nullptr) : QObject (parent) { }

  /**
   * Registers the asynchronous work of @p work as a job of the
   * operation @p kind, and follows it. When the work ends without an
   * error, @p complete adds to the report of the job what the operation
   * did after its work ended.
   *
   * @param kind The id of the operation that started the work.
   * @param started The report the operation returned.
   * @param work The future of the asynchronous work.
   * @param complete Completes the report of the job, or an empty
   * function to leave the report as it is. It runs on the thread of
   * the tracker before the job gets its end state. An error report it
   * leaves behind makes the job fail with the message of that report.
   * It does not run when the group of @p transaction_id is reverted
   * before the work ends; the job then fails with a message that says
   * so (see drop_completions_of()).
   * @param transaction_id The id of the group of the undo history that
   * was open when the job started, or empty when none was open; see
   * is_running_an_edit_of().
   * @param ends_with_edit Whether @p complete pushes commands onto the
   * undo stack. No value means true when @p complete is set. Pass
   * false for a completion that changes nothing; see
   * is_running_an_edit().
   * @return The job, with its new id and the state Running.
   *
   * jobChanged is emitted with the id of the job in the call and once
   * more when the work ends. The emissions also happen for a future
   * that ended before the call: the first in the call and the second
   * on a later turn of the event loop.
   */
  template <typename T>
  Job start (
    OperationId                             kind,
    OperationReport                         started,
    QFuture<T>                              work,
    std::function<void (OperationReport &)> complete = {},
    std::string_view                        transaction_id = {},
    std::optional<bool>                     ends_with_edit = std::nullopt)
  {
    Job job;
    job.id = new_job_id ();
    job.kind = kind.to_string ();
    entries_.push_back (
      Entry{
        .ordinal = next_ordinal_++,
        .job = job,
        .started = std::move (started),
        .ends_with_edit = ends_with_edit.value_or (static_cast<bool> (complete)),
        .transaction_id = std::string (transaction_id) });
    watch (job.id, std::move (work), std::move (complete));
    ++revision_;
    Q_EMIT jobChanged (
      utils::Utf8String::from_utf8_encoded_string (job.id).to_qstring ());
    return job;
  }

  /**
   * The report the operation of the job with the id @p id returned, as
   * it is now, or no value when the tracker holds no job with the id.
   *
   * While the job runs and after it succeeded, the report is the one
   * the operation returned, with the job in its current state. A job
   * that failed gives an error report with the error as the message.
   * A job that was canceled gives an error report that says so. An
   * error report has no result.
   */
  [[nodiscard]] std::optional<OperationReport>
  report_of (std::string_view id) const;

  /** The job with the id @p id, or no value when the tracker holds no
   * job with it. */
  [[nodiscard]] std::optional<Job> find (std::string_view id) const;

  /** The jobs in start order, each with the number of its start. */
  [[nodiscard]] auto jobs () const
  {
    return entries_ | std::views::transform ([] (const Entry &entry) {
             return JobEntry{ .ordinal = entry.ordinal, .job = entry.job };
           });
  }

  /** The number of jobs the tracker holds. */
  [[nodiscard]] std::size_t job_count () const { return entries_.size (); }

  /** Whether a job of the operation @p kind runs. */
  [[nodiscard]] bool is_running (const OperationId &kind) const
  {
    return std::ranges::any_of (entries_, [&kind] (const Entry &entry) {
      return entry.job.kind == kind.to_string () && !entry.job.ended ();
    });
  }

  /**
   * Whether asynchronous work that ends with an edit runs: a job
   * whose completion pushes commands.
   */
  [[nodiscard]] bool is_running_an_edit () const
  {
    return std::ranges::any_of (entries_, [] (const Entry &entry) {
      return entry.ends_with_edit && !entry.job.ended ();
    });
  }

  /**
   * Whether asynchronous work that ends with an edit runs and started
   * while the group of the undo history with the id @p
   * transaction_id was open.
   */
  [[nodiscard]] bool
  is_running_an_edit_of (std::string_view transaction_id) const
  {
    return std::ranges::any_of (entries_, [&transaction_id] (const Entry &entry) {
      return entry.ends_with_edit && !entry.job.ended ()
             && entry.transaction_id == transaction_id;
    });
  }

  /**
   * Drops the completions of the running jobs that end with an edit
   * and started while the group of the undo history with the id @p
   * transaction_id was open: the group was reverted, and their
   * commands must not land after the revert. Each of these jobs fails
   * with a message that says so when its work ends, and it no longer
   * counts as work that ends with an edit.
   */
  void drop_completions_of (std::string_view transaction_id);

  /**
   * The revision of the jobs: the number of changes to them. Each
   * start and each end of a job advances it.
   */
  [[nodiscard]] std::uint64_t revision () const { return revision_; }

Q_SIGNALS:
  /** The job with the id @p id started or ended. */
  void jobChanged (const QString &id);

private:
  /** A job with the report of the operation that started it. */
  struct Entry
  {
    std::uint64_t   ordinal{};
    Job             job;
    OperationReport started;
    /** Whether the job ends with an edit: its completion pushes
     * commands. */
    bool ends_with_edit{};
    /** The id of the group of the undo history that was open when the
     * job started; empty when none was open. */
    std::string transaction_id;
    /** The group the job started in was reverted: the completion of
     * the job does not run. */
    bool completion_dropped{};
  };

  /**
   * Ends the job with the id @p id the way @p outcome states and
   * reports the change. @p complete runs first when @p outcome is a
   * success and @p complete is set (see start()).
   */
  void end_job (
    const std::string                             &id,
    const utils::FutureOutcome                    &outcome,
    const std::function<void (OperationReport &)> &complete);

  /** Drops the oldest ended jobs until ended_jobs_limit remain. */
  void drop_ended_jobs_over_the_limit ();

  /** A new id for a job: a UUID, without braces. */
  [[nodiscard]] static std::string new_job_id ();

  /** The entry of the job with the id @p id, or null. */
  [[nodiscard]] Entry *       entry_of (std::string_view id);
  [[nodiscard]] const Entry * entry_of (std::string_view id) const;

  /**
   * Calls end_job() with the outcome of @p work when @p work ends.
   *
   * @param id The id of the job.
   * @param work The future of the job.
   * @param complete Completes the report of the job, or an empty
   * function.
   */
  template <typename T>
  void watch (
    std::string                             id,
    QFuture<T>                              work,
    std::function<void (OperationReport &)> complete)
  {
    // The watcher lives until the work ends, also when the work fails
    // or is canceled.
    auto * watcher = new QFutureWatcher<T> (this);
    QObject::connect (
      watcher, &QFutureWatcherBase::finished, this,
      [this, watcher, job_id = std::move (id), work,
       on_complete = std::move (complete)] () mutable {
        watcher->deleteLater ();
        end_job (job_id, utils::future_outcome (work), on_complete);
      });
    watcher->setFuture (std::move (work));
  }

  /** The jobs in start order. */
  std::deque<Entry> entries_;

  /** The number of the start of the next job. */
  std::uint64_t next_ordinal_{ 1 };

  /** The number of ended jobs in entries_. */
  std::size_t ended_jobs_{};

  /** The number of changes to the jobs. */
  std::uint64_t revision_{};
};

/**
 * @brief Calls @p callback with the report of the job @p job_id of @p
 * jobs when the job ends, and in the call when it ended already.
 *
 * Call this on the thread of @p jobs. @p context must live on that
 * thread, and @p callback runs there, once. The connection that waits
 * for the end ends after the call and with the life of @p context.
 *
 * @param jobs The tracker that holds the job.
 * @param job_id The id of the job.
 * @param context The object whose end ends the wait.
 * @param callback Receives the report of the job as it is when it ended.
 */
void
call_when_job_ends (
  JobTracker                                         &jobs,
  std::string                                         job_id,
  QObject                                            &context,
  std::function<void (const OperationReport &report)> callback);

} // namespace zrythm::operations
