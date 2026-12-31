// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
#include <memory>
#include <stdexcept>
#include <vector>

#include "structure/arrangement/audio_render_worker.h"
#include "utils/utf8_string.h"

#include <QObject>

#include <gtest/gtest.h>

namespace zrythm::test_helpers
{

/** The ticket of a job of the deferred worker. */
class EndedTicket final : public structure::arrangement::AudioRenderWorker::Ticket
{
};

/** A failed result, as a job that fails returns. */
inline structure::arrangement::AudioRenderResult
make_failed_result ()
{
  return std::unexpected (
    utils::Utf8String::from_utf8_encoded_string ("the test failed the job"));
}

/**
 * A worker that holds each job until the test runs it, or that ends
 * each job inside submit() with a failed result.
 */
class DeferredAudioRenderWorker final
    : public structure::arrangement::AudioRenderWorker
{
public:
  std::unique_ptr<Ticket>
  submit (QObject * /*receiver*/, Job job, Done done) override
  {
    if (throw_inside_submit_)
      throw std::runtime_error ("the test failed the submission");
    if (fail_inside_submit_)
      {
        done (make_failed_result ());
        return std::make_unique<EndedTicket> ();
      }
    jobs_.push_back ({ .job = std::move (job), .done = std::move (done) });
    return std::make_unique<EndedTicket> ();
  }

  /**
   * Ends each job inside submit() with a failed result, as the worker
   * that finishes each job inside submit() ends a job that fails. With
   * @p fail false, each job waits for the test again.
   */
  void fail_jobs_inside_submit (bool fail) { fail_inside_submit_ = fail; }

  /** Makes submit() throw, as a submission that fails does. With @p
   * enable false, submit() takes each job again. */
  void throw_inside_submit (bool enable) { throw_inside_submit_ = enable; }

  /** Runs the job that waited longest and hands its result to the
   * provider. */
  void finish_oldest_job ()
  {
    ASSERT_FALSE (jobs_.empty ());
    const auto job = std::move (jobs_.front ());
    jobs_.erase (jobs_.begin ());
    job.done (job.job ());
  }

  /** Runs the job that came in last and hands its result to the
   * provider. */
  void finish_newest_job ()
  {
    ASSERT_FALSE (jobs_.empty ());
    const auto job = std::move (jobs_.back ());
    jobs_.pop_back ();
    job.done (job.job ());
  }

  /** Hands a failed result for the job that waited longest to the
   * provider. */
  void fail_oldest_job ()
  {
    ASSERT_FALSE (jobs_.empty ());
    const auto job = std::move (jobs_.front ());
    jobs_.erase (jobs_.begin ());
    job.done (make_failed_result ());
  }

  /** Returns how many jobs wait for the test. */
  [[nodiscard]] size_t job_count () const { return jobs_.size (); }

private:
  struct PendingJob
  {
    Job  job;
    Done done;
  };
  std::vector<PendingJob> jobs_;
  /** Whether submit() ends each job with a failed result. */
  bool fail_inside_submit_{};
  /** Whether submit() throws. */
  bool throw_inside_submit_{};
};

} // namespace zrythm::test_helpers
