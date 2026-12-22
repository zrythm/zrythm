// SPDX-FileCopyrightText: © 2019-2022, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <atomic>
#include <cassert>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "dsp/graph.h"
#include "dsp/graph_dispatcher.h"
#include "dsp/graph_export.h"
#include "dsp/graph_pruner.h"
#include "utils/concurrency.h"
#include "utils/logger.h"
#include "utils/tracy.h"
#include "utils/units.h"

namespace zrythm::dsp
{
namespace
{

/**
 * @brief The duration of two buffers of @p block_length samples at @p
 * sample_rate.
 *
 * Zero for a sample rate of zero.
 */
[[nodiscard]] std::chrono::nanoseconds
duration_of_two_buffers (
  units::sample_rate_t sample_rate,
  units::sample_u32_t  block_length)
{
  const auto rate = sample_rate.in<double> (units::sample_rate);
  const auto length = block_length.in<double> (units::samples);
  return rate > 0
           ? std::chrono::duration_cast<std::chrono::nanoseconds> (
               2 * std::chrono::duration<double> (length / rate))
           : std::chrono::nanoseconds::zero ();
}

} // namespace

DspGraphDispatcher::DspGraphDispatcher (
  std::unique_ptr<graph::IGraphBuilder>      graph_builder,
  TerminalProcessablesProvider               terminal_processables_provider,
  const IHardwareAudioInterface             &hw_interface,
  RunFunctionWithEngineLock                  run_function_with_engine_lock,
  graph::GraphScheduler::RunOnMainThreadFunc run_on_main_thread,
  graph::GraphScheduler::TakeReferenceFunc   take_reference,
  PostToMainThreadFunc                       post_to_main_thread,
  std::optional<juce::AudioWorkgroup>        workgroup)
    : graph_builder_ (std::move (graph_builder)), hw_interface_ (hw_interface),
      workgroup_ (std::move (workgroup)),
      run_function_with_engine_lock_ (std::move (run_function_with_engine_lock)),
      terminal_processables_provider_ (std::move (terminal_processables_provider)),
      run_on_main_thread_ (std::move (run_on_main_thread)),
      post_to_main_thread_ (std::move (post_to_main_thread)),
      take_reference_ (std::move (take_reference))
{
}

DspGraphDispatcher::~DspGraphDispatcher ()
{
  // The posted drain reads the flag and then the dispatcher, both on the
  // thread of the dispatcher
  assert (std::this_thread::get_id () == thread_id_);
  alive_->store (false, std::memory_order_release);
}

units::sample_u32_t
DspGraphDispatcher::get_max_route_playback_latency ()
{
  if (scheduler_ == nullptr)
    return {};

  max_route_playback_latency_ =
    scheduler_->get_installed_graph ().get_max_route_playback_latency ();

  return max_route_playback_latency_;
}

void
DspGraphDispatcher::preprocess_at_start_of_cycle (
  const dsp::graph::ProcessBlockInfo &time_nfo) noexcept
{

  // TODO: fill live key-press events for the currently active piano roll
  {
#if 0
    [[maybe_unused]] auto &midi_events = piano_roll_events_;
    if (time_nfo.buffer_offset_ == 0 && CLIP_EDITOR->has_clip ())
      {
// FIXME!!!! threading bug here. clip editor clip & track may be
// changed in the main (UI) thread while this is attempted
        auto clip_editor_track_var =
          CLIP_EDITOR->get_clip_and_track ()->second;
        std::visit (
          [&] (auto &&track) {
            using TrackT = utils::base_type<decltype (track)>;
            if constexpr (structure::tracks::PianoRollTrack<TrackT>)
              {
                auto &target_port =
                  track->get_track_processor ()->get_midi_in_port ();
                /* if not set to "all channels", filter-append */
                if (track->pianoRollTrackMixin ()
                      ->allow_only_specific_midi_channels ())
                  {
                    {
                      const auto channels =
                        track->pianoRollTrackMixin ()->midi_channels_to_allow ();
                      for (const auto &src_ev : midi_events)
                        {
                          if (
                            src_ev.time_ < time_nfo.buffer_offset_
                            || src_ev.time_
                                 >= time_nfo.buffer_offset_ + time_nfo.nframes_)
                            continue;
                          const auto d = src_ev.data ();
                          const midi_byte_t channel = d[0] & 0x0f;
                          if (!channels[channel])
                            continue;
                          target_port.buffer_.push_back (src_ev);
                        }
                    }
                  }
                /* otherwise append normally */
                else
                  {
                    midi_event::append_in_range (
                      target_port.buffer_, midi_events,
                      std::make_pair (
                        time_nfo.buffer_offset_,
                        time_nfo.buffer_offset_ + time_nfo.nframes_));
                  }
                midi_events.clear ();
              }
          },
          clip_editor_track_var);
        }
#endif
  }
}

void
DspGraphDispatcher::start_cycle (
  const ITransport            &current_transport_state,
  dsp::graph::ProcessBlockInfo time_nfo,
  units::sample_u64_t          latency_preroll_frames_at_buffer_start,
  bool                         realtime_context,
  const dsp::TempoMap         &tempo_map) noexcept
{
  ZoneScopedN ("Graph cycle");

  if (scheduler_ == nullptr)
    {
      return;
    }

  /* only set the kickoff thread when called from a realtime context during
   * audio processing (sometimes this method is called from the UI thread to
   * force some processing) */
  if (realtime_context)
    process_kickoff_thread_ = current_thread_id.get ();

  global_offset_ =
    max_route_playback_latency_ - latency_preroll_frames_at_buffer_start;

  preprocess_at_start_of_cycle (time_nfo);

  scheduler_->run_cycle (
    time_nfo, latency_preroll_frames_at_buffer_start, current_transport_state,
    tempo_map);
}

graph::FinalizedGraph
DspGraphDispatcher::build_graph () const
{
  graph::Graph graph;

  // Build graph
  graph_builder_->build_graph (graph);
  z_debug (
    "Built graph (before pruning): {}",
    graph::GraphExport::export_to_dot (graph, true));

  // Prune graph
  {
    std::vector<std::reference_wrapper<graph::GraphNode>> terminals;
    for (const auto &processable : terminal_processables_provider_ ())
      {
        auto * node = graph.find_node_for_processable (*processable);
        // A terminal processable that the builder left out is a bug of
        // the builder or of the terminal provider
        assert (node != nullptr);
        terminals.emplace_back (*node);
      }
    graph::GraphPruner::prune_graph_to_terminals (graph, terminals);
    z_debug (
      "Built graph (pruned): {}",
      graph::GraphExport::export_to_dot (graph, true));
  }

  return std::move (graph).finalize ();
}

void
DspGraphDispatcher::rebuild_graph ()
{
  rebuild_graph_with (RebuildMode::Published);
}

void
DspGraphDispatcher::rebuild_graph_while_suspended ()
{
  rebuild_graph_with (RebuildMode::Suspended);
}

void
DspGraphDispatcher::rebuild_graph_with (RebuildMode mode)
{
  // A request that arrives while an update is in progress is never run
  // inline
  if (update_in_progress_.load (std::memory_order_acquire))
    {
      const auto defer = [&] {
        // A request that installs while processing is suspended prepares
        // every node again, so it replaces one that publishes
        if (rebuild_pending_ != RebuildMode::Suspended)
          {
            rebuild_pending_ = mode;
          }
      };
      if (drain_in_progress_)
        {
          // The drain releases nodes that the new graph holds too
          z_debug (
            "Deferring graph rebuild requested while a drain runs until it "
            "finishes");
          defer ();
        }
      else if (latency_update_in_progress_)
        {
          // A latency update publishes a copy of the current graph, so it
          // cannot stand in for a rebuild
          z_debug (
            "Deferring re-entrant graph rebuild until the in-progress "
            "latency update finishes");
          defer ();
        }
      else if (mode == RebuildMode::Suspended)
        {
          // The rebuild in progress may publish, which prepares only the
          // processables that are not prepared yet
          z_warning (
            "Deferring re-entrant graph rebuild that prepares every node "
            "again until the rebuild in progress finishes");
          defer ();
        }
      else
        {
          // The rebuild in progress reads the project as it is when it
          // builds, so it includes the change of the request
          z_warning (
            "Ignoring re-entrant graph rebuild request: a rebuild is "
            "already in progress");
        }
      return;
    }

  {
    const AtomicBoolRAII update_guard (update_in_progress_);
    latency_update_in_progress_ = false;

    z_info ("Rebuilding the processing graph...");

    const auto device_info = hw_interface_.get_device_info ();
    const auto sample_rate = device_info.sample_rate;
    const auto buffer_size = device_info.block_length;

    if (!scheduler_)
      {
        // No cycle can run before the threads start, so no lock is needed
        scheduler_ = std::make_unique<graph::GraphScheduler> (
          take_reference_, run_on_main_thread_, sample_rate, buffer_size, true,
          workgroup_);
        scheduler_->replace_generation_while_suspended (
          build_graph (), sample_rate, buffer_size);
        scheduler_->start_threads ();
      }
    else if (mode == RebuildMode::Suspended)
      {
        run_function_with_engine_lock_ ([&] () {
          scheduler_->replace_generation_while_suspended (
            build_graph (), sample_rate, buffer_size);
        });

        z_info ("Processing graph ready");
      }
    else
      {
        // Processing keeps running: the engine installs the new graph
        // before the cycles of a buffer
        scheduler_->publish_generation (
          build_graph (), sample_rate, buffer_size);
        post_drain (duration_of_two_buffers (sample_rate, buffer_size));

        z_info ("Processing graph published");
      }
  }

  // A rebuild requested while an update was in progress runs now
  if (
    const auto pending = std::exchange (rebuild_pending_, std::nullopt);
    pending.has_value ())
    {
      rebuild_graph_with (*pending);
    }
}

void
DspGraphDispatcher::post_drain (std::chrono::nanoseconds install_wait)
{
  if (drain_posted_)
    {
      return;
    }
  drain_posted_ = true;
  // The drain runs on the main thread, where the dispatcher may be
  // destroyed in the meantime: it reads the flag before it touches the
  // dispatcher
  post_to_main_thread_ ([alive = alive_, this, install_wait] () {
    if (!alive->load (std::memory_order_acquire))
      {
        return;
      }
    drain_replaced_generations (install_wait);
  });
}

void
DspGraphDispatcher::drain_replaced_generations (
  std::chrono::nanoseconds install_wait)
{
  drain_posted_ = false;
  drain_in_progress_ = true;
  {
    // A rebuild or a latency update requested while the drain runs runs
    // once it finished
    const AtomicBoolRAII update_guard (update_in_progress_);

    // The replaced generation exists once a cycle of the engine ran on the
    // published one. The wait ends after the given time also when no cycle
    // starts, for example while the engine is paused
    scheduler_->wait_for_pending_generation_install (install_wait);
    scheduler_->drain_retired_generations ();
  }
  drain_in_progress_ = false;

  // A rebuild reads the latency of every node, so it covers a deferred
  // latency update
  if (
    const auto pending = std::exchange (rebuild_pending_, std::nullopt);
    pending.has_value ())
    {
      rebuild_graph_with (*pending);
    }
  else if (std::exchange (latency_update_pending_, false))
    {
      update_latencies ();
    }
}

void
DspGraphDispatcher::install_published_graph () noexcept
{
  if (scheduler_ == nullptr)
    {
      return;
    }
  scheduler_->install_pending_generation ();
}

void
DspGraphDispatcher::update_latencies ()
{
  // The update in progress covers the request: a rebuild reads the
  // latency of every node, and a latency update in progress reads them
  // when it copies the graph
  if (update_in_progress_.load (std::memory_order_acquire))
    {
      if (drain_in_progress_)
        {
          // A drain reads no latency
          latency_update_pending_ = true;
          return;
        }
      z_debug (
        "A latency update requested during a graph update is covered by "
        "the update in progress");
      return;
    }

  if (!scheduler_)
    {
      // The first rebuild reads the latency of every node
      z_debug ("No graph is installed yet: the latency update does nothing");
      return;
    }

  {
    const AtomicBoolRAII update_guard (update_in_progress_);
    latency_update_in_progress_ = true;

    z_info ("Updating the latencies of the processing graph...");

    // Processing keeps running: the engine installs the copy before the
    // cycles of a buffer
    scheduler_->publish_generation_with_updated_latencies ();

    z_info ("Processing graph ready");
  }

  // A rebuild requested while this update held the guard runs now
  if (
    const auto pending = std::exchange (rebuild_pending_, std::nullopt);
    pending.has_value ())
    {
      rebuild_graph_with (*pending);
    }
}

void
DspGraphDispatcher::clear_graph ()
{
  if (!scheduler_)
    return;

  const auto device_info = hw_interface_.get_device_info ();

  run_function_with_engine_lock_ ([&] () {
    scheduler_->replace_generation_while_suspended (
      graph::FinalizedGraph{}, device_info.sample_rate,
      device_info.block_length);
  });
}
}
