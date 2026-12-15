// SPDX-FileCopyrightText: © 2019-2021, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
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
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * ---
 */

#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

#include "dsp/fork_join_executor.h"
#include "dsp/graph_node.h"
#include "utils/rt_thread_id.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <moodycamel/lightweightsemaphore.h>
#include <rigtorp/MPMCQueue.h>

namespace zrythm::dsp::graph
{

class GraphThread;

/**
 * @brief Manages the scheduling and execution of a graph of DSP nodes.
 *
 * The GraphScheduler class is responsible for managing the lifecycle of the
 * graph nodes, including starting and terminating the processing threads,
 * triggering the processing of nodes, and coordinating the overall execution
 * of the graph.
 *
 * The class provides methods to rechain the graph nodes, start and terminate
 * the processing threads, and run a processing cycle. It also includes
 * various internal data structures and synchronization primitives to
 * facilitate the efficient parallel processing of the graph.
 *
 * TODO: investigate work contracts as a replacement of task queues:
 * https://github.com/buildingcpp/work_contract
 */
class GraphScheduler
{
  friend class GraphThread;
  static constexpr int MAX_GRAPH_THREADS = 128;

public:
  /**
   * @brief Request for a function to run on the main thread (blocking).
   */
  using RunOnMainThreadFunc = std::function<void (std::function<void ()>)>;

  /**
   * @brief Construct a new Graph Scheduler.
   *
   * @param sample_rate Sample rate.
   * @param max_block_length Maximum block length @ref run_cycle() is expected
   * to be called with.
   * @param realtime_threads Whether to use threads with realtime privileges.
   * @param thread_workgroup Optional workgroup (used on Mac).
   */
  GraphScheduler (
    RunOnMainThreadFunc                 run_on_main_thread_func,
    units::sample_rate_t                sample_rate,
    units::sample_u32_t                 max_block_length,
    bool                                realtime_threads = true,
    std::optional<juce::AudioWorkgroup> thread_workgroup = std::nullopt);
  // copy/move don't make sense here
  GraphScheduler (const GraphScheduler &) = delete;
  GraphScheduler &operator= (const GraphScheduler &) = delete;
  GraphScheduler (GraphScheduler &&) = delete;
  GraphScheduler &operator= (GraphScheduler &&) = delete;
  ~GraphScheduler ();

  /**
   * @brief Takes ownership of the given finalized graph and prepares it
   * for processing.
   *
   * @pre Processing is suspended: no @ref run_cycle(), @ref start_threads()
   * or @ref terminate_threads() runs during this call.
   *
   * If preparing the new graph throws, the exception propagates after the
   * worker threads were resumed. The new graph then stays installed with
   * the nodes prepared so far, and the scheduler accepts another rechain
   * or @ref terminate_threads().
   *
   * @warning Nodes in the graph are expected to be unique for their
   * IProcessable's. This means that an IProcessable-derived object may not be
   * in more than one graph at a time, otherwise @ref release_node_resources()
   * may be called while another graph is using them. FIXME: alleviate this
   * but passing the graph to prepare_for_processing/release_resources and
   * having each processable have a separate cache per graph.
   *
   * @param graph Finalized graph to rechain from.
   * @param sample_rate The current sample rate to prepare the nodes for.
   * @param block_length The current block length to prepare the nodes for.
   */
  void rechain_from_finalized_graph (
    FinalizedGraph     &&graph,
    units::sample_rate_t sample_rate,
    units::sample_u32_t  max_block_length);

  /**
   * Starts the threads that will be processing the graph.
   *
   * @param num_threads Number of threads to use. If not set, uses an
   * appropriate number based on the number of cores. If set, the number will
   * be clamped to reasonable bounds.
   * @throw ZrythmException on failure.
   */
  void start_threads (std::optional<int> num_threads = std::nullopt);

  /**
   * @brief Tells all threads to terminate and waits until they exited.
   *
   * Also valid when only some of the threads were created or started,
   * or none were.
   */
  void terminate_threads ();

  auto &get_nodes () { return finalized_graph_; }

  /**
   * @brief To be called repeatedly by a system audio callback thread.
   *
   * @param time_nfo
   * @param remaining_preroll_frames
   * @param transport Transport state for this cycle
   * @param tempo_map Tempo map for this cycle
   */
  void run_cycle (
    dsp::graph::ProcessBlockInfo time_nfo,
    units::sample_u64_t          remaining_preroll_frames,
    const dsp::ITransport       &transport,
    const dsp::TempoMap         &tempo_map);

  /**
   * @brief Returns whether the given thread is one of the graph threads.
   */
  bool contains_thread (RTThreadId::IdType thread_id);

  auto get_time_nfo () const { return time_nfo_; }
  auto get_remaining_preroll_frames () const
  {
    return remaining_preroll_frames_;
  }

  /**
   * @brief Returns the ITransport instance to be used in this cycle.
   *
   * To be called during processing for example by GraphNode's.
   * @return auto&
   */
  auto &get_transport_for_this_cycle () const
  {
    assert (current_transport_.has_value ());
    return current_transport_->get ();
  }

  /**
   * @brief Returns the TempoMap instance to be used in this cycle.
   *
   * To be called during processing for example by GraphNode's.
   * @return auto&
   */
  auto &get_tempo_map_for_this_cycle () const
  {
    assert (current_tempo_map_.has_value ());
    return current_tempo_map_->get ();
  }

private:
  /**
   * @brief Takes a node from the trigger queue.
   *
   * @param node Receives the node when one is available.
   * @return Whether a node was taken.
   */
  [[gnu::hot]] bool try_pop_node (GraphNode *&node) noexcept;

  /**
   * @brief Queues a runnable node without waking a worker.
   *
   * @ref wake_workers_for() sends the wake-ups for the queued nodes.
   */
  [[gnu::hot]] void push_node (GraphNode &node);

  /**
   * @brief Wakes up to @p queued_nodes idle workers, one per node.
   *
   * @pre The nodes were queued with @ref push_node() before this call.
   */
  [[gnu::hot]] void wake_workers_for (int queued_nodes) noexcept;

  /**
   * @brief Lowers the reference count of every node @p node feeds.
   *
   * The first node that becomes ready is returned for the calling thread
   * to run next. The others are queued, with at most one wake-up for each.
   *
   * @return The node for the calling thread to run next, or null if no
   * child becomes ready.
   */
  [[gnu::hot]] GraphNode * trigger_feeds (GraphNode &node);

  /**
   * @brief Takes the next runnable node, sleeping until one arrives.
   *
   * Counts the calling thread as idle while it waits (see @ref
   * idle_thread_cnt_).
   *
   * @param thread The calling thread. The wait ends when this thread is
   * asked to exit.
   * @return A runnable node, or null when @p thread was asked to exit.
   */
  [[gnu::hot]] GraphNode *
  pop_node_or_sleep (const GraphThread &thread) noexcept;

  /**
   * @brief Ends a rechain pause.
   *
   * Wakes the workers parked in @ref pop_node_or_sleep() and waits until
   * each of them left the pause, so that @ref paused_thread_cnt_ is zero
   * when this returns.
   *
   * @param worker_count The number of parked workers.
   */
  void resume_parked_workers (int worker_count) noexcept;

  /**
   * @brief Starts a cycle of the current graph.
   *
   * Queues every trigger node and wakes up to one idle worker for each
   * trigger node beyond the first. The calling thread runs one trigger
   * node itself.
   */
  void start_cycle ();

  /**
   * @brief Called before calling run_cycle() to make sure each node has
   * its buffers ready.
   */
  void prepare_nodes_for_processing ();

  /**
   * @brief Called when processing is finished (in this destructor) to clean up
   * resources allocated by @ref prepare_for_processing().
   */
  void release_node_resources ();

private:
  struct ThreadSet;
  std::unique_ptr<ThreadSet> thread_set_;
  [[nodiscard]] size_t num_threads () const noexcept [[clang::nonblocking]];

  /**
   * @brief Time info for the current process cycle.
   */
  dsp::graph::ProcessBlockInfo time_nfo_;

  /**
   * @brief Transport for the current process cycle.
   */
  std::optional<std::reference_wrapper<const dsp::ITransport>> current_transport_;

  /**
   * @brief TempoMap for the current process cycle.
   */
  std::optional<std::reference_wrapper<const dsp::TempoMap>> current_tempo_map_;

  /**
   * @brief Number of preroll frames remaining in the current process cycle.
   */
  units::sample_u64_t remaining_preroll_frames_;

  /** Synchronization with main process callback. */
  moodycamel::LightweightSemaphore callback_start_sem_{ 0 };
  moodycamel::LightweightSemaphore callback_done_sem_{ 0 };

  /** Number of threads waiting for work. */
  std::atomic<int> idle_thread_cnt_ = 0;

  /**
   * @brief Set while @ref rechain_from_finalized_graph() replaces the
   * trigger queue.
   *
   * Idle workers that see this park on @ref rechain_sem_ and are counted
   * in @ref paused_thread_cnt_ until the new queue is in place.
   */
  std::atomic<bool> rechain_pending_{ false };

  /** Number of idle workers parked while a rechain is in progress. */
  std::atomic<int> paused_thread_cnt_ = 0;

  /**
   * @brief Allows parked workers to resume after a rechain.
   *
   * Workers wait on it while @ref rechain_pending_ is set. The waits do
   * not spin.
   */
  moodycamel::LightweightSemaphore rechain_sem_{ 0, 0 };

  /**
   * @brief Wakes a worker that sleeps in @ref pop_node_or_sleep.
   *
   * Waits do not spin: a worker with no work sleeps immediately.
   */
  // Not a std::counting_semaphore due to issues on MSVC/Windows.
  moodycamel::LightweightSemaphore trigger_sem_{ 0, 0 };

  using TriggerQueue = rigtorp::MPMCQueue<GraphNode *>;

  /** Queue containing nodes that can be processed. */
  std::unique_ptr<TriggerQueue> trigger_queue_{
    std::make_unique<TriggerQueue> (8)
  };

  /**
   * @brief The finalized graph currently being processed.
   */
  FinalizedGraph finalized_graph_;

  /** Remaining unprocessed terminal nodes in this cycle. */
  std::atomic<int> terminal_refcnt_ = 0;

  /**
   * @brief If this contains a value, realtime threads will be created with
   * these options, otherwise default options will be used.
   */
  std::optional<juce::Thread::RealtimeOptions> realtime_thread_options_;

  /** Audio workgroup for threads. */
  std::optional<juce::AudioWorkgroup> thread_workgroup_;

  /**
   * @brief Fork-join executor for intra-node parallel work.
   *
   * Started/stopped together with the graph threads (@ref start_threads /
   * @ref terminate_threads) with as many workers as there are graph worker
   * threads, and handed to nodes each cycle via
   * @ref ProcessBlockInfo::fork_join_executor_. Its workers are separate
   * from the graph workers so that a graph worker blocked in exec() never
   * consumes the threads its tasks run on.
   */
  ForkJoinExecutor fork_join_executor_;

  units::sample_rate_t sample_rate_;
  units::sample_u32_t  max_block_length_;

  RunOnMainThreadFunc run_on_main_thread_func_;
};

} // namespace zrythm::dsp::graph
