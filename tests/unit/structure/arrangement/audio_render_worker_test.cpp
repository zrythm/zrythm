// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <atomic>
#include <memory>
#include <optional>
#include <semaphore>
#include <stdexcept>
#include <stop_token>
#include <thread>
#include <utility>

#include "dsp/rendered_clip.h"
#include "structure/arrangement/audio_render_worker.h"
#include "structure/arrangement/clip_renderer.h"

#include <QCoreApplication>
#include <QObject>
#include <QScopeGuard>
#include <QTest>
#include <QThread>

#include "helpers/scoped_qcoreapplication.h"

#include <gtest/gtest.h>

namespace zrythm::structure::arrangement
{

namespace
{

using RenderResult = AudioRenderResult;

RenderResult
make_success ()
{
  return std::make_shared<const dsp::RenderedAudioClip> (
    dsp::RenderedAudioClip{});
}

/** Counts the runs of a job and the calls of its result handler. */
struct CallCounts
{
  std::atomic<int> job{ 0 };
  std::atomic<int> done{ 0 };
};

/**
 * Holds a job of the threaded worker until end_held_job() is called.
 *
 * Declare it before the worker, so that it outlives the jobs of the
 * worker. End the held job before the worker is destroyed, for example
 * with a qScopeGuard() that is declared after the worker.
 */
class JobHold
{
public:
  JobHold () = default;
  JobHold (const JobHold &) = delete;
  JobHold &operator= (const JobHold &) = delete;

  /** Waits, in a job, until the job is ended. */
  void wait () { may_end_.acquire (); }

  /** Ends the held job. Further calls do nothing. */
  void end_held_job ()
  {
    if (!ended_)
      {
        ended_ = true;
        may_end_.release ();
      }
  }

private:
  std::binary_semaphore may_end_{ 0 };
  bool                  ended_{};
};

// The inline worker finishes a job inside submit() and passes the result
// to the handler on the calling thread.
TEST (AudioRenderWorkerTest, InlineWorkerFinishesTheJobInsideSubmit)
{
  const auto worker = make_inline_audio_render_worker ();
  QObject    receiver;
  CallCounts counts;
  QThread *  done_thread = nullptr;

  const auto ticket = worker->submit (
    &receiver,
    [&] {
      counts.job.fetch_add (1);
      return make_success ();
    },
    [&] (RenderResult result) {
      ASSERT_TRUE (result.has_value ());
      done_thread = QThread::currentThread ();
      counts.done.fetch_add (1);
    });

  EXPECT_EQ (counts.job.load (), 1);
  EXPECT_EQ (counts.done.load (), 1);
  EXPECT_EQ (done_thread, QThread::currentThread ());
}

// The inline worker passes an exception of a job to the handler as a
// failed result.
TEST (AudioRenderWorkerTest, InlineWorkerReportsAThrowingJobAsAFailedResult)
{
  const auto                  worker = make_inline_audio_render_worker ();
  QObject                     receiver;
  std::optional<RenderResult> received;

  const auto ticket = worker->submit (
    &receiver,
    [] () -> RenderResult { throw std::runtime_error ("render failed"); },
    [&] (RenderResult result) { received = std::move (result); });

  ASSERT_TRUE (received.has_value ());
  ASSERT_FALSE (received->has_value ());
  EXPECT_TRUE (received->error ().view ().contains ("render failed"));
}

// The threaded worker renders on min(4, cores - 1) threads, and at least
// on one.
TEST (AudioRenderWorkerTest, ThreadedWorkerLeavesOneCoreToTheRestOfTheApp)
{
  EXPECT_EQ (ThreadedAudioRenderWorker::compute_max_threads (-1), 1);
  EXPECT_EQ (ThreadedAudioRenderWorker::compute_max_threads (1), 1);
  EXPECT_EQ (ThreadedAudioRenderWorker::compute_max_threads (2), 1);
  EXPECT_EQ (ThreadedAudioRenderWorker::compute_max_threads (5), 4);
  EXPECT_EQ (ThreadedAudioRenderWorker::compute_max_threads (16), 4);
}

// The threaded worker runs a job on another thread and passes its result
// to the handler on the thread of the receiver.
TEST (AudioRenderWorkerTest, ThreadedWorkerDeliversOnTheThreadOfTheReceiver)
{
  test_helpers::ScopedQCoreApplication app;
  ThreadedAudioRenderWorker            worker (1);
  QObject                              receiver;
  std::atomic<bool>                    job_on_other_thread{ false };
  CallCounts                           counts;
  QThread *                            done_thread = nullptr;

  const auto ticket = worker.submit (
    &receiver,
    [&] {
      job_on_other_thread.store (
        QThread::currentThread () != QCoreApplication::instance ()->thread ());
      return make_success ();
    },
    [&] (RenderResult result) {
      ASSERT_TRUE (result.has_value ());
      done_thread = QThread::currentThread ();
      counts.done.fetch_add (1);
    });

  ASSERT_TRUE (QTest::qWaitFor ([&] { return counts.done.load () > 0; }));
  EXPECT_TRUE (job_on_other_thread.load ());
  EXPECT_EQ (done_thread, QThread::currentThread ());
}

// The threaded worker passes an exception of a job to the handler as a
// failed result.
TEST (AudioRenderWorkerTest, ThreadedWorkerReportsAThrowingJobAsAFailedResult)
{
  test_helpers::ScopedQCoreApplication app;
  ThreadedAudioRenderWorker            worker (1);
  QObject                              receiver;
  std::optional<RenderResult>          received;

  const auto ticket = worker.submit (
    &receiver,
    [] () -> RenderResult { throw std::runtime_error ("render failed"); },
    [&] (RenderResult result) { received = std::move (result); });

  ASSERT_TRUE (QTest::qWaitFor ([&] { return received.has_value (); }));
  ASSERT_FALSE (received->has_value ());
  EXPECT_TRUE (received->error ().view ().contains ("render failed"));
}

// The threaded worker holds no result once the handler of the job ran.
TEST (AudioRenderWorkerTest, ThreadedWorkerKeepsNoResultAfterTheHandlerRan)
{
  test_helpers::ScopedQCoreApplication app;
  ThreadedAudioRenderWorker            worker (1);
  QObject                              receiver;
  CallCounts                           counts;
  // Observes the life of the render that the job returns.
  std::weak_ptr<const dsp::RenderedAudioClip> render_life;

  const auto ticket = worker.submit (
    &receiver,
    [&] {
      const auto render = std::make_shared<const dsp::RenderedAudioClip> (
        dsp::RenderedAudioClip{});
      render_life = render;
      return render;
    },
    [&] (RenderResult result) {
      ASSERT_TRUE (result.has_value ());
      counts.done.fetch_add (1);
    });

  ASSERT_TRUE (QTest::qWaitFor ([&] { return counts.done.load () > 0; }));
  EXPECT_TRUE (render_life.expired ());
}

// A job whose ticket is destroyed while the job waits for a thread is
// skipped: the job does not run and its handler is not called.
TEST (AudioRenderWorkerTest, ThreadedWorkerSkipsAJobWithdrawnBeforeItStarts)
{
  test_helpers::ScopedQCoreApplication app;
  JobHold                              first_job_hold;
  ThreadedAudioRenderWorker            worker (1);
  // Ends the first held job when the test returns before it called
  // end_held_job().
  const auto        end_first_job = qScopeGuard ([&first_job_hold] {
    first_job_hold.end_held_job ();
  });
  QObject           receiver;
  std::atomic<bool> first_job_started{ false };
  CallCounts        first, withdrawn, last;

  const auto first_ticket = worker.submit (
    &receiver,
    [&first_job_hold, &first_job_started] {
      first_job_started.store (true);
      first_job_hold.wait ();
      return make_success ();
    },
    [&] (RenderResult) { first.done.fetch_add (1); });
  // The first job holds the only thread of the worker.
  ASSERT_TRUE (QTest::qWaitFor ([&] { return first_job_started.load (); }));

  {
    const auto withdrawn_ticket = worker.submit (
      &receiver,
      [&] {
        withdrawn.job.fetch_add (1);
        return make_success ();
      },
      [&] (RenderResult) { withdrawn.done.fetch_add (1); });
  }

  // The last job runs after the withdrawn job was dealt with.
  const auto last_ticket = worker.submit (
    &receiver,
    [&] {
      last.job.fetch_add (1);
      return make_success ();
    },
    [&] (RenderResult) { last.done.fetch_add (1); });

  first_job_hold.end_held_job ();
  ASSERT_TRUE (QTest::qWaitFor ([&] {
    return first.done.load () > 0 && last.done.load () > 0;
  }));
  EXPECT_EQ (withdrawn.job.load (), 0);
  EXPECT_EQ (withdrawn.done.load (), 0);
}

// A job that ends after its ticket was destroyed delivers no result.
TEST (AudioRenderWorkerTest, ThreadedWorkerDropsAResultOfAWithdrawnJob)
{
  test_helpers::ScopedQCoreApplication app;
  JobHold                              withdrawn_job_hold;
  ThreadedAudioRenderWorker            worker (1);
  // Ends the held job when the test returns before it called
  // end_held_job().
  const auto        end_withdrawn_job = qScopeGuard ([&withdrawn_job_hold] {
    withdrawn_job_hold.end_held_job ();
  });
  QObject           receiver;
  std::atomic<bool> withdrawn_job_started{ false };
  CallCounts        withdrawn, last;

  auto withdrawn_ticket = worker.submit (
    &receiver,
    [&withdrawn_job_hold, &withdrawn_job_started] {
      withdrawn_job_started.store (true);
      withdrawn_job_hold.wait ();
      return make_success ();
    },
    [&] (RenderResult) { withdrawn.done.fetch_add (1); });
  ASSERT_TRUE (QTest::qWaitFor ([&] { return withdrawn_job_started.load (); }));
  withdrawn_ticket.reset ();
  withdrawn_job_hold.end_held_job ();

  const auto last_ticket = worker.submit (
    &receiver, [] { return make_success (); },
    [&] (RenderResult) { last.done.fetch_add (1); });

  ASSERT_TRUE (QTest::qWaitFor ([&] { return last.done.load () > 0; }));
  EXPECT_EQ (withdrawn.done.load (), 0);
}

// A receiver destroyed before the result of its job arrives gets no
// result.
TEST (AudioRenderWorkerTest, ThreadedWorkerStopsDeliveringToADestroyedReceiver)
{
  test_helpers::ScopedQCoreApplication app;
  JobHold                              gone_job_hold;
  ThreadedAudioRenderWorker            worker (1);
  // Ends the held job when the test returns before it called
  // end_held_job().
  const auto        end_gone_job = qScopeGuard ([&gone_job_hold] {
    gone_job_hold.end_held_job ();
  });
  auto              receiver = std::make_unique<QObject> ();
  std::atomic<bool> gone_job_started{ false };
  CallCounts        gone, other;

  const auto gone_ticket = worker.submit (
    receiver.get (),
    [&gone_job_hold, &gone_job_started] {
      gone_job_started.store (true);
      gone_job_hold.wait ();
      return make_success ();
    },
    [&] (RenderResult) { gone.done.fetch_add (1); });
  ASSERT_TRUE (QTest::qWaitFor ([&] { return gone_job_started.load (); }));
  receiver.reset ();
  gone_job_hold.end_held_job ();

  QObject    other_receiver;
  const auto other_ticket = worker.submit (
    &other_receiver, [] { return make_success (); },
    [&] (RenderResult) { other.done.fetch_add (1); });

  ASSERT_TRUE (QTest::qWaitFor ([&] { return other.done.load () > 0; }));
  EXPECT_EQ (gone.done.load (), 0);
}

// Destroying the worker waits for a job that runs.
TEST (AudioRenderWorkerTest, ThreadedWorkerDestructionWaitsForARunningJob)
{
  test_helpers::ScopedQCoreApplication app;
  JobHold                              running_job_hold;
  auto worker = std::make_unique<ThreadedAudioRenderWorker> (1);
  // Ends the held job when the test returns before it called
  // end_held_job().
  const auto        end_running_job = qScopeGuard ([&running_job_hold] {
    running_job_hold.end_held_job ();
  });
  QObject           receiver;
  std::atomic<bool> running_job_started{ false };
  std::atomic<bool> running_job_ended{ false };

  const auto running_ticket = worker->submit (
    &receiver,
    [&running_job_hold, &running_job_started, &running_job_ended] {
      running_job_started.store (true);
      running_job_hold.wait ();
      running_job_ended.store (true);
      return make_success ();
    },
    [] (RenderResult) { });
  EXPECT_TRUE (QTest::qWaitFor ([&] { return running_job_started.load (); }));

  std::atomic<bool> destruction_started = false;
  // Holds whether the job had ended when the destruction of the worker
  // returned.
  std::atomic<bool> ended_when_destruction_ended = false;
  std::jthread      destroyer (
    [&worker, &destruction_started, &running_job_ended,
     &ended_when_destruction_ended,
     hold = &running_job_hold] (std::stop_token stop) {
      destruction_started.store (true);
      // Ends the held job when the destroyer is stopped before the
      // test called end_held_job().
      std::stop_callback end_job{ stop, [hold] { hold->end_held_job (); } };
      worker.reset ();
      ended_when_destruction_ended.store (running_job_ended.load ());
    });
  ASSERT_TRUE (QTest::qWaitFor ([&] { return destruction_started.load (); }));

  running_job_hold.end_held_job ();
  destroyer.join ();

  // The destruction of the worker returned after the job ended.
  EXPECT_TRUE (ended_when_destruction_ended.load ());
}

} // namespace

} // namespace zrythm::structure::arrangement
