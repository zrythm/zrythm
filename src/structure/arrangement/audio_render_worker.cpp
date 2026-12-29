// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <atomic>
#include <cassert>
#include <exception>
#include <expected>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "structure/arrangement/audio_render_worker.h"
#include "structure/arrangement/clip_renderer.h"
#include "utils/exceptions.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include <QFuture>
#include <QObject>
#include <QThread>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>

namespace zrythm::structure::arrangement
{

namespace
{

/** Runs @p job and turns an exception into a failed result. */
AudioRenderResult
run_job (const AudioRenderWorker::Job &job) noexcept
{
  try
    {
      return job ();
    }
  catch (const std::exception &error)
    {
      return std::unexpected (
        utils::Utf8String::from_utf8_encoded_string (
          utils::format_exception (error)));
    }
  catch (...)
    {
      return std::unexpected (
        utils::Utf8String::from_utf8_encoded_string (
          "the render failed with an exception that carries no message"));
    }
}

/**
 * Passes the result of @p future to @p done and leaves none of it in
 * @p future. An exception of @p done is logged, because no caller
 * receives it.
 */
void
deliver_result (
  const AudioRenderWorker::Done &done,
  QFuture<AudioRenderResult>    &future)
{
  try
    {
      done (future.takeResult ());
    }
  catch (const std::exception &error)
    {
      z_critical (
        "The handler of an audio render failed: {}",
        utils::format_exception (error));
    }
  catch (...)
    {
      z_critical (
        "The handler of an audio render failed with an exception that "
        "carries no message");
    }
}

/** The ticket of a job that already ended. */
class EndedTicket final : public AudioRenderWorker::Ticket
{
};

/** Finishes each job inside submit(). */
class InlineAudioRenderWorker final : public AudioRenderWorker
{
public:
  [[nodiscard]] std::unique_ptr<Ticket>
  submit (QObject * receiver, Job job, Done done) override
  {
    assert (receiver != nullptr);
    done (run_job (job));
    return std::make_unique<EndedTicket> ();
  }
};

/** What the threaded worker keeps for a job until the job ended. */
struct JobState
{
  std::atomic<bool>          superseded{ false };
  QFuture<AudioRenderResult> future;
};

/**
 * Withdraws the job of @p state: a job that did not start is skipped,
 * and the result of a job that started is dropped.
 */
void
withdraw_job (JobState &state)
{
  state.superseded.store (true, std::memory_order_relaxed);
  state.future.cancel ();
}

/** Withdraws its job when it is destroyed. */
class ThreadedTicket final : public AudioRenderWorker::Ticket
{
public:
  explicit ThreadedTicket (std::shared_ptr<JobState> state)
      : state_ (std::move (state))
  {
  }

  ~ThreadedTicket () override { withdraw_job (*state_); }

private:
  std::shared_ptr<JobState> state_;
};

} // namespace

std::shared_ptr<AudioRenderWorker>
make_inline_audio_render_worker ()
{
  return std::make_shared<InlineAudioRenderWorker> ();
}

int
ThreadedAudioRenderWorker::compute_max_threads (int cores)
{
  return (std::max) (1, (std::min) (4, cores - 1));
}

class ThreadedAudioRenderWorker::Impl
{
public:
  explicit Impl (int max_threads)
  {
    assert (max_threads > 0);
    pool_.setMaxThreadCount (max_threads);
  }

  ~Impl ()
  {
    // The jobs that wait for a thread are skipped. The pool waits for
    // the jobs that run.
    for (const auto &state : jobs_)
      {
        withdraw_job (*state);
      }
    pool_.waitForDone ();
  }

  [[nodiscard]] std::unique_ptr<AudioRenderWorker::Ticket> submit (
    QObject *               receiver,
    AudioRenderWorker::Job  job,
    AudioRenderWorker::Done done)
  {
    assert (receiver != nullptr);
    drop_ended_jobs ();
    auto state = std::make_shared<JobState> ();
    jobs_.push_back (state);
    state->future = QtConcurrent::run (
      &pool_, [job_to_run = std::move (job), state] () -> AudioRenderResult {
        if (state->superseded.load (std::memory_order_relaxed))
          {
            return std::unexpected (
              utils::Utf8String::from_utf8_encoded_string ("withdrawn"));
          }
        return run_job (job_to_run);
      });
    state->future.then (
      receiver,
      [state, on_done = std::move (done)] (QFuture<AudioRenderResult> future) {
        if (
          state->superseded.load (std::memory_order_relaxed)
          || future.isCanceled ())
          {
            return;
          }
        deliver_result (on_done, future);
      });
    return std::make_unique<ThreadedTicket> (std::move (state));
  }

private:
  void drop_ended_jobs ()
  {
    std::erase_if (jobs_, [] (const std::shared_ptr<JobState> &state) {
      return state->future.isFinished () || state->future.isCanceled ();
    });
  }

  QThreadPool                            pool_;
  std::vector<std::shared_ptr<JobState>> jobs_;
};

ThreadedAudioRenderWorker::ThreadedAudioRenderWorker (
  std::optional<int> max_threads)
    : impl_ (
        std::make_unique<Impl> (max_threads.value_or (
          compute_max_threads (QThread::idealThreadCount ()))))
{
}

ThreadedAudioRenderWorker::~ThreadedAudioRenderWorker () = default;

std::unique_ptr<AudioRenderWorker::Ticket>
ThreadedAudioRenderWorker::submit (QObject * receiver, Job job, Done done)
{
  return impl_->submit (receiver, std::move (job), std::move (done));
}

} // namespace zrythm::structure::arrangement
