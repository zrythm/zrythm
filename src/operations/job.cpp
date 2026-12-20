// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <memory>
#include <ranges>
#include <utility>

#include "utils/format_qt.h"

#include "utils/utf8_string.h"

#include <QMetaObject>
#include <QObject>
#include <QThread>
#include <QUuid>

#include "operations/job.h"
#include <fmt/format.h>

namespace zrythm::operations
{

std::optional<OperationReport>
JobTracker::report_of (std::string_view id) const
{
  const auto * entry = entry_of (id);
  if (entry == nullptr)
    {
      return std::nullopt;
    }
  auto report = entry->started;
  report.job = entry->job;
  switch (entry->job.state)
    {
    case JobState::Running:
    case JobState::Succeeded:
      break;
    case JobState::Failed:
      report.status = OperationStatus::Error;
      report.message = entry->job.error;
      break;
    case JobState::Canceled:
      report.status = OperationStatus::Error;
      report.message = "the job was canceled";
      break;
    }
  // an error report has no result
  if (report.failed ())
    {
      report.result = nullptr;
    }
  return report;
}

std::optional<Job>
JobTracker::find (std::string_view id) const
{
  const auto * entry = entry_of (id);
  if (entry == nullptr)
    {
      return std::nullopt;
    }
  return entry->job;
}

void
JobTracker::end_job (
  const std::string                             &id,
  const utils::FutureOutcome                    &outcome,
  const std::function<void (OperationReport &)> &complete)
{
  auto * entry = entry_of (id);
  // a job ends once, and the tracker holds it until then
  assert (entry != nullptr);
  switch (outcome.end)
    {
    case utils::FutureEnd::Succeeded:
      if (entry->completion_dropped)
        {
          // The group the job started in was reverted: its completion
          // would push commands after the revert
          entry->job.state = JobState::Failed;
          entry->job.error = fmt::format (
            "the undo group '{}' the job started in was reverted, so its "
            "changes were dropped",
            entry->transaction_id);
          break;
        }
      if (complete)
        {
          complete (entry->started);
        }
      if (complete && entry->started.failed ())
        {
          entry->job.state = JobState::Failed;
          entry->job.error = entry->started.message;
        }
      else
        {
          entry->job.state = JobState::Succeeded;
        }
      break;
    case utils::FutureEnd::Failed:
      entry->job.state = JobState::Failed;
      entry->job.error = utils::Utf8String::from_qstring (outcome.error).str ();
      break;
    case utils::FutureEnd::Canceled:
      entry->job.state = JobState::Canceled;
      break;
    }
  ++ended_jobs_;
  drop_ended_jobs_over_the_limit ();
  ++revision_;
  Q_EMIT jobChanged (
    utils::Utf8String::from_utf8_encoded_string (id).to_qstring ());
}

void
JobTracker::drop_completions_of (std::string_view transaction_id)
{
  std::ranges::for_each (
    entries_ | std::views::filter ([&transaction_id] (const Entry &entry) {
      return entry.ends_with_edit && !entry.job.ended ()
             && entry.transaction_id == transaction_id;
    }),
    [] (Entry &entry) {
      entry.completion_dropped = true;
      entry.ends_with_edit = false;
    });
}

void
JobTracker::drop_ended_jobs_over_the_limit ()
{
  while (ended_jobs_ > ended_jobs_limit)
    {
      const auto oldest_ended = std::ranges::find_if (
        entries_, [] (const Entry &entry) { return entry.job.ended (); });
      assert (oldest_ended != entries_.end ());
      entries_.erase (oldest_ended);
      --ended_jobs_;
    }
}

std::string
JobTracker::new_job_id ()
{
  return fmt::format ("{}", QUuid::createUuid ());
}

const JobTracker::Entry *
JobTracker::entry_of (std::string_view id) const
{
  const auto entry = std::ranges::find_if (
    entries_, [id] (const Entry &candidate) { return candidate.job.id == id; });
  return entry == entries_.end () ? nullptr : &*entry;
}

JobTracker::Entry *
JobTracker::entry_of (std::string_view id)
{
  return const_cast<Entry *> (std::as_const (*this).entry_of (id));
}

void
call_when_job_ends (
  JobTracker                                         &jobs,
  std::string                                         job_id,
  QObject                                            &context,
  std::function<void (const OperationReport &report)> callback)
{
  assert (QThread::currentThread () == jobs.thread ());
  assert (context.thread () == jobs.thread ());
  const auto ended_report = jobs.report_of (job_id);
  if (ended_report.has_value () && ended_report->job->ended ())
    {
      callback (*ended_report);
      return;
    }

  // The lambda holds the handle of its own connection and disconnects
  // itself when it called the callback. The tracker is the sender of the
  // connection, so the connection ends with the tracker
  const auto connection = std::make_shared<QMetaObject::Connection> ();
  *connection = QObject::connect (
    &jobs, &JobTracker::jobChanged, &context,
    [&jobs, ended_job_id = std::move (job_id), on_ended = std::move (callback),
     connection] (const QString &id) {
      if (utils::Utf8String::from_qstring (id).view () != ended_job_id)
        {
          return;
        }
      const auto report = jobs.report_of (ended_job_id);
      if (!report.has_value () || !report->job->ended ())
        {
          return;
        }
      QObject::disconnect (*connection);
      on_ended (*report);
    });
}

} // namespace zrythm::operations
