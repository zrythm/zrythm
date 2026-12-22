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
#include <array>
#include <atomic>
#include <chrono>
#include <exception>
#include <memory>
#include <ranges>
#include <span>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "dsp/graph_scheduler.h"
#include "dsp/graph_thread.h"
#include "utils/audio.h"
#include "utils/env.h"
#include "utils/exceptions.h"
#include "utils/logger.h"
#include "utils/views.h"

#include <boost/unordered/concurrent_flat_set.hpp>
#include <rigtorp/MPMCQueue.h>
#if defined(__has_feature) && __has_feature(realtime_sanitizer)
#  include <sanitizer/rtsan_interface.h>
#endif

namespace zrythm::dsp::graph
{

using zrythm::utils::ZrythmException;

using namespace std::chrono_literals;

struct GraphGeneration
{
  GraphGeneration (
    FinalizedGraph     &&graph,
    units::sample_rate_t sample_rate,
    units::sample_u32_t  max_block_length)
      : trigger_queue_ (std::max (size_t{ 1 }, graph.nodes ().size ())),
        graph_ (std::move (graph)), sample_rate_ (sample_rate),
        max_block_length_ (max_block_length)
  {
  }

  /** Nodes that are ready to be processed in the current cycle. */
  rigtorp::MPMCQueue<GraphNode *> trigger_queue_;

  /** The generation retired before this one. Set before the generation
   * is put on the list of retired generations. */
  GraphGeneration * next_retired_{ nullptr };

  /** The graph, owning its nodes. */
  FinalizedGraph graph_;

  /** Terminal nodes left to process in the current cycle. */
  std::atomic<int> terminal_refcnt_{ 0 };

  /** The format the nodes are prepared for. */
  units::sample_rate_t sample_rate_;
  units::sample_u32_t  max_block_length_;

  /**
   * @brief One reference on each processable of the graph, except the
   * initial processor.
   *
   * Taken when the generation is prepared and released when it is freed,
   * inside main-thread requests only.
   */
  std::vector<utils::UuidReference> references_;

  /**
   * @brief Whether the resources of the nodes were released.
   *
   * Written by the threads that publish, replace and drain, which never
   * run at the same time.
   */
  bool nodes_released_{ false };
};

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
  TakeReferenceFunc                   take_reference,
  RunOnMainThreadFunc                 run_on_main_thread_func,
  units::sample_rate_t                sample_rate,
  units::sample_u32_t                 max_block_length,
  bool                                realtime_threads,
  std::optional<juce::AudioWorkgroup> thread_workgroup)
    : thread_set_ (std::make_unique<ThreadSet> ()),
      thread_workgroup_ (std::move (thread_workgroup)),
      take_reference_func_ (std::move (take_reference)),
      run_on_main_thread_func_ (std::move (run_on_main_thread_func))
{
  auto initial = std::make_unique<GraphGeneration> (
    FinalizedGraph{}, sample_rate, max_block_length);
  latest_generation_ = initial.get ();
  installed_.exchange (initial.release ());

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

GraphGeneration &
GraphScheduler::installed_generation () const noexcept
{
  return *installed_.load ();
}

FinalizedGraph &
GraphScheduler::get_installed_graph () noexcept
{
  return installed_generation ().graph_;
}

GraphGeneration &
GraphScheduler::installed_generation_for (GraphThread &thread) noexcept
{
  auto * generation = installed_.acquire (thread.generation_hazard_pointer ());
  assert (generation != nullptr);
  return *generation;
}

bool
GraphScheduler::try_pop_node (GraphThread &thread, GraphNode *&node) noexcept
{
  return installed_generation_for (thread).trigger_queue_.try_pop (node);
}

void
GraphScheduler::push_node (GraphThread &thread, GraphNode &node) noexcept
{
  // Cannot fail in practice: the queue is sized to the number of graph
  // nodes and each node is queued at most once per cycle
  const bool pushed [[maybe_unused]] =
    installed_generation_for (thread).trigger_queue_.try_push (&node);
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

bool
GraphScheduler::start_cycle (GraphThread &thread) noexcept
{
  auto &generation = installed_generation_for (thread);
  generation.terminal_refcnt_.store (
    static_cast<int> (generation.graph_.terminal_nodes ().size ()));

  /* The calling thread runs one trigger node itself */
  const auto &trigger_nodes = generation.graph_.trigger_nodes ();
  for (const auto &node : trigger_nodes)
    {
      push_node (thread, node.get ());
    }
  if (trigger_nodes.size () > 1)
    {
      wake_workers_for (static_cast<int> (trigger_nodes.size ()) - 1);
    }
  return !trigger_nodes.empty ();
}

GraphNode *
GraphScheduler::trigger_feeds (GraphThread &thread, GraphNode &node) noexcept
{
  /* The first ready child runs on the calling thread, the others go to
   * the queue with at most one wake-up each. */
  GraphNode * first_ready = nullptr;
  int         queued = 0;
  for (const auto child_ref : node.feeds ())
    {
      auto &child = child_ref.get ();
      auto &wiring = child.wiring ();
      /* check if we can run */
      if (wiring.refcount_.fetch_sub (1) == 1)
        {
          /* reset reference count for next cycle */
          wiring.refcount_.store (wiring.init_refcount_);

          /* all nodes that feed this node have completed, so this node can
           * be processed now */
          if (first_ready == nullptr)
            {
              /* the calling thread runs this node next */
              first_ready = &child;
              continue;
            }

          push_node (thread, child);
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
GraphScheduler::pop_node_or_sleep (GraphThread &thread) noexcept
{
  /* An exit request is honored even if a node is waiting: queued nodes
   * belong to a cycle that is being abandoned */
  if (thread.threadShouldExit ())
    {
      return nullptr;
    }

  GraphNode * node = nullptr;
  if (try_pop_node (thread, node))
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

      if (try_pop_node (thread, node))
        {
          idle_thread_cnt_.fetch_sub (1, std::memory_order_acq_rel);
          return node;
        }

      /* This thread holds no generation from here until the wait
       * returns, so drain_retired_generations() may free a replaced one */
      thread.generation_hazard_pointer ().clear ();
#if defined(__has_feature) && __has_feature(realtime_sanitizer)
      __rtsan::ScopedDisabler d;
#endif
      trigger_sem_.wait ();

      /* A wake-up for a node another thread took first leaves nothing to
       * do: look again and sleep again */
    }
}

bool
GraphScheduler::count_terminal_node (GraphThread &thread) noexcept
{
  auto &generation = installed_generation_for (thread);
  assert (generation.terminal_refcnt_.load () >= 0);
  return generation.terminal_refcnt_.fetch_sub (1) == 1;
}

void
GraphScheduler::install_pending_generation () noexcept
{
  auto * pending = pending_.exchange (nullptr, std::memory_order_acq_rel);
  if (pending == nullptr)
    {
      return;
    }

  auto * replaced = installed_.exchange (pending);
  if (replaced != nullptr)
    {
      retire_generation (*replaced);
    }
}

void
GraphScheduler::retire_generation (GraphGeneration &generation) noexcept
{
  GraphGeneration * head = retired_head_.load (std::memory_order_relaxed);
  generation.next_retired_ = head;
  while (!retired_head_.compare_exchange_weak (
    head, &generation, std::memory_order_release, std::memory_order_relaxed))
    {
      generation.next_retired_ = head;
    }
}

std::unordered_map<const IProcessable *, GraphScheduler::ProcessingFormat>
GraphScheduler::prepared_processables (
  std::span<const GraphGeneration * const> being_released) const
{
  std::unordered_map<const IProcessable *, ProcessingFormat> prepared;
  for (const auto * generation : live_generations_)
    {
      if (
        generation->nodes_released_
        || std::ranges::contains (being_released, generation))
        {
          continue;
        }
      const ProcessingFormat format{
        generation->sample_rate_, generation->max_block_length_
      };
      for (const auto &node : generation->graph_.nodes ())
        {
          prepared.try_emplace (&node->get_processable (), format);
        }
    }
  return prepared;
}

void
GraphScheduler::prepare_generation (
  GraphGeneration     &generation,
  units::sample_rate_t sample_rate,
  units::sample_u32_t  max_block_length)
{
  z_debug (
    "preparing the processables that are not prepared yet, for sample rate "
    "{} and max block length {}",
    sample_rate, max_block_length);

  /* A processable that a live generation holds prepared for this format
   * stays as it is: it is prepared once per format */
  auto prepared = prepared_processables ({});

  run_on_main_thread_func_ ([&] () {
    const auto                       &nodes = generation.graph_.nodes ();
    std::vector<IProcessable *>       prepared_here;
    std::vector<utils::UuidReference> references;
    try
      {
        for (const auto &node : nodes)
          {
            auto &processable = node->get_processable ();
            if (
              const auto it = prepared.find (&processable);
              it != prepared.end ())
              {
                assert (
                  (it->second == ProcessingFormat{ sample_rate, max_block_length }
                   && "a processable of a live generation is prepared for "
                      "another format"));
                continue;
              }
            processable.prepare_for_processing (sample_rate, max_block_length);
            /* The other nodes of this graph that process it do not prepare
             * it again */
            prepared.emplace (
              &processable, ProcessingFormat{ sample_rate, max_block_length });
            prepared_here.push_back (&processable);
          }

        /* One reference per processable keeps each one alive until the
         * generation is freed. The graph owns the initial processor */
        const auto * initial_processor = generation.graph_.initial_processor ();
        std::unordered_set<const IProcessable *> referenced;
        for (const auto &node : nodes)
          {
            auto &processable = node->get_processable ();
            if (
              &processable == initial_processor
              || !referenced.emplace (&processable).second)
              {
                continue;
              }
            references.push_back (take_reference_func_ (processable));
          }
      }
    catch (...)
      {
        /* The contract of publish_generation(): the processables prepared
         * before a throw are released, then the references taken before
         * it are released */
        for (auto * processable : prepared_here)
          {
            processable->release_resources ();
          }
        references.clear ();
        throw;
      }

    /* A generation prepared again keeps its processables: each new
     * reference exists before the reference it replaces is released */
    generation.references_ = std::move (references);
  });

  generation.graph_.update_latencies ();
  generation.nodes_released_ = false;
}

void
GraphScheduler::release_generation_nodes (GraphGeneration &generation)
{
  const std::array generations{ &generation };
  release_nodes (generations);
}

void
GraphScheduler::release_references (
  std::span<GraphGeneration * const> generations)
{
  run_on_main_thread_func_ ([&] () {
    for (auto * generation : generations)
      {
        generation->references_.clear ();
      }
  });
}

void
GraphScheduler::free_generation (std::unique_ptr<GraphGeneration> generation)
{
  if (generation == nullptr)
    {
      return;
    }
  if (!generation->nodes_released_)
    {
      release_generation_nodes (*generation);
    }
  const std::array generations{ generation.get () };
  release_references (generations);
  std::erase (live_generations_, generation.get ());
}

void
GraphScheduler::free_retired_list (GraphGeneration * list)
{
  std::vector<GraphGeneration *> generations;
  for (
    auto * generation = list; generation != nullptr;
    generation = generation->next_retired_)
    {
      generations.push_back (generation);
    }
  release_nodes (generations);
  release_references (generations);
  for (auto * generation : generations)
    {
      std::erase (live_generations_, generation);
      delete generation;
    }
}

void
GraphScheduler::release_nodes (std::span<GraphGeneration * const> being_released)
{
  /* A processable that another live generation holds prepared stays
   * prepared: it is released when the last one is freed */
  const auto still_prepared = prepared_processables (being_released);
  /* Each processable is released once, whatever its number of nodes or
   * of generations being released */
  std::unordered_set<const IProcessable *> released;

  run_on_main_thread_func_ ([&] () {
    for (auto * generation : being_released)
      {
        if (generation->nodes_released_)
          {
            continue;
          }
        for (const auto &node : generation->graph_.nodes ())
          {
            auto &processable = node->get_processable ();
            if (
              still_prepared.contains (&processable)
              || !released.emplace (&processable).second)
              {
                continue;
              }
            processable.release_resources ();
          }
        generation->nodes_released_ = true;
      }
  });
}

void
GraphScheduler::publish_generation (
  FinalizedGraph     &&graph,
  units::sample_rate_t sample_rate,
  units::sample_u32_t  max_block_length)
{
  z_debug ("publishing graph generation...");

  /* The generations that were replaced earlier are not needed any more */
  drain_retired_generations ();

  /* The generation becomes visible only when it is complete: the
   * allocation and the preparation can fail */
  auto generation = std::make_unique<GraphGeneration> (
    std::move (graph), sample_rate, max_block_length);
  prepare_generation (*generation, sample_rate, max_block_length);
  live_generations_.push_back (generation.get ());
  latest_generation_ = generation.get ();

  /* A generation that waited here was never installed, so no graph thread
   * touches it */
  auto * discarded =
    pending_.exchange (generation.release (), std::memory_order_acq_rel);
  if (discarded != nullptr)
    {
      z_debug ("discarding a generation that was not installed");
      free_generation (std::unique_ptr<GraphGeneration> (discarded));
    }

  z_debug ("graph generation published");
}

void
GraphScheduler::publish_generation_with_updated_latencies ()
{
  const auto * source = latest_generation_;
  assert (!source->nodes_released_);

  /* Only the copy is written: cycles may run on the source, whose nodes
   * and wiring records do not change */
  auto graph = source->graph_.clone ();
  graph.update_latencies ();
  const auto sample_rate = source->sample_rate_;
  const auto max_block_length = source->max_block_length_;
  publish_generation (std::move (graph), sample_rate, max_block_length);
}

void
GraphScheduler::replace_generation_while_suspended (
  FinalizedGraph     &&graph,
  units::sample_rate_t sample_rate,
  units::sample_u32_t  max_block_length)
{
  assert (!cycle_in_progress_.load ());

  /* A processable of a replaced generation that is not freed yet can be in
   * the new graph: those generations go first */
  drain_retired_generations ();

  /* The pending generation was never installed, so no graph thread
   * touches it */
  free_generation (
    std::unique_ptr<GraphGeneration> (pending_.exchange (nullptr)));

  /* A processable can be in both generations: its resources are released
   * before it is prepared again */
  auto &installed = installed_generation ();
  latest_generation_ = &installed;
  release_generation_nodes (installed);

  try
    {
      publish_generation (std::move (graph), sample_rate, max_block_length);
    }
  catch (...)
    {
      /* Leave the installed generation usable. Every node of it is
       * released at this point: the ones the new graph prepared were
       * released again when the publication failed */
      try
        {
          prepare_generation (
            installed, installed.sample_rate_, installed.max_block_length_);
        }
      catch (...)
        {
          /* The nodes of the installed generation stay released, so it
           * must not process them: install a generation without nodes,
           * which completes a cycle when it starts */
          z_error (
            "failed to prepare the installed generation again, installing "
            "an empty generation");
          auto empty = std::make_unique<GraphGeneration> (
            FinalizedGraph{}, installed.sample_rate_,
            installed.max_block_length_);
          latest_generation_ = empty.get ();
          pending_.store (empty.release (), std::memory_order_release);
          install_pending_generation ();
          drain_retired_generations ();
        }
      throw;
    }

  install_pending_generation ();
  drain_retired_generations ();
}

void
GraphScheduler::drain_retired_generations ()
{
  auto * list = retired_head_.exchange (nullptr);
  if (list == nullptr)
    {
      return;
    }

  /* The generations of the list left the installed slot before the list
   * was taken above, so a thread that holds one of them is seen here */
  const auto is_in_list = [&] (const GraphGeneration * generation) {
    for (
      const auto * retired = list; retired != nullptr;
      retired = retired->next_retired_)
      {
        if (retired == generation)
          {
            return true;
          }
      }
    return false;
  };

  int tries = 0;
  while (installed_.any_hazard_pointer_matches (is_in_list))
    {
      /* warn every ~1s (10us per try) */
      if ((++tries % 100000) == 0) [[unlikely]]
        {
          z_warning (
            "still waiting for the graph threads to release the replaced "
            "generations");
        }
      std::this_thread::sleep_for (10us);
    }

  free_retired_list (list);
}

bool
GraphScheduler::wait_for_pending_generation_install (
  std::chrono::nanoseconds timeout)
{
  const auto deadline = std::chrono::steady_clock::now () + timeout;
  /* Poll as drain_retired_generations() does: a realtime thread installs
   * the generation and cannot signal a waiter */
  while (pending_.load (std::memory_order_acquire) != nullptr)
    {
      if (std::chrono::steady_clock::now () >= deadline)
        {
          return false;
        }
      std::this_thread::sleep_for (10us);
    }
  return true;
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
          auto thread =
            std::make_unique<GraphThread> (i, false, *this, thread_workgroup_);
          auto * hazard_pointer = &thread->generation_hazard_pointer ();
          /* Insert before registering: a throw from the insertion destroys
           * the thread, and its hazard pointer must not stay registered */
          thread_set_->threads_.insert (std::move (thread));
          installed_.register_hazard_pointer (*hazard_pointer);
        }

      /* and the main thread */
      thread_set_->main_thread_ =
        std::make_unique<GraphThread> (-1, true, *this, thread_workgroup_);
      installed_.register_hazard_pointer (
        thread_set_->main_thread_->generation_hazard_pointer ());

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
          thread->thread_started_ = true;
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
            else
              {
                thread->thread_started_ = true;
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

  /* The threads are started outside the visit: a failed start calls
   * terminate_threads(), which visits the thread set again, and a visit
   * cannot be nested in another visit of the same set */
  std::vector<GraphThread *> threads;
  threads.reserve (thread_set_->threads_.size ());
  thread_set_->threads_.cvisit_all ([&] (const auto &thread) {
    threads.push_back (thread.get ());
  });

  // start them sequentially
  for (const auto [index, thread] : threads | utils::views::enumerate)
    {
      start_thread (thread);

      // wait for this thread to initialize before starting the next one
      // this fixes an internal JUCE race condition on first thread construction
      while (idle_thread_cnt_.load () < static_cast<int> (index) + 1)
        {
          std::this_thread::sleep_for (10us);
        }
    }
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
    thread->wait_until_finished ();
  });
  if (thread_set_->main_thread_)
    {
      thread_set_->main_thread_->wait_until_finished ();
    }

  /* Clear threads only after all threads have been joined */
  thread_set_->threads_.cvisit_all ([&] (auto &thread) {
    installed_.unregister_hazard_pointer (thread->generation_hazard_pointer ());
  });
  if (thread_set_->main_thread_)
    {
      installed_.unregister_hazard_pointer (
        thread_set_->main_thread_->generation_hazard_pointer ());
    }
  thread_set_->threads_.clear ();
  thread_set_->main_thread_.reset ();
  thread_set_->num_threads_.store (0, std::memory_order_relaxed);

  /* Reset leftover idle counts from exited threads */
  idle_thread_cnt_.store (0, std::memory_order_relaxed);

  /* Drain wake-ups left from the terminated threads so they do not wake
   * a thread of the next start */
  while (trigger_sem_.wait (0))
    ;
  while (callback_start_sem_.wait (0))
    ;

  /* No thread is left that could touch a replaced generation */
  free_retired_list (retired_head_.exchange (nullptr));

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
  units::sample_u64_t                latency_preroll_frames_at_buffer_start,
  const dsp::ITransport             &transport,
  const dsp::TempoMap               &tempo_map) noexcept
{
  const bool was_in_progress
    [[maybe_unused]] = cycle_in_progress_.exchange (true);
  assert (!was_in_progress);
  time_nfo_ = time_nfo;
  time_nfo_.fork_join_executor_ = &fork_join_executor_;
  latency_preroll_frames_at_buffer_start_ =
    latency_preroll_frames_at_buffer_start;
  current_transport_ = transport;
  current_tempo_map_ = tempo_map;

  callback_start_sem_.signal ();
  {
#if defined(__has_feature) && __has_feature(realtime_sanitizer)
    __rtsan::ScopedDisabler d;
#endif
    callback_done_sem_.wait ();
  }

  cycle_in_progress_.store (false);
  current_transport_.reset ();
  current_tempo_map_.reset ();
}

GraphScheduler::~GraphScheduler ()
{
  /* Also frees the replaced generations */
  terminate_threads ();

  /* No thread is left: nothing references the pending and the installed
   * generations */
  free_generation (
    std::unique_ptr<GraphGeneration> (pending_.exchange (nullptr)));
  free_generation (std::unique_ptr<GraphGeneration> (installed_.load ()));
}

} // namespace zrythm::dsp::graph
