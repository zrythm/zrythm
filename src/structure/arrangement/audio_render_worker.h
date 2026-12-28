// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <functional>
#include <memory>
#include <optional>

#include "structure/arrangement/clip_renderer.h"

#include <QObject>

namespace zrythm::structure::arrangement
{

/**
 * @brief Finishes prepared audio renders on the thread of the worker's
 * choice.
 *
 * The worker that make_inline_audio_render_worker() returns runs each
 * job and its handler inside submit(). ThreadedAudioRenderWorker runs
 * its jobs on a pool of threads. The result of a job reaches the
 * receiver on the thread of the receiver.
 */
class AudioRenderWorker
{
public:
  /** Finishes a prepared audio render. */
  using Job = std::function<AudioRenderResult ()>;
  /** Receives the result of a job. */
  using Done = std::function<void (AudioRenderResult)>;

  /**
   * @brief Stands for a submitted job at the one who submitted it.
   *
   * Destroying the ticket withdraws the job. A job that has not started
   * is then skipped. The result of a job that has started is dropped,
   * and its handler is not called. The ticket of the worker that
   * make_inline_audio_render_worker() returns withdraws nothing: its job
   * and its handler ended inside submit().
   */
  class Ticket
  {
  public:
    virtual ~Ticket () = default;
  };

  virtual ~AudioRenderWorker () = default;

  /**
   * @brief Runs @p job and passes its result to @p done.
   *
   * @p job runs on another thread, unless the worker runs it inside this
   * call. It uses only the data it captures. An exception it throws
   * becomes a failed result.
   *
   * @p done is called in the thread of @p receiver. The worker that
   * make_inline_audio_render_worker() returns calls @p done inside this
   * call. Another worker calls @p done inside this call only when the
   * job has already ended at the moment the worker attaches @p done to
   * it and this call runs in the thread of @p receiver. Otherwise @p
   * done is called later. @p done is not called when @p receiver is
   * destroyed before @p done runs, or when the job is withdrawn.
   *
   * @p done must not throw. An exception of @p done propagates to the
   * caller of this function or is logged as a critical error.
   *
   * @pre @p receiver is not null.
   * @pre @p receiver, the worker and the returned ticket are used from
   * one thread. This function is called in that thread.
   * @return The ticket of the job.
   */
  [[nodiscard]] virtual std::unique_ptr<Ticket>
  submit (QObject * receiver, Job job, Done done) = 0;
};

/**
 * @brief Returns a worker that finishes each job inside submit().
 */
[[nodiscard]] std::shared_ptr<AudioRenderWorker>
make_inline_audio_render_worker ();

/**
 * @brief A worker that runs its jobs on a pool of threads.
 *
 * Destroying the worker skips the jobs that wait for a thread and waits
 * for the jobs that run.
 *
 * @ref ThreadedAudioRenderWorker::compute_max_threads decides how many
 * jobs run at once.
 */
class ThreadedAudioRenderWorker final : public AudioRenderWorker
{
public:
  /**
   * @brief Returns how many jobs run at once on a machine with @p
   * cores cores: min(4, cores - 1), and at least one.
   */
  [[nodiscard]] static int compute_max_threads (int cores);

  /**
   * @brief Creates the worker.
   *
   * @param max_threads How many jobs run at once. The default is
   * compute_max_threads() for the cores of the machine.
   * @pre @p max_threads is above zero when given.
   */
  explicit ThreadedAudioRenderWorker (
    std::optional<int> max_threads = std::nullopt);

  ~ThreadedAudioRenderWorker () override;

  [[nodiscard]] std::unique_ptr<Ticket>
  submit (QObject * receiver, Job job, Done done) override;

private:
  class Impl;

  std::unique_ptr<Impl> impl_;
};

} // namespace zrythm::structure::arrangement
