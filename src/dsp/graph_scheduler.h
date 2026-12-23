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
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

#include "dsp/fork_join_executor.h"
#include "dsp/graph_node.h"
#include "utils/hazard_slot.h"
#include "utils/rt_thread_id.h"
#include "utils/uuid_reference.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <moodycamel/lightweightsemaphore.h>

namespace zrythm::dsp::graph
{

class GraphThread;

/**
 * @brief One version of the graph as the threads process it.
 *
 * A generation owns its graph, its trigger queue and the number of
 * terminal nodes left to process in the current cycle.
 */
struct GraphGeneration;

/**
 * @brief Runs processing cycles of a graph on a set of threads.
 *
 * The threads process one generation at a time. A new generation is
 * published with publish_generation() and installed by
 * install_pending_generation(), which the thread that starts cycles
 * calls between cycles, so a running cycle finishes on the generation it
 * started with. A replaced generation is retired, and
 * drain_retired_generations() frees it once no thread touches it.
 *
 * A generation is live from its preparation until it is freed. The
 * scheduler keeps the live generations in a list that only the control
 * threads access: an installation, which moves a generation from the
 * pending slot to the installed slot, does not change which processables
 * are prepared. A processable is prepared once per format (a sample rate
 * and a block length): a generation published while a live one holds the
 * processable prepared for the same format does not prepare it again.
 * The processable is released when the last live generation that holds
 * it is freed.
 *
 * A generation holds a reference on each of its processables, from its
 * preparation until it is freed. A processable that its owners drop
 * therefore stays alive while a live generation holds it, and it is
 * deleted when the reference of the last one is released, on the main
 * thread. The initial processor is owned by the graph and gets no
 * reference.
 *
 * publish_generation(), replace_generation_while_suspended(),
 * drain_retired_generations(), start_threads() and terminate_threads()
 * run on control threads, one call at a time, and never on a graph
 * thread. Cycles may run while they do, except where a function states
 * otherwise.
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
   * @brief Returns a reference on a processable of a graph.
   *
   * The scheduler holds the reference from the preparation of the
   * processable until the generation that holds it is freed, and calls
   * the function on the main thread only.
   *
   * @throw Whatever the function throws when it cannot return a
   * reference. The scheduler then handles the processable as one whose
   * preparation threw (see @ref publish_generation()).
   */
  using TakeReferenceFunc =
    std::function<utils::UuidReference (graph::IProcessable &)>;

  /**
   * @brief Construct a new Graph Scheduler.
   *
   * The scheduler starts with an empty generation installed.
   *
   * @param take_reference Returns a reference on a processable, see @ref
   * TakeReferenceFunc.
   * @param run_on_main_thread_func Runs a function on the main thread and
   * returns when the function returned. The scheduler prepares and
   * releases processables and takes and releases references through it.
   * @param sample_rate Sample rate.
   * @param max_block_length Maximum block length @ref run_cycle() is expected
   * to be called with.
   * @param realtime_threads Whether to use threads with realtime privileges.
   * @param thread_workgroup Optional workgroup (used on Mac).
   */
  GraphScheduler (
    TakeReferenceFunc                   take_reference,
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
   * @brief Prepares @p graph for processing and publishes it as the next
   * generation.
   *
   * A processable that a live generation holds prepared for the same
   * format stays as it is. Every other processable of @p graph is prepared
   * through the function given to the constructor, and the latencies of
   * the graph are updated. Cycles may run while this function runs; the
   * generation is installed by @ref install_pending_generation(). A
   * generation published earlier that was not installed yet is discarded
   * and freed.
   *
   * The generations that were replaced before this call are freed first,
   * as in @ref drain_retired_generations().
   *
   * @pre A processable of @p graph that a live generation holds prepared
   * is prepared for @p sample_rate and @p max_block_length. A processable
   * is prepared for one format at a time: to change the format, use @ref
   * replace_generation_while_suspended(). An assertion checks this
   * precondition in debug builds.
   *
   * If preparing a processable throws, or @ref TakeReferenceFunc throws
   * for one, the exception propagates. The processables prepared before
   * the throw are released, the references taken before it are released,
   * the new generation is discarded, and the installed generation stays
   * installed.
   *
   * @param graph Graph to publish. It owns no nodes afterwards.
   * @param sample_rate The sample rate to prepare the nodes for.
   * @param max_block_length The block length to prepare the nodes for.
   */
  void publish_generation (
    FinalizedGraph     &&graph,
    units::sample_rate_t sample_rate,
    units::sample_u32_t  max_block_length) [[clang::blocking]];

  /**
   * @brief Publishes a copy of the latest generation with the latencies
   * read again from the processables.
   *
   * For latencies that processables reported since the latest generation
   * was published. The latest generation is the pending one, or else the
   * installed one. The copy has its nodes, edges and wiring records, is
   * prepared for the same format, and prepares nothing again. Its
   * latencies are those of a graph finalized with the latencies the
   * processables report now. The copy is installed by @ref
   * install_pending_generation(). The installed generation is not
   * modified.
   *
   * The generations that were replaced before this call are freed first,
   * as in @ref drain_retired_generations().
   *
   * Cycles may run while this function runs. It allocates, so it must not
   * run on a graph thread.
   *
   * @throw std::bad_alloc when the copy cannot be allocated.
   */
  void publish_generation_with_updated_latencies () [[clang::blocking]];

  /**
   * @brief Replaces the installed generation while no cycle runs.
   *
   * Frees the generations that were replaced and not freed yet, and a
   * generation that waits for its installation. Releases the resources of
   * each processable of the installed generation, then publishes @p graph
   * and installs it at once. The replaced generation is freed before this
   * function returns. A processable that is in the installed generation
   * or in a freed one and in @p graph has its resources released before
   * it is prepared again.
   *
   * If preparing a processable throws, or @ref TakeReferenceFunc throws
   * for one, the exception propagates and the installed generation is
   * prepared again. If that fails as well, a generation without nodes is
   * installed and the exception propagates.
   *
   * @pre No cycle runs and none starts during this call.
   *
   * @param graph Graph to install. It owns no nodes afterwards.
   * @param sample_rate The sample rate to prepare the nodes for.
   * @param max_block_length The block length to prepare the nodes for.
   */
  void replace_generation_while_suspended (
    FinalizedGraph     &&graph,
    units::sample_rate_t sample_rate,
    units::sample_u32_t  max_block_length) [[clang::blocking]];

  /**
   * @brief Frees the generations that were replaced.
   *
   * Releases the resources of the processables that no live generation
   * holds prepared at that point, unless they were released already, then
   * the references of the generations on their processables, and frees
   * the generations. A processable whose last reference it was is deleted
   * then. A generation is freed only once no graph thread
   * touches it: a thread that looked for work when the generation
   * was replaced may still be reading its trigger queue. This function
   * therefore waits until every graph thread touches another generation or
   * waits for work. A running cycle delays it by at most its own duration.
   *
   * May run while cycles run. It allocates and sleeps, so it must not run
   * on a graph thread.
   */
  void drain_retired_generations () [[clang::blocking]];

  /**
   * @brief Returns whether a generation waits for its installation.
   *
   * True after @ref publish_generation() until @ref
   * install_pending_generation() installs it.
   */
  [[nodiscard]] bool
  has_pending_generation () const noexcept [[clang::nonblocking]]
  {
    return pending_.load (std::memory_order_acquire) != nullptr;
  }

  /**
   * @brief Returns whether a replaced generation waits to be freed.
   *
   * True after @ref install_pending_generation() replaced a generation
   * until @ref drain_retired_generations() freed it.
   */
  [[nodiscard]] bool
  has_retired_generations () const noexcept [[clang::nonblocking]]
  {
    return retired_head_.load (std::memory_order_acquire) != nullptr;
  }

  /**
   * Starts the threads that will be processing the graph.
   *
   * The worker threads are started one at a time, each one after the
   * previous one is idle, then the main thread and the fork-join executor.
   *
   * @param num_threads Number of threads to use. If not set, uses an
   * appropriate number based on the number of cores. If set, the number will
   * be clamped to reasonable bounds.
   *
   * @throw ZrythmException on failure. The threads created until then are
   * terminated before the exception propagates.
   */
  void start_threads (std::optional<int> num_threads = std::nullopt)
    [[clang::blocking]];

  /**
   * @brief Tells all threads to terminate and waits until they exited.
   *
   * Also frees the generations that were replaced.
   *
   * Also valid when only some of the threads were created or started,
   * or none were.
   */
  void terminate_threads () [[clang::blocking]];

  /**
   * @brief The graph of the installed generation.
   *
   * A reference into it becomes invalid when the generation is freed: by a
   * call to @ref install_pending_generation() followed by @ref
   * drain_retired_generations(), or by @ref
   * replace_generation_while_suspended(), @ref terminate_threads() or the
   * destructor. It must not be kept across a call that may install another
   * generation.
   */
  FinalizedGraph &get_installed_graph () noexcept [[clang::nonblocking]];

  /**
   * @brief Installs the generation published last, if any.
   *
   * The thread that starts cycles calls it before it reads from the
   * installed graph and before it starts a cycle, with no cycle running:
   * the cycles that start next run the installed generation. A cycle
   * that starts without this call runs the generation installed before.
   * The replaced generation is put on the list of retired generations.
   *
   * @pre No cycle runs and none starts during this call.
   */
  void install_pending_generation () noexcept [[clang::nonblocking]];

  /**
   * @brief To be called repeatedly by a system audio callback thread.
   *
   * The cycle runs on the generation installed when it starts. A
   * published generation runs from the cycles that start after @ref
   * install_pending_generation(). Returns when the cycle is complete.
   *
   * @param time_nfo The chunk to process. Its buffer offset places it in
   * a buffer that can hold several cycles, one per chunk
   * @param latency_preroll_frames_at_buffer_start The latency preroll
   * frames left before the first chunk of that buffer. All the cycles
   * of one buffer get this number.
   * @param transport Transport state for this cycle
   * @param tempo_map Tempo map for this cycle
   */
  void run_cycle (
    dsp::graph::ProcessBlockInfo time_nfo,
    units::sample_u64_t          latency_preroll_frames_at_buffer_start,
    const dsp::ITransport       &transport,
    const dsp::TempoMap         &tempo_map) noexcept [[clang::nonblocking]];

  /**
   * @brief Returns whether the given thread is one of the graph threads.
   */
  bool contains_thread (RTThreadId::IdType thread_id);

  auto get_time_nfo () const { return time_nfo_; }
  auto get_latency_preroll_frames_at_buffer_start () const
  {
    return latency_preroll_frames_at_buffer_start_;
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
   * @brief The generation the threads process.
   *
   * Never null.
   */
  GraphGeneration &
  installed_generation () const noexcept [[clang::nonblocking]];

  /**
   * @brief The generation @p thread may touch from now on.
   *
   * The generation is the installed one, and it stays alive until @p
   * thread takes another generation or waits for work.
   */
  GraphGeneration &
  installed_generation_for (GraphThread &thread) noexcept [[clang::nonblocking]];

  /**
   * @brief Takes a node from the trigger queue.
   *
   * @param thread The calling thread.
   * @param node Receives the node when one is available.
   * @return Whether a node was taken.
   */
  [[gnu::hot]] bool
  try_pop_node (GraphThread &thread, GraphNode *&node) noexcept
    [[clang::nonblocking]];

  /**
   * @brief Queues a runnable node without waking a worker.
   *
   * @ref wake_workers_for() sends the wake-ups for the queued nodes.
   *
   * @param thread The calling thread.
   * @param node The node to queue.
   */
  [[gnu::hot]] void push_node (GraphThread &thread, GraphNode &node) noexcept
    [[clang::nonblocking]];

  /**
   * @brief Wakes up to @p queued_nodes idle workers, one per node.
   *
   * @pre The nodes were queued with @ref push_node() before this call.
   */
  [[gnu::hot]] void
  wake_workers_for (int queued_nodes) noexcept [[clang::nonblocking]];

  /**
   * @brief Lowers the reference count of every node @p node feeds.
   *
   * The first node that becomes ready is returned for the calling thread
   * to run next. The others are queued, with at most one wake-up for each.
   *
   * @param thread The calling thread.
   * @param node The node that was processed.
   * @return The node for the calling thread to run next, or null if no
   * child becomes ready.
   */
  [[gnu::hot]] GraphNode *
  trigger_feeds (GraphThread &thread, GraphNode &node) noexcept
    [[clang::nonblocking]];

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
  pop_node_or_sleep (GraphThread &thread) noexcept [[clang::nonblocking]];

  /**
   * @brief Counts a terminal node of the installed generation as
   * processed.
   *
   * @param thread The thread that processed the node.
   * @return Whether it was the last one of the cycle.
   */
  bool
  count_terminal_node (GraphThread &thread) noexcept [[clang::nonblocking]];

  /**
   * @brief Starts a cycle on the installed generation.
   *
   * Queues every trigger node and wakes up to one idle worker for each
   * trigger node beyond the first. The calling thread runs one trigger
   * node itself.
   *
   * @param thread The thread that starts the cycle.
   * @return Whether the cycle has a node to run. A cycle on a graph
   * without trigger nodes is complete when the function returns.
   */
  bool start_cycle (GraphThread &thread) noexcept [[clang::nonblocking]];

  /**
   * @brief Puts @p generation on the list of retired generations.
   */
  void retire_generation (GraphGeneration &generation) noexcept
    [[clang::nonblocking]];

  /**
   * @brief Prepares each processable of @p generation that is not prepared
   * yet for @p sample_rate and @p max_block_length, once, takes a
   * reference on each processable of @p generation (see @ref
   * TakeReferenceFunc), then updates the latencies of its graph.
   *
   * A generation that holds references already keeps them until the new
   * ones are taken.
   *
   * @throw Whatever preparing a processable or taking a reference throws.
   * The processables prepared before the throw are released, then the
   * references taken before it.
   */
  void prepare_generation (
    GraphGeneration     &generation,
    units::sample_rate_t sample_rate,
    units::sample_u32_t  max_block_length) [[clang::blocking]];

  /**
   * @brief Releases the resources of each processable of @p generation
   * that no other live generation holds prepared, once.
   *
   * The references of @p generation stay.
   *
   * @param generation The generation whose nodes are released.
   */
  void
  release_generation_nodes (GraphGeneration &generation) [[clang::blocking]];

  /**
   * @brief Releases the references of the generations @p generations on
   * their processables.
   *
   * Runs after the nodes of the generations were released. A processable
   * whose last reference it was is deleted, on the main thread.
   */
  void release_references (std::span<GraphGeneration * const> generations)
    [[clang::blocking]];

  /**
   * @brief Releases the resources of the processables of @p generation
   * unless they were released already, then the references of @p
   * generation, then frees @p generation.
   *
   * Does nothing when @p generation is null.
   */
  void free_generation (std::unique_ptr<GraphGeneration> generation)
    [[clang::blocking]];

  /**
   * @brief Releases the resources of each processable of the generations
   * of a list joined by their next retired generation, then the
   * references of the generations, then frees them.
   *
   * A processable that only generations of the list hold prepared is
   * released once. A generation that released its nodes already is left
   * as it is.
   *
   * @pre No graph thread touches a generation of the list.
   */
  void free_retired_list (GraphGeneration * list) [[clang::blocking]];

  /**
   * @brief Releases the resources of each processable of the generations
   * @p being_released that no other live generation holds prepared,
   * once.
   *
   * The generations of @p being_released do not count as live for each
   * other. Each one that released its nodes already is left as it is.
   * The references of the generations stay.
   */
  void release_nodes (std::span<GraphGeneration * const> being_released)
    [[clang::blocking]];

private:
  /** The sample rate and the block length a processable is prepared for. */
  using ProcessingFormat = std::pair<units::sample_rate_t, units::sample_u32_t>;

  /**
   * @brief The processables that the live generations hold prepared, with
   * the format of each.
   *
   * The live generations are the prepared ones that were not freed yet
   * (see @ref live_generations_). A generation that released its nodes
   * holds nothing prepared, and neither does one that is being released
   * (@p being_released).
   */
  std::unordered_map<const IProcessable *, ProcessingFormat>
  prepared_processables (
    std::span<const GraphGeneration * const> being_released) const;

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
   * @brief The latency preroll frames left before the first chunk of the
   * buffer of the current cycle (see @ref run_cycle()).
   */
  units::sample_u64_t latency_preroll_frames_at_buffer_start_;

  /** Whether a cycle is running. Assertions in @ref run_cycle() and @ref
   * replace_generation_while_suspended() check it. */
  std::atomic<bool> cycle_in_progress_{ false };

  /** Synchronization with main process callback. */
  moodycamel::LightweightSemaphore callback_start_sem_{ 0 };
  moodycamel::LightweightSemaphore callback_done_sem_{ 0 };

  /** Number of threads waiting for work. */
  std::atomic<int> idle_thread_cnt_ = 0;

  /**
   * @brief Wakes a worker that sleeps in @ref pop_node_or_sleep.
   *
   * Waits do not spin: a worker with no work sleeps immediately.
   */
  // Not a std::counting_semaphore due to issues on MSVC/Windows.
  moodycamel::LightweightSemaphore trigger_sem_{ 0, 0 };

  /**
   * @brief The slot of the generation the threads process.
   *
   * Holds a generation from the constructor on. Each graph thread holds
   * the generation it touches through its hazard pointer.
   */
  utils::HazardSlot<GraphGeneration> installed_;

  /** The generation that @ref install_pending_generation() installs. */
  std::atomic<GraphGeneration *> pending_{ nullptr };

  /** First of the generations that were replaced and not freed yet. */
  std::atomic<GraphGeneration *> retired_head_{ nullptr };

  /**
   * @brief The generations that were prepared and are not freed yet.
   *
   * A generation is added when its preparation ends and is removed before
   * it is freed. Only the control threads access the list, one at a time.
   */
  std::vector<GraphGeneration *> live_generations_{};

  /**
   * @brief The generation published last.
   *
   * It is the pending one, or else the installed one. Only the control
   * threads access it, one at a time.
   */
  GraphGeneration * latest_generation_{ nullptr };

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

  TakeReferenceFunc take_reference_func_;

  RunOnMainThreadFunc run_on_main_thread_func_;
};

} // namespace zrythm::dsp::graph
