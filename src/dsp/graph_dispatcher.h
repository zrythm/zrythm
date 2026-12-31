// SPDX-FileCopyrightText: © 2019-2021, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <thread>

#include "dsp/graph_builder.h"
#include "dsp/graph_scheduler.h"
#include "dsp/hardware_audio_interface.h"
#include "utils/rt_thread_id.h"

#include <juce_audio_basics/juce_audio_basics.h>

namespace zrythm::dsp
{

/**
 * @brief How long the main thread waits before it checks again whether
 * a published graph was installed, so that the graph it replaced can be
 * freed.
 */
inline constexpr std::chrono::nanoseconds kDrainRecheckInterval{
  std::chrono::milliseconds (16)
};

/**
 * @brief The DspGraphDispatcher class manages the processing graph for the
 * audio engine.
 *
 * The DspGraphDispatcher class is responsible for maintaining the active
 * processing graph, handling graph rebuilds and latency updates, and
 * managing the processing cycle. It provides methods for starting a new
 * processing cycle, retrieving the maximum playback latency, and checking
 * the current processing thread.
 */
class DspGraphDispatcher final
{
public:
  using RunFunctionWithEngineLock = std::function<void (std::function<void ()>)>;

  /**
   * @brief Returns the terminal processables of @p graph, the nodes that
   * pruning keeps.
   *
   * Every returned processable must have a node in @p graph.
   */
  using TerminalProcessablesProvider =
    std::function<std::span<graph::IProcessable *> (const graph::Graph &)>;

  /**
   * @brief Posts a function to the main thread and returns at once.
   *
   * The function runs later on the main thread, the thread the
   * dispatcher is constructed, used and destroyed on. With a delay of
   * zero it runs on the next pass of the event loop. With a delay it
   * runs once the delay passed.
   */
  using PostToMainThreadFunc =
    std::function<void (std::function<void ()>, std::chrono::nanoseconds delay)>;

  /**
   * @param take_reference Returns a reference on a processable of the
   * graph. The scheduler holds it while a generation holds the processable
   * (see graph::GraphScheduler::TakeReferenceFunc).
   * @param run_on_main_thread Runs a function on the main thread and
   * returns when the function returned.
   * @param post_to_main_thread Posts a function to the main thread, see
   * @ref PostToMainThreadFunc.
   */
  DspGraphDispatcher (
    std::unique_ptr<graph::IGraphBuilder>      graph_builder,
    TerminalProcessablesProvider               terminal_processables_provider,
    const IHardwareAudioInterface             &hw_interface,
    RunFunctionWithEngineLock                  run_function_with_engine_lock,
    graph::GraphScheduler::RunOnMainThreadFunc run_on_main_thread,
    graph::GraphScheduler::TakeReferenceFunc   take_reference,
    PostToMainThreadFunc                       post_to_main_thread,
    std::optional<juce::AudioWorkgroup>        workgroup = std::nullopt);

  ~DspGraphDispatcher ();

  // copy/move don't make sense here
  DspGraphDispatcher (const DspGraphDispatcher &) = delete;
  DspGraphDispatcher &operator= (const DspGraphDispatcher &) = delete;
  DspGraphDispatcher (DspGraphDispatcher &&) = delete;
  DspGraphDispatcher &operator= (DspGraphDispatcher &&) = delete;

  /**
   * @brief Builds the processing graph again from the project and
   * publishes it.
   *
   * Processing keeps running: no engine lock is taken. Every processable
   * of the new graph that no live generation holds prepared is prepared,
   * and the engine installs the new graph before it reads from the graph
   * and starts the cycles of a buffer (see @ref
   * install_published_graph()). A cycle that runs when this function
   * returns finishes on the graph it started with. This function posts a
   * drain to the main thread. The drain frees the replaced graph after
   * the first cycle that installs the new graph, whenever that cycle
   * runs. While no cycle runs, the main thread checks again every
   * @ref kDrainRecheckInterval.
   *
   * Non-reentrant (main thread only): a request arriving while a rebuild,
   * a latency update or a drain of the replaced graphs is in progress is
   * never run inline. The engine processing lock is not recursive: a
   * suspended rebuild that runs inside a suspended rebuild in progress
   * takes the lock a second time, which aborts the process.
   *
   * A rebuild that publishes and is requested during a rebuild needs
   * nothing more: the rebuild that runs reads the project as it is when
   * it builds. One that installs while processing is suspended runs once
   * the rebuild in progress finished, because it prepares every node
   * again. A rebuild requested during a latency update or a drain runs
   * once that finished.
   *
   * A latency update requested during a rebuild needs nothing more: the
   * rebuild reads the latency of every node. One requested during a
   * drain runs once the drain finished.
   */
  void rebuild_graph () [[clang::blocking]];

  /**
   * @brief Builds the processing graph again and installs it while no
   * cycle runs.
   *
   * @pre The preparation of a processable of the installed graph changed,
   * so every node must be released and prepared again: for example the
   * port layout of a plugin, or resources that a renderer released.
   *
   * This function takes the engine lock, releases the resources of every
   * processable of the installed graph, prepares every processable of the
   * new graph and installs it before it returns.
   *
   * Non-reentrant (main thread only), see @ref rebuild_graph().
   */
  void rebuild_graph_while_suspended () [[clang::blocking]];

  /**
   * @brief Publishes a copy of the latest graph generation with the
   * latencies read again from the processables.
   *
   * For a playback latency that a processable reported in the meantime.
   * Processing is not paused: the engine installs the copy before the
   * cycles of a buffer, and the installed generation is not modified.
   *
   * Does nothing before the first rebuild: that rebuild reads the latency
   * of every node. Non-reentrant (main thread only): a request arriving
   * while an update is in progress is handled as @ref rebuild_graph()
   * documents.
   */
  void update_latencies () [[clang::blocking]];

  /**
   * @brief Installs the graph published by @ref rebuild_graph() or @ref
   * update_latencies(), if any.
   *
   * The engine calls it once before it reads from the graph and starts
   * the cycles of a buffer, and before a cycle it starts elsewhere, with
   * no cycle running: the cycles that start next run the installed
   * graph. A cycle that starts without this call runs the graph installed
   * before.
   */
  void install_published_graph () noexcept [[clang::nonblocking]];

  /**
   * @brief Releases the resources of the processables of the installed
   * graph and installs a graph without nodes.
   *
   * Nothing is read from the project, so this is safe to call during
   * shutdown when external state (providers, selections) may already be
   * destroyed.
   */
  void clear_graph () [[clang::blocking]];

  /**
   * Starts a new cycle on the installed graph. Call @ref
   * install_published_graph() first to run the graph published last.
   *
   * @param realtime_context Whether this is called in a realtime context.
   * @param latency_preroll_frames_at_buffer_start The latency preroll
   * frames left before the first chunk of the buffer. A buffer can hold
   * several cycles, one per chunk, and each of them gets this number.
   * @param tempo_map Tempo map for this cycle.
   */
  void start_cycle (
    const dsp::ITransport       &current_transport_state,
    dsp::graph::ProcessBlockInfo time_nfo,
    units::sample_u64_t          latency_preroll_frames_at_buffer_start,
    bool                         realtime_context,
    const dsp::TempoMap         &tempo_map) noexcept [[clang::nonblocking]];

  /**
   * @brief Returns the max playback latency of the trigger nodes of the
   * installed graph.
   *
   * The thread that starts cycles calls @ref install_published_graph()
   * before, so the value belongs to the graph that runs the next cycles.
   */
  units::sample_u32_t get_max_route_playback_latency ();

  /**
   * Returns whether this is the thread that kicks off processing (thread that
   * calls router_start_cycle()).
   */
  [[nodiscard, gnu::hot]] bool is_processing_kickoff_thread () const
  {
    return process_kickoff_thread_.has_value ()
             ? current_thread_id.get () == process_kickoff_thread_.value ()
             : false;
  }

  /**
   * Returns if the current thread is a processing thread.
   */
  [[nodiscard, gnu::hot]] bool is_processing_thread () const
  {
    /* this is called too often so use this optimization */
    static thread_local bool have_result = false;
    static thread_local bool is_processing_thread = false;

    if (have_result) [[likely]]
      {
        return is_processing_thread;
      }

    if (!scheduler_) [[unlikely]]
      {
        have_result = false;
        is_processing_thread = false;
        return false;
      }

    if (scheduler_->contains_thread (current_thread_id.get ()))
      {
        is_processing_thread = true;
        have_result = true;
        return true;
      }

    have_result = true;
    is_processing_thread = false;
    return false;
  }

  /**
   * @brief Accessor for currently active trigger nodes.
   *
   * The nodes belong to the installed generation: call @ref
   * install_published_graph() before, so they are the nodes of the graph
   * the next cycles run.
   *
   * @note The reference becomes invalid when another generation is
   * installed and the replaced one is freed.
   */
  auto &current_trigger_nodes () const
  {
    return scheduler_->get_installed_graph ().trigger_nodes ();
  }

private:
  /**
   * @brief Global cycle pre-processing logic that does not require rebuilding
   * the graph.
   *
   * Some examples of what could go here:
   * 1. live piano-roll keys
   * 2. transport (start/stop/seek/loop/tempo)
   * 3. global panic
   * 4. external clock/time-sig
   * 5. one-shot automation jumps
   *
   * Everything else (plugins, clips, faders) lives inside the graph.
   *
   * @param time_nfo Current cycle time info.
   */
  static void preprocess_at_start_of_cycle (
    const dsp::graph::ProcessBlockInfo &time_nfo) noexcept
    [[clang::nonblocking]];

  /** @brief How a rebuild installs the new graph. */
  enum class RebuildMode : std::uint8_t
  {
    /** Publishes it: the engine installs it before the cycles of a
     * buffer. */
    Published,
    /** Releases every node, prepares the new graph and installs it while
     * no cycle runs. */
    Suspended,
  };

  /**
   * @brief Builds the processing graph from the project, prunes it to the
   * terminal processables and finalizes it.
   */
  [[nodiscard]] graph::FinalizedGraph build_graph () const;

  /**
   * @brief Builds the processing graph again and installs it as @p mode
   * says.
   *
   * A request that arrives while an update is in progress is handled as
   * @ref rebuild_graph() documents.
   */
  void rebuild_graph_with (RebuildMode mode);

  /**
   * @brief Posts @ref drain_replaced_generations() to the main thread
   * after @p delay, unless a drain is posted already.
   */
  void post_drain (std::chrono::nanoseconds delay);

  /**
   * @brief Frees the generations that were replaced, and posts itself
   * again while a generation waits for its installation.
   *
   * The drain waits for nothing. It frees the generations that a cycle
   * replaced before it started. When the generation published last is
   * still pending, it posts itself again after @ref
   * kDrainRecheckInterval: the cycle that installs it runs later.
   *
   * The drain is an update in progress: a rebuild or a latency update
   * requested while it runs, for example by a processable it releases,
   * runs once it finished (see @ref rebuild_graph()).
   */
  void drain_replaced_generations ();

private:
  std::unique_ptr<graph::IGraphBuilder> graph_builder_;
  const IHardwareAudioInterface        &hw_interface_;
  std::optional<juce::AudioWorkgroup>   workgroup_;

  /**
   * @brief Callable to call in a context where the audio processing engine is
   * locked.
   */
  RunFunctionWithEngineLock run_function_with_engine_lock_;

  /**
   * @brief Terminal processables to prune the graph to.
   */
  TerminalProcessablesProvider terminal_processables_provider_;

  std::unique_ptr<graph::GraphScheduler> scheduler_;

  /** Stored for the currently processing cycle */
  units::sample_u32_t max_route_playback_latency_;

  /**
   * @brief Current global latency offset.
   *
   * Calculated as [max latency of all routes] minus [remaining latency from
   * engine].
   *
   * TODO: figure out if this is supposed to be used anywhere, or delete.
   */
  units::sample_u32_t global_offset_;

  /** ID of the thread that calls kicks off the cycle. */
  std::optional<unsigned int> process_kickoff_thread_;

  graph::GraphScheduler::RunOnMainThreadFunc run_on_main_thread_;

  /** @brief See @ref PostToMainThreadFunc. */
  PostToMainThreadFunc post_to_main_thread_;

  graph::GraphScheduler::TakeReferenceFunc take_reference_;

  /** Whether a rebuild, a latency update or a drain is in progress (main
   * thread only). */
  std::atomic<bool> update_in_progress_{ false };

  /** Whether the update in progress is a latency update. */
  bool latency_update_in_progress_ = false;

  /** Whether the update in progress is a drain (main thread only). */
  bool drain_in_progress_ = false;

  /** Whether a latency update was requested during a drain (main thread
   * only). */
  bool latency_update_pending_ = false;

  /**
   * @brief The kind of rebuild requested during an update, to be run once
   * it finishes (main thread only).
   *
   * A request that installs while processing is suspended replaces one
   * that publishes, because it prepares every node again.
   */
  std::optional<RebuildMode> rebuild_pending_;

  /** Whether a drain is posted to the main thread and did not run yet
   * (main thread only). */
  bool drain_posted_ = false;

  /**
   * @brief False once the dispatcher is destroyed.
   *
   * The drain posted to the main thread holds a copy and reads the flag
   * before it touches the dispatcher.
   */
  std::shared_ptr<std::atomic<bool>> alive_{
    std::make_shared<std::atomic<bool>> (true)
  };

  /** @brief The thread of the dispatcher: it constructs, uses and
   * destroys the dispatcher, and the functions it posts run there. */
  const std::thread::id thread_id_{ std::this_thread::get_id () };
};

}
