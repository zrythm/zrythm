// SPDX-FileCopyrightText: © 2019-2021, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <atomic>

#include "dsp/graph_builder.h"
#include "dsp/graph_scheduler.h"
#include "dsp/hardware_audio_interface.h"
#include "utils/rt_thread_id.h"

#include <juce_audio_basics/juce_audio_basics.h>

namespace zrythm::dsp
{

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

  using TerminalProcessablesProvider =
    std::function<std::span<graph::IProcessable *> ()>;

  /**
   * @param take_reference Returns a reference on a processable of the
   * graph. The scheduler holds it while a generation holds the processable
   * (see graph::GraphScheduler::TakeReferenceFunc).
   * @param run_on_main_thread Runs a function on the main thread and
   * returns when the function returned.
   */
  DspGraphDispatcher (
    std::unique_ptr<graph::IGraphBuilder>      graph_builder,
    TerminalProcessablesProvider               terminal_processables_provider,
    const IHardwareAudioInterface             &hw_interface,
    RunFunctionWithEngineLock                  run_function_with_engine_lock,
    graph::GraphScheduler::RunOnMainThreadFunc run_on_main_thread,
    graph::GraphScheduler::TakeReferenceFunc   take_reference,
    std::optional<juce::AudioWorkgroup>        workgroup = std::nullopt);

  /**
   * @brief Builds the processing graph again from the project and
   * installs it.
   *
   * Processing is paused for the build: it runs with the engine lock
   * held. Every processable of the new graph is prepared, and the new
   * graph takes the place of the installed one before this function
   * returns.
   *
   * Non-reentrant (main thread only): nesting would deadlock on the
   * non-recursive engine processing lock, so a request arriving while a
   * rebuild or a latency update is in progress is never run inline.
   *
   * A rebuild requested during a rebuild needs nothing more: the rebuild
   * that runs reads the project as it is when it builds. A rebuild
   * requested during a latency update runs once that update finishes.
   *
   * A latency update requested during a rebuild needs nothing more: the
   * rebuild reads the latency of every node.
   */
  void rebuild_graph () [[clang::blocking]];

  /**
   * @brief Publishes a copy of the latest graph generation with the
   * latencies read again from the processables.
   *
   * For a playback latency that a processable reported in the meantime.
   * Processing is not paused: the next cycle installs the copy, and the
   * installed generation is not modified.
   *
   * Does nothing before the first rebuild: that rebuild reads the latency
   * of every node.
   */
  void update_latencies () [[clang::blocking]];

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
   * Starts a new cycle.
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
   * Returns the max playback latency of the trigger
   * nodes.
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
   * @note This must only be called outside of start_cycle() calls (TODO:
   * enforce this).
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

  graph::GraphScheduler::TakeReferenceFunc take_reference_;

  /** Whether a rebuild or a latency update is in progress (main thread
   * only). */
  std::atomic<bool> update_in_progress_{ false };

  /** Whether the update in progress is a latency update. */
  bool latency_update_in_progress_ = false;

  /** Whether a rebuild was requested during a latency update, to be run
   * once it finishes. */
  bool rebuild_pending_ = false;
};

}
