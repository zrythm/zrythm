// SPDX-FileCopyrightText: © 2019-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense
/*
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 * ---
 *
 * Copyright (C) 2017, 2019 Robin Gareus <robin@gareus.org>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * ---
 */

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <memory>
#include <thread>
#include <utility>

#include "dsp/graph_scheduler.h"
#include "dsp/graph_thread.h"
#include "utils/audio.h"
#include "utils/env.h"
#include "utils/exceptions.h"
#include "utils/logger.h"

#include <boost/unordered/concurrent_flat_set.hpp>

namespace zrythm::dsp::graph
{

using zrythm::utils::ZrythmException;

using namespace std::chrono_literals;

struct GraphScheduler::ThreadSet
{
  using GraphThreadPtr = std::unique_ptr<GraphThread>;
  boost::concurrent_flat_set<GraphThreadPtr> threads_;
  GraphThreadPtr                             main_thread_;
  std::atomic<size_t>                        num_threads_{ 0 };
};

size_t
GraphScheduler::num_threads () const noexcept [[clang::nonblocking]]
{
  return thread_set_->num_threads_.load (std::memory_order_relaxed);
}

GraphScheduler::GraphScheduler (
  RunOnMainThreadFunc                 run_on_main_thread_func,
  units::sample_rate_t                sample_rate,
  units::sample_u32_t                 max_block_length,
  bool                                realtime_threads,
  std::optional<juce::AudioWorkgroup> thread_workgroup)
    : thread_set_ (std::make_unique<ThreadSet> ()),
      thread_workgroup_ (std::move (thread_workgroup)),
      sample_rate_ (sample_rate), max_block_length_ (max_block_length),
      run_on_main_thread_func_ (std::move (run_on_main_thread_func))
{
  if (realtime_threads)
    {
      realtime_thread_options_ =
        juce::Thread::RealtimeOptions ()
          .withPriority (9)
          .withApproximateAudioProcessingTime (
            max_block_length.in<int> (units::samples),
            sample_rate.in (units::sample_rate));
    }
}

bool
GraphScheduler::try_pop_node (GraphNode *&node) noexcept
{
  return trigger_queue_->try_pop (node);
}

void
GraphScheduler::push_node (GraphNode &node)
{
  // Cannot fail in practice: the queue is sized to the number of graph
  // nodes and each node is queued at most once per cycle
  const bool pushed [[maybe_unused]] = trigger_queue_->try_push (&node);
  assert (pushed);
}

void
GraphScheduler::wake_workers_for (int queued_nodes) noexcept
{
  /* Each queued node needs one worker. A worker that wakes and finds
   * the queue empty, because another worker took its node, goes back to
   * sleep. */

  /* Pairs with the fence in pop_node_or_sleep(): the queued nodes are
   * visible before the idle count is read, and a worker's idle count is
   * visible before it checks the queue. An idle worker therefore either
   * gets one of the wake-ups below or finds a queued node itself. */
  std::atomic_thread_fence (std::memory_order_seq_cst);
  const auto to_wake =
    std::min (queued_nodes, idle_thread_cnt_.load (std::memory_order_acquire));
  trigger_sem_.signal (to_wake);
}

void
GraphScheduler::start_cycle ()
{
  /* The calling thread runs one trigger node itself */
  const auto &trigger_nodes = finalized_graph_.trigger_nodes ();
  for (const auto &node : trigger_nodes)
    {
      push_node (node.get ());
    }
  if (trigger_nodes.size () > 1)
    {
      wake_workers_for (static_cast<int> (trigger_nodes.size ()) - 1);
    }
}

GraphNode *
GraphScheduler::trigger_feeds (GraphNode &node)
{
  /* The first ready child runs on the calling thread, the others go to
   * the queue with at most one wake-up each. */
  GraphNode * first_ready = nullptr;
  int         queued = 0;
  for (const auto child_ref : node.feeds ())
    {
      auto &child = child_ref.get ();
      /* check if we can run */
      if (child.refcount_.fetch_sub (1) == 1)
        {
          /* reset reference count for next cycle */
          child.refcount_.store (child.init_refcount_);

          /* all nodes that feed this node have completed, so this node can
           * be processed now */
          if (first_ready == nullptr)
            {
              /* the calling thread runs this node next */
              first_ready = &child;
              continue;
            }

          push_node (child);
          ++queued;
        }
    }
  if (queued > 0)
    {
      wake_workers_for (queued);
    }
  return first_ready;
}

GraphNode *
GraphScheduler::pop_node_or_sleep (const GraphThread &thread) noexcept
{
  /* An exit request is honored even if a node is waiting: queued nodes
   * belong to a cycle that is being abandoned */
  if (thread.threadShouldExit ())
    {
      return nullptr;
    }

  GraphNode * node = nullptr;
  if (try_pop_node (node))
    {
      return node;
    }

  /* Count this thread as idle before the final queue check, so a node
   * pushed after the check is covered by the pusher's wake-up and one
   * pushed before it is found here */
  idle_thread_cnt_.fetch_add (1, std::memory_order_release);
  /* Pairs with the fence in wake_workers_for() */
  std::atomic_thread_fence (std::memory_order_seq_cst);

  for (;;)
    {
      if (thread.threadShouldExit ())
        {
          idle_thread_cnt_.fetch_sub (1, std::memory_order_acq_rel);
          return nullptr;
        }

      /* A rechain replaces the queue while every worker is parked here:
       * count this thread as parked and wait until the new queue is in
       * place without touching the old one */
      if (rechain_pending_.load (std::memory_order_acquire))
        {
          paused_thread_cnt_.fetch_add (1, std::memory_order_acq_rel);
          while (rechain_pending_.load (std::memory_order_acquire))
            {
              if (thread.threadShouldExit ())
                {
                  paused_thread_cnt_.fetch_sub (1, std::memory_order_acq_rel);
                  idle_thread_cnt_.fetch_sub (1, std::memory_order_acq_rel);
                  return nullptr;
                }
              rechain_sem_.wait ();
            }
          paused_thread_cnt_.fetch_sub (1, std::memory_order_acq_rel);
          continue;
        }

      if (try_pop_node (node))
        {
          idle_thread_cnt_.fetch_sub (1, std::memory_order_acq_rel);
          return node;
        }

      trigger_sem_.wait ();

      /* A wake-up for a node another thread took first, or one sent by a
       * rechain, leaves nothing to do: look again and sleep again */
    }
}

void
GraphScheduler::rechain_from_finalized_graph (
  FinalizedGraph     &&graph,
  units::sample_rate_t sample_rate,
  units::sample_u32_t  max_block_length)
{
  z_debug ("rechaining graph...");

  /* Allocate the queue of the new graph before the workers are parked: the
   * allocation can fail, and the old queue stays in use until the swap */
  auto new_trigger_queue = std::make_unique<TriggerQueue> (
    std::max<size_t> (graph.nodes ().size (), 1));

  /* Replace the trigger queue only while no worker can touch it.
   * run_cycle(), start_threads() and terminate_threads() must not run
   * concurrently with this call. */
  const int worker_count = static_cast<int> (num_threads ());

  /* Resumes the parked workers if an exception leaves this function
   * before the normal resume at the end */
  struct ResumeOnException
  {
    GraphScheduler &scheduler;
    int             worker_count;
    ~ResumeOnException ()
    {
      if (std::uncaught_exceptions () > 0 && worker_count > 0)
        {
          scheduler.resume_parked_workers (worker_count);
        }
    }
  } resume_on_exception{ .scheduler = *this, .worker_count = worker_count };

  if (worker_count > 0)
    {
      rechain_pending_.store (true, std::memory_order_release);

      /* When this wait ends, the only thread not counted as idle is the
       * one that waits for the next cycle to start */
      int tries = 0;
      while (
        idle_thread_cnt_.load (std::memory_order_acquire)
        != static_cast<int> (worker_count))
        {
          /* warn every ~1s (10us per try) */
          if ((++tries % 100000) == 0) [[unlikely]]
            {
              z_warning (
                "still waiting for {} graph workers to go idle before "
                "rechaining (current idle {})",
                worker_count, idle_thread_cnt_.load ());
            }
          std::this_thread::sleep_for (10us);
        }

      /* Wake the idle workers so they see the flag and park. Parked
       * workers wait on rechain_sem_, which no other path signals, so
       * each wake reaches a worker that has not parked yet */
      trigger_sem_.signal (worker_count);

      tries = 0;
      while (
        paused_thread_cnt_.load (std::memory_order_acquire)
        != static_cast<int> (worker_count))
        {
          if ((++tries % 100000) == 0) [[unlikely]]
            {
              z_warning (
                "still waiting for {} graph workers to park before "
                "rechaining (current parked {})",
                worker_count, paused_thread_cnt_.load ());
            }
          std::this_thread::sleep_for (10us);
        }
    }

  // cleanup previous graph nodes
  release_node_resources ();

  /* --- swap in the new finalized graph --- */

  finalized_graph_ = std::move (graph);

  terminal_refcnt_.store (
    static_cast<int> (finalized_graph_.terminal_nodes ().size ()));

  trigger_queue_ = std::move (new_trigger_queue);

  sample_rate_ = sample_rate;
  max_block_length_ = max_block_length;
  prepare_nodes_for_processing ();

  if (worker_count > 0)
    {
      resume_parked_workers (worker_count);
    }

  z_debug ("rechaining done");
}

void
GraphScheduler::resume_parked_workers (int worker_count) noexcept
{
  /* Drop the wake-ups sent to bring the workers into the pause */
  while (trigger_sem_.wait (0))
    ;

  rechain_pending_.store (false, std::memory_order_release);
  rechain_sem_.signal (worker_count);

  /* Wait until every worker left the pause: only then does the parked
   * count belong to the next rechain */
  int tries = 0;
  while (paused_thread_cnt_.load (std::memory_order_acquire) != 0)
    {
      /* warn every ~1s (10us per try) */
      if ((++tries % 100000) == 0) [[unlikely]]
        {
          z_warning (
            "still waiting for graph workers to leave the pause after "
            "rechaining (current parked {})",
            paused_thread_cnt_.load ());
        }
      std::this_thread::sleep_for (10us);
    }
}

void
GraphScheduler::start_threads (std::optional<int> num_threads)
{
  if (num_threads)
    {
      num_threads.emplace (
        std::clamp (num_threads.value (), 1, MAX_GRAPH_THREADS));
    }
  else
    {
      int num_cores =
        std::min (MAX_GRAPH_THREADS, utils::audio::get_num_cores ());

      /* we reserve 1 core for the OS and other tasks and 1 core for the main
       * thread
       */
      auto num_threads_int = env_get_int ("ZRYTHM_DSP_THREADS", num_cores - 2);

      if (num_threads_int < 0)
        {
          throw ZrythmException ("number of threads must be >= 0");
        }

      num_threads.emplace (num_threads_int);
    }

  try
    {
      /* create worker threads */
      z_debug ("creating {} threads", num_threads.value ());
      for (int i = 0; i < num_threads.value (); ++i)
        {
          thread_set_->threads_.insert (
            std::make_unique<GraphThread> (i, false, *this, thread_workgroup_));
        }

      /* and the main thread */
      thread_set_->main_thread_ =
        std::make_unique<GraphThread> (-1, true, *this, thread_workgroup_);

      thread_set_->num_threads_.store (
        thread_set_->threads_.size (), std::memory_order_relaxed);
    }
  catch (const std::exception &e)
    {
      terminate_threads ();
      throw ZrythmException (
        "failed to create thread: " + std::string (e.what ()));
    }

  auto start_thread = [&] (auto &thread) {
    try
      {
        const auto start_normal_thread = [&thread] () {
          if (!thread->startThread ())
            {
              throw ZrythmException ("startThread failed");
            }
        };

        if (realtime_thread_options_.has_value ())
          {
            if (!thread->startRealtimeThread (realtime_thread_options_.value ()))
              {
                z_warning (
                  "failed to start realtime thread, trying normal thread");
                // fallback to non-realtime thread
                start_normal_thread ();
              }
          }
        else
          {
            start_normal_thread ();
          }
      }
    catch (const ZrythmException &e)
      {
        terminate_threads ();
        throw ZrythmException (
          "failed to start thread: " + std::string (e.what ()));
      }
  };

  // start them sequentially
  thread_set_->threads_.cvisit_all ([&] (auto &thread) {
    start_thread (thread);

    // wait for this thread to initialize before starting the next one
    // this fixes an internal JUCE race condition on first thread construction
    while (idle_thread_cnt_.load () < 1)
      {
        std::this_thread::sleep_for (10us);
      }
  });
  start_thread (thread_set_->main_thread_);

  /* wait for all threads to go idle */
  while (
    idle_thread_cnt_.load () != static_cast<int> (thread_set_->threads_.size ()))
    {
      /* wait for all threads to go idle */
      z_info (
        "waiting for all {} threads to go idle after creation (current idle {})...",
        thread_set_->threads_.size (), idle_thread_cnt_.load ());
      std::this_thread::sleep_for (10us);
    }

  try
    {
      fork_join_executor_.start (
        num_threads.value (), realtime_thread_options_, thread_workgroup_);
    }
  catch (const std::exception &e)
    {
      terminate_threads ();
      throw ZrythmException (
        "failed to start fork-join executor: " + std::string (e.what ()));
    }
}

void
GraphScheduler::terminate_threads ()
{
  z_info ("terminating graph...");

  /* stop the fork-join workers (no node may be processing while threads are
   * terminated, so no exec() can be in flight) */
  fork_join_executor_.stop ();

  /* Flag threads to terminate */
  thread_set_->threads_.cvisit_all ([&] (auto &thread) {
    thread->signalThreadShouldExit ();
  });
  if (thread_set_->main_thread_)
    {
      thread_set_->main_thread_->signalThreadShouldExit ();
    }

  /* wait for all threads to go idle */
  constexpr auto max_tries = 100;
  auto           tries = 0;
  while (
    idle_thread_cnt_.load () != static_cast<int> (thread_set_->threads_.size ()))
    {
      z_info ("waiting for threads to go idle...");
      std::this_thread::sleep_for (1ms);
      if (++tries > max_tries)
        break;
    }

  /* wake-up sleeping threads */
  int tc = idle_thread_cnt_.load ();
  assert (tc >= 0);
  assert (tc <= static_cast<int> (thread_set_->threads_.size ()));
  if (tc != static_cast<int> (thread_set_->threads_.size ()))
    {
      z_warning (
        "expected {} idle threads, found {}", thread_set_->threads_.size (), tc);
    }
  trigger_sem_.signal (tc);

  /* Wake the one thread parked between cycles: the thread that completed
   * the last terminal node, which can be any worker or the main thread.
   * Before the first cycle that is the main thread waiting for the first
   * callback. */
  callback_start_sem_.signal ();

  /* join threads - wait indefinitely to ensure complete termination */
  thread_set_->threads_.cvisit_all ([&] (auto &thread) {
    thread->waitForThreadToExit (-1);
  });
  if (thread_set_->main_thread_)
    {
      thread_set_->main_thread_->waitForThreadToExit (-1);
    }

  /* Clear threads only after all threads have been joined */
  thread_set_->threads_.clear ();
  thread_set_->main_thread_.reset ();
  thread_set_->num_threads_.store (0, std::memory_order_relaxed);

  /* Reset leftover idle counts from exited threads */
  idle_thread_cnt_.store (0, std::memory_order_relaxed);
  paused_thread_cnt_.store (0, std::memory_order_relaxed);

  /* Drain wake-ups left from the terminated threads so they do not wake
   * a thread of the next start */
  while (trigger_sem_.wait (0))
    ;
  while (callback_start_sem_.wait (0))
    ;
  while (rechain_sem_.wait (0))
    ;

  z_info ("graph terminated");
}

bool
GraphScheduler::contains_thread (RTThreadId::IdType thread_id)
{
  // this is not ideal performance-wise, but this method is called rarely and
  // the result is cached in DspGraphDispatcher
  bool found{};
  thread_set_->threads_.cvisit_while ([&] (auto &thread) {
    if (thread_id == thread->rt_thread_id_.load ())
      {
        found = true;
        return false; // finish
      }
    return true; // keep on visiting
  });
  if (found)
    {
      return true;
    }

  return thread_set_->main_thread_
         && thread_id == thread_set_->main_thread_->rt_thread_id_.load ();
}

void
GraphScheduler::run_cycle (
  const dsp::graph::ProcessBlockInfo time_nfo,
  units::sample_u64_t                remaining_preroll_frames,
  const dsp::ITransport             &transport,
  const dsp::TempoMap               &tempo_map)
{
  time_nfo_ = time_nfo;
  time_nfo_.fork_join_executor_ = &fork_join_executor_;
  remaining_preroll_frames_ = remaining_preroll_frames;
  current_transport_ = transport;
  current_tempo_map_ = tempo_map;

  callback_start_sem_.signal ();
  callback_done_sem_.wait ();

  current_transport_.reset ();
  current_tempo_map_.reset ();
}

void
GraphScheduler::prepare_nodes_for_processing ()
{
  z_debug (
    "preparing nodes for processing with sample rate {} and max block length {}",
    sample_rate_, max_block_length_);
  run_on_main_thread_func_ ([&] () {
    for (const auto &node : finalized_graph_.nodes ())
      {
        node->get_processable ().prepare_for_processing (
          node.get (), sample_rate_, max_block_length_);
      }
  });

  finalized_graph_.update_latencies ();
}

void
GraphScheduler::release_node_resources ()
{
  run_on_main_thread_func_ ([&] () {
    for (const auto &node : finalized_graph_.nodes ())
      {
        node->get_processable ().release_resources ();
      }
  });
}

GraphScheduler::~GraphScheduler ()
{
  if (thread_set_->main_thread_ || !thread_set_->threads_.empty ())
    {
      z_info ("terminating graph");
      terminate_threads ();
    }
  else
    {
      z_info ("graph already terminated");
    }

  release_node_resources ();
}

} // namespace zrythm::dsp::graph
