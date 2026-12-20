// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cstdint>
#include <ranges>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "utils/utf8_string.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QFuture>
#include <QPromise>
#include <QString>
#include <QTest>
#include <QUuid>

#include "helpers/job_helpers.h"
#include "helpers/qt_helpers.h"
#include "helpers/scoped_qcoreapplication.h"

#include "operations/job.h"
#include "operations/operation.h"
#include "operations/operation_report_json.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

/**
 * A job tracker under test, and the id of each job whose change the
 * tracker reported.
 */
class JobTrackerTest
    : public ::testing::Test,
      public test_helpers::ScopedQCoreApplication
{
protected:
  /** The report an operation that started asynchronous work returns. */
  static OperationReport started_report ()
  {
    OperationReport report;
    report.status = OperationStatus::Applied;
    report.result = {
      { "path", "/projects/saved" }
    };
    report.command_texts = { "Bounce Track" };
    report.revision_before = 3;
    report.revision_after = 4;
    return report;
  }

  void SetUp () override
  {
    QObject::connect (
      &tracker_, &JobTracker::jobChanged, &tracker_, [this] (const QString &id) {
        changed_ids_.push_back (utils::Utf8String::from_qstring (id).str ());
      });
  }

  /** Starts a job of the work of @p work. */
  Job start (QFuture<QString> work)
  {
    return tracker_.start (
      OperationId{ "project", "save" }, started_report (), std::move (work));
  }

  /** A future that runs until the test ends @p promise. */
  static QFuture<QString> running_work (QPromise<QString> &promise)
  {
    promise.start ();
    return promise.future ();
  }

  /** Ends @p promise the way work that succeeded ends. */
  static void succeed (QPromise<QString> &promise)
  {
    promise.addResult (QStringLiteral ("/projects/saved"));
    promise.finish ();
  }

  /** Ends @p promise the way work that failed with @p error ends. */
  static void fail (QPromise<QString> &promise, const char * error)
  {
    promise.setException (std::make_exception_ptr (std::runtime_error (error)));
    promise.finish ();
  }

  /** Ends @p promise the way work that was canceled ends. */
  static void cancel (QPromise<QString> &promise)
  {
    promise.future ().cancel ();
    promise.finish ();
  }

  JobTracker tracker_;
  /** The id of each job the tracker reported a change of, in order. */
  std::vector<std::string> changed_ids_;
};

// A job starts running with a UUID, the kind of its operation and the
// report its operation returned; its start is reported
TEST_F (JobTrackerTest, JobStartsRunningWithTheReportOfItsOperation)
{
  QPromise<QString> promise;
  const auto        job = start (running_work (promise));

  EXPECT_EQ (job.state, JobState::Running);
  EXPECT_FALSE (job.ended ());
  EXPECT_EQ (job.kind, "project.save");
  // the id is a UUID written without braces
  const auto uuid =
    QUuid (utils::Utf8String::from_utf8_encoded_string (job.id).to_qstring ());
  ASSERT_FALSE (uuid.isNull ());
  EXPECT_EQ (
    std::string (
      utils::Utf8String::from_qstring (uuid.toString (QUuid::WithoutBraces))
        .view ()),
    job.id);

  const auto found = tracker_.find (job.id);
  ASSERT_TRUE (found.has_value ());
  EXPECT_EQ (found->state, JobState::Running);

  const auto report = tracker_.report_of (job.id);
  ASSERT_TRUE (report.has_value ());
  EXPECT_TRUE (report->applied ());
  EXPECT_EQ (report->command_texts, started_report ().command_texts);
  EXPECT_EQ (report->revision_before, 3);
  EXPECT_EQ (report->revision_after, 4);
  EXPECT_EQ (report_to_json (*report).at ("job"), job_to_json (*found));
  EXPECT_EQ (tracker_.job_count (), 1u);
  EXPECT_EQ (changed_ids_, std::vector<std::string>{ job.id });
  // the start of the job is the first change to the jobs
  EXPECT_EQ (tracker_.revision (), 1u);
}

// A job whose work succeeded ends succeeded, its report stays the one
// its operation returned, and the end is reported after the start
TEST_F (JobTrackerTest, JobEndsSucceededWhenItsWorkSucceeds)
{
  QPromise<QString> promise;
  const auto        job = start (running_work (promise));

  succeed (promise);
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, job.id));

  const auto found = tracker_.find (job.id);
  ASSERT_TRUE (found.has_value ());
  EXPECT_EQ (found->state, JobState::Succeeded);
  EXPECT_TRUE (found->error.empty ());
  EXPECT_EQ (changed_ids_, (std::vector<std::string>{ job.id, job.id }));

  const auto report = tracker_.report_of (job.id);
  ASSERT_TRUE (report.has_value ());
  EXPECT_TRUE (report->applied ());
  EXPECT_TRUE (report->message.empty ());
  EXPECT_EQ (report->command_texts, started_report ().command_texts);
  EXPECT_EQ (report->result.at ("path").get<std::string> (), "/projects/saved");
  const auto json = report_to_json (*report);
  EXPECT_EQ (json.at ("status"), "applied");
  EXPECT_EQ (json.at ("job").at ("state"), "succeeded");
  EXPECT_FALSE (json.at ("job").contains ("error"));
  // the end of the job is the second change to the jobs
  EXPECT_EQ (tracker_.revision (), 2u);
}

// A job whose work failed ends failed with the error, and its report
// is an error report with the error as the message and no result
TEST_F (JobTrackerTest, JobEndsFailedWithTheErrorWhenItsWorkFails)
{
  QPromise<QString> promise;
  const auto        job = start (running_work (promise));

  fail (promise, "No space left on device");
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, job.id));

  const auto found = tracker_.find (job.id);
  ASSERT_TRUE (found.has_value ());
  EXPECT_EQ (found->state, JobState::Failed);
  EXPECT_EQ (found->error, "No space left on device");
  EXPECT_EQ (changed_ids_, (std::vector<std::string>{ job.id, job.id }));

  const auto report = tracker_.report_of (job.id);
  ASSERT_TRUE (report.has_value ());
  EXPECT_TRUE (report->failed ());
  EXPECT_EQ (report->message, "No space left on device");
  EXPECT_TRUE (report->result.is_null ());
  const auto json = report_to_json (*report);
  EXPECT_EQ (json.at ("status"), "error");
  EXPECT_EQ (json.at ("message"), "No space left on device");
  EXPECT_EQ (json.at ("job").at ("error"), "No space left on device");
}

// A job whose work was canceled ends canceled, and its report is an
// error report that says so and has no result
TEST_F (JobTrackerTest, JobEndsCanceledWhenItsWorkIsCanceled)
{
  QPromise<QString> promise;
  const auto        job = start (running_work (promise));

  cancel (promise);
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, job.id));

  const auto found = tracker_.find (job.id);
  ASSERT_TRUE (found.has_value ());
  EXPECT_EQ (found->state, JobState::Canceled);
  EXPECT_TRUE (found->error.empty ());

  const auto report = tracker_.report_of (job.id);
  ASSERT_TRUE (report.has_value ());
  EXPECT_TRUE (report->failed ());
  EXPECT_EQ (report->message, "the job was canceled");
  EXPECT_TRUE (report->result.is_null ());
  EXPECT_FALSE (job_to_json (*found).contains ("error"));
}

// A job whose completion adds to its report ends succeeded, and the
// report of the job carries what the completion added; while the work
// runs the report is the one the operation returned
TEST_F (JobTrackerTest, JobWhoseCompletionAddsToItsReportEndsSucceeded)
{
  QPromise<QString> promise;
  const auto        job = tracker_.start (
    OperationId{ "plugin", "add" }, started_report (), running_work (promise),
    [] (OperationReport &report) {
      report.command_texts.push_back ("Add Plugin");
      report.result = {
        { "plugin", "7c0d3f4e" }
      };
      report.affected_objects.push_back (
        ObjectRef{ .uuid = "7c0d3f4e", .kind = "plugin" });
      report.revision_after = 8;
    });
  const auto running = tracker_.report_of (job.id);
  ASSERT_TRUE (running.has_value ());
  EXPECT_EQ (running->command_texts, started_report ().command_texts);
  EXPECT_EQ (running->result, started_report ().result);
  EXPECT_EQ (running->revision_after, 4);
  EXPECT_TRUE (running->affected_objects.empty ());

  succeed (promise);
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, job.id));

  const auto found = tracker_.find (job.id);
  ASSERT_TRUE (found.has_value ());
  EXPECT_EQ (found->state, JobState::Succeeded);
  EXPECT_TRUE (found->error.empty ());
  EXPECT_EQ (changed_ids_, (std::vector<std::string>{ job.id, job.id }));
  const auto report = tracker_.report_of (job.id);
  ASSERT_TRUE (report.has_value ());
  EXPECT_TRUE (report->applied ());
  EXPECT_TRUE (report->message.empty ());
  EXPECT_EQ (
    report->command_texts,
    (std::vector<std::string>{ "Bounce Track", "Add Plugin" }));
  EXPECT_EQ (report->result.at ("plugin"), "7c0d3f4e");
  EXPECT_EQ (report->revision_after, 8);
  ASSERT_EQ (report->affected_objects.size (), 1u);
  EXPECT_EQ (report->affected_objects.front ().uuid, "7c0d3f4e");
  EXPECT_EQ (report->affected_objects.front ().kind, "plugin");
  EXPECT_EQ (report_to_json (*report).at ("job").at ("state"), "succeeded");
}

// A job whose completion leaves an error report ends failed with the
// message of that report, and the report of the job is the error
// report
TEST_F (JobTrackerTest, JobWhoseCompletionReportsAnErrorEndsFailed)
{
  QPromise<QString> promise;
  const auto        job = tracker_.start (
    OperationId{ "plugin", "add" }, started_report (), running_work (promise),
    [] (OperationReport &report) {
      report.status = OperationStatus::Error;
      report.message = "the plugin failed to instantiate: no such module";
    });

  succeed (promise);
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, job.id));

  const auto found = tracker_.find (job.id);
  ASSERT_TRUE (found.has_value ());
  EXPECT_EQ (found->state, JobState::Failed);
  EXPECT_EQ (found->error, "the plugin failed to instantiate: no such module");
  const auto report = tracker_.report_of (job.id);
  ASSERT_TRUE (report.has_value ());
  EXPECT_TRUE (report->failed ());
  EXPECT_EQ (
    report->message, "the plugin failed to instantiate: no such module");
  const auto json = report_to_json (*report);
  EXPECT_EQ (json.at ("status"), "error");
  EXPECT_EQ (
    json.at ("job").at ("error"),
    "the plugin failed to instantiate: no such module");
}

// The completion does not run when the work fails; the job ends with
// the error of the work
TEST_F (JobTrackerTest, CompletionDoesNotRunWhenTheWorkFails)
{
  QPromise<QString> promise;
  auto              completion_ran = false;
  const auto        job = tracker_.start (
    OperationId{ "plugin", "add" }, started_report (), running_work (promise),
    [&completion_ran] (OperationReport &) { completion_ran = true; });

  fail (promise, "the plugin format reported an error");
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, job.id));

  EXPECT_FALSE (completion_ran);
  EXPECT_EQ (tracker_.find (job.id)->state, JobState::Failed);
  EXPECT_EQ (
    tracker_.report_of (job.id)->message, "the plugin format reported an error");
}

// The completion does not run when the work is canceled
TEST_F (JobTrackerTest, CompletionDoesNotRunWhenTheWorkIsCanceled)
{
  QPromise<QString> promise;
  auto              completion_ran = false;
  const auto        job = tracker_.start (
    OperationId{ "plugin", "add" }, started_report (), running_work (promise),
    [&completion_ran] (OperationReport &) { completion_ran = true; });

  cancel (promise);
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, job.id));

  EXPECT_FALSE (completion_ran);
  EXPECT_EQ (tracker_.find (job.id)->state, JobState::Canceled);
}

// A job whose work ended before the job started runs its completion
// when the job ends, on a later turn of the event loop
TEST_F (JobTrackerTest, JobWhoseWorkEndedBeforeTheStartRunsItsCompletionAtItsEnd)
{
  auto       completion_ran = false;
  const auto job = tracker_.start (
    OperationId{ "plugin", "add" }, started_report (),
    QtFuture::makeReadyValueFuture (QString ()),
    [&completion_ran] (OperationReport &report) {
      completion_ran = true;
      report.command_texts.clear ();
    });
  EXPECT_FALSE (completion_ran);
  EXPECT_EQ (
    tracker_.report_of (job.id)->command_texts, started_report ().command_texts);

  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, job.id));

  EXPECT_TRUE (completion_ran);
  EXPECT_EQ (tracker_.find (job.id)->state, JobState::Succeeded);
  EXPECT_TRUE (tracker_.report_of (job.id)->command_texts.empty ());
}

// A job whose work ended before the job started starts running, with
// the start reported in the call, and ends on a later turn of the
// event loop
TEST_F (JobTrackerTest, JobWhoseWorkEndedBeforeTheStartEndsAfterTheStartReport)
{
  const auto job = start (QtFuture::makeReadyValueFuture (QString ()));

  EXPECT_EQ (job.state, JobState::Running);
  EXPECT_EQ (changed_ids_, std::vector<std::string>{ job.id });

  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, job.id));

  const auto found = tracker_.find (job.id);
  ASSERT_TRUE (found.has_value ());
  EXPECT_EQ (found->state, JobState::Succeeded);
  EXPECT_EQ (changed_ids_, (std::vector<std::string>{ job.id, job.id }));
}

// A job follows work of any future type, also work with no result
TEST_F (JobTrackerTest, JobFollowsWorkWithNoResult)
{
  const auto job = tracker_.start (
    OperationId{ "track", "bounce" }, started_report (),
    QtFuture::makeReadyVoidFuture ());
  EXPECT_EQ (job.kind, "track.bounce");

  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, job.id));

  EXPECT_EQ (tracker_.find (job.id)->state, JobState::Succeeded);
}

// A job whose completion pushes commands is work that ends with an
// edit: while it runs, the tracker reports the edit for the group of
// the undo history that was open when the job started. A job without
// a completion and a job whose completion changes nothing are no such
// work, and an ended job is none.
TEST_F (JobTrackerTest, JobThatEndsWithAnEditCountsForItsGroupWhileItRuns)
{
  QPromise<QString> plain_promise;
  const auto        plain = start (running_work (plain_promise));
  QPromise<QString> result_promise;
  const auto        result_only = tracker_.start (
    OperationId{ "app", "run_script" }, started_report (),
    running_work (result_promise),
    [] (OperationReport &report) {
      report.result = {
        { "value", 1 }
      };
    },
    "group-1", false);
  EXPECT_FALSE (tracker_.is_running_an_edit ());
  EXPECT_FALSE (tracker_.is_running_an_edit_of ("group-1"));

  // A job with a completion is work that ends with an edit.
  QPromise<QString> edit_promise;
  const auto        edit = tracker_.start (
    OperationId{ "plugin", "add" }, started_report (),
    running_work (edit_promise),
    [] (OperationReport &report) {
      report.command_texts.push_back ("Add Plugin");
    },
    "group-1");
  EXPECT_TRUE (tracker_.is_running_an_edit ());
  EXPECT_TRUE (tracker_.is_running_an_edit_of ("group-1"));
  EXPECT_FALSE (tracker_.is_running_an_edit_of ("group-2"));
  EXPECT_FALSE (tracker_.is_running_an_edit_of (""));

  succeed (edit_promise);
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, edit.id));
  EXPECT_FALSE (tracker_.is_running_an_edit ());
  EXPECT_FALSE (tracker_.is_running_an_edit_of ("group-1"));

  // A job that started while no group was open counts for no group.
  QPromise<QString> outside_promise;
  const auto        outside = tracker_.start (
    OperationId{ "plugin", "add" }, started_report (),
    running_work (outside_promise), [] (OperationReport &) { });
  EXPECT_TRUE (tracker_.is_running_an_edit ());
  EXPECT_TRUE (tracker_.is_running_an_edit_of (""));
  EXPECT_FALSE (tracker_.is_running_an_edit_of ("group-1"));

  succeed (outside_promise);
  succeed (plain_promise);
  succeed (result_promise);
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, outside.id));
  EXPECT_FALSE (tracker_.is_running_an_edit ());
}

// For an id the tracker does not hold, find and report_of give no
// value
TEST_F (JobTrackerTest, FindAndReportOfGiveNoJobForAnUnknownId)
{
  EXPECT_FALSE (
    tracker_.find ("00000000-0000-0000-0000-000000000000").has_value ());
  EXPECT_FALSE (
    tracker_.report_of ("00000000-0000-0000-0000-000000000000").has_value ());
  EXPECT_EQ (tracker_.job_count (), 0u);
}

// The jobs are listed in start order, each with the number of its
// start
TEST_F (JobTrackerTest, JobsAreListedInStartOrderWithTheirStartNumbers)
{
  QPromise<QString> promise;
  const auto        work = running_work (promise);
  const auto        first = start (work);
  const auto        second = start (work);
  const auto        third = start (work);

  EXPECT_EQ (tracker_.job_count (), 3u);
  auto ids = std::vector<std::string>{};
  auto ordinals = std::vector<std::uint64_t>{};
  for (const auto &entry : tracker_.jobs ())
    {
      ids.push_back (entry.job.id);
      ordinals.push_back (entry.ordinal);
    }
  EXPECT_EQ (ids, (std::vector<std::string>{ first.id, second.id, third.id }));
  EXPECT_EQ (ordinals, (std::vector<std::uint64_t>{ 1, 2, 3 }));

  succeed (promise);
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, third.id));
}

// The revision of the jobs advances with each start and with each end
// of a job
TEST_F (JobTrackerTest, RevisionAdvancesWithEachStartAndEachEnd)
{
  EXPECT_EQ (tracker_.revision (), 0u);
  QPromise<QString> promise;
  const auto        first = start (running_work (promise));
  EXPECT_EQ (tracker_.revision (), 1u);
  const auto second = start (running_work (promise));
  EXPECT_EQ (tracker_.revision (), 2u);

  succeed (promise);
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, first.id));
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, second.id));
  EXPECT_EQ (tracker_.revision (), 4u);
}

// The tracker keeps the running jobs and the last hundred ended jobs:
// when the hundred-and-first job ends, the oldest ended job is gone
TEST_F (JobTrackerTest, TrackerKeepsTheRunningJobsAndTheLastHundredEndedJobs)
{
  constexpr auto ended = JobTracker::ended_jobs_limit;
  auto           jobs = std::vector<Job>{};
  for (const auto _ : std::views::iota (0uz, ended + 1))
    {
      jobs.push_back (start (QtFuture::makeReadyValueFuture (QString ())));
    }
  ASSERT_TRUE (
    QTest::qWaitFor (
      [this, &jobs] {
        return std::ranges::all_of (jobs, [this] (const Job &job) {
          const auto found = tracker_.find (job.id);
          // a dropped job ended before the tracker dropped it
          return !found.has_value () || found->ended ();
        });
      },
      QDeadlineTimer (test_helpers::kFutureWaitTimeout)));

  EXPECT_EQ (tracker_.job_count (), ended);
  EXPECT_FALSE (tracker_.find (jobs.front ().id).has_value ());
  EXPECT_TRUE (tracker_.find (jobs.back ().id).has_value ());
  auto first_ordinal = std::uint64_t{ 0 };
  for (const auto &entry : tracker_.jobs ())
    {
      first_ordinal = entry.ordinal;
      break;
    }
  EXPECT_EQ (first_ordinal, 2);

  // a running job is kept next to the hundred ended ones
  QPromise<QString> promise;
  const auto        running = start (running_work (promise));
  EXPECT_EQ (tracker_.job_count (), ended + 1);
  succeed (promise);
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, running.id));

  EXPECT_EQ (tracker_.job_count (), ended);
  EXPECT_TRUE (tracker_.find (running.id).has_value ());
  EXPECT_FALSE (tracker_.find (jobs[1].id).has_value ());
  EXPECT_TRUE (tracker_.find (jobs[2].id).has_value ());
}

// A tracker that is destroyed while a job runs reports nothing when
// the work ends: its start was reported before, its end never
TEST_F (JobTrackerTest, TrackerDestroyedWhileAJobRunsStaysQuietWhenTheWorkEnds)
{
  QPromise<QString> promise;
  auto              reported_a_change = false;
  {
    JobTracker tracker;
    QObject::connect (
      &tracker, &JobTracker::jobChanged, &tracker,
      [&reported_a_change] (const QString &) { reported_a_change = true; });
    const auto job = tracker.start (
      OperationId{ "project", "save" }, started_report (),
      running_work (promise));
    EXPECT_EQ (tracker.job_count (), 1u);
    reported_a_change = false;
  }

  succeed (promise);
  // the turn of the event loop on which the tracker would report the end
  QCoreApplication::processEvents ();
  EXPECT_FALSE (reported_a_change);
}

// call_when_job_ends() calls its callback once with the report of the job
// when the job ended, and not when another job changes
TEST_F (JobTrackerTest, CallWhenJobEndsCallsTheCallbackWhenTheJobEnded)
{
  QPromise<QString>     promise;
  const auto            job = start (running_work (promise));
  QObject               context;
  std::vector<JobState> states;
  call_when_job_ends (
    tracker_, job.id, context, [&states] (const OperationReport &report) {
      states.push_back (report.job->state);
    });
  EXPECT_TRUE (states.empty ());

  // a change of another job does not call the callback
  const auto other = start (QtFuture::makeReadyValueFuture (QString ()));
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, other.id));
  EXPECT_TRUE (states.empty ());

  succeed (promise);
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, job.id));
  ASSERT_EQ (states.size (), 1);
  EXPECT_EQ (states.front (), JobState::Succeeded);

  // the end of another job does not call the callback again
  const auto another = start (QtFuture::makeReadyValueFuture (QString ()));
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, another.id));
  EXPECT_EQ (states.size (), 1);
}

// call_when_job_ends() of a job that ended already calls its callback in
// the call
TEST_F (JobTrackerTest, CallWhenJobEndsOfAnEndedJobCallsTheCallbackInTheCall)
{
  const auto job = start (QtFuture::makeReadyValueFuture (QString ()));
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, job.id));
  QObject  context;
  auto     called = 0;
  JobState state = JobState::Running;
  call_when_job_ends (
    tracker_, job.id, context, [&called, &state] (const OperationReport &report) {
      ++called;
      state = report.job->state;
    });
  EXPECT_EQ (called, 1);
  EXPECT_EQ (state, JobState::Succeeded);
}

// call_when_job_ends() does not call its callback when the context is
// destroyed while the job runs
TEST_F (JobTrackerTest, CallWhenJobEndsOfADestroyedContextStaysQuiet)
{
  QPromise<QString> promise;
  const auto        job = start (running_work (promise));
  auto              called = 0;
  {
    QObject context;
    call_when_job_ends (
      tracker_, job.id, context,
      [&called] (const OperationReport &) { ++called; });
  }
  succeed (promise);
  ASSERT_TRUE (test_helpers::wait_for_job_end (tracker_, job.id));
  QCoreApplication::processEvents ();
  EXPECT_EQ (called, 0);
}

} // namespace zrythm::operations
