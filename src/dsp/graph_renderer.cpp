// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <utility>
#include <vector>

#include "dsp/audio_port.h"
#include "dsp/graph_renderer.h"
#include "dsp/graph_scheduler.h"
#include "dsp/processor_base.h"
#include "dsp/transport.h"
#include "utils/audio.h"
#include "utils/format.h"
#include "utils/logger.h"

#include <QtConcurrentRun>

namespace zrythm::dsp
{
void
GraphRenderer::render (
  QPromise<juce::AudioSampleBuffer>       &promise,
  RenderOptions                            options,
  graph::FinalizedGraph                  &&nodes,
  RunOnMainThread                          run_on_main_thread,
  graph::GraphScheduler::TakeReferenceFunc take_reference,
  SampleRange                              range,
  const dsp::TempoMap                     &tempo_map)
{
  z_debug ("Rendering range {}...", range);

  graph::GraphScheduler graph_scheduler (
    std::move (take_reference), std::move (run_on_main_thread),
    options.sample_rate_, options.block_length_, false);

  graph_scheduler.replace_generation_while_suspended (
    std::move (nodes), options.sample_rate_, options.block_length_);
  graph_scheduler.start_threads (options.num_threads_);

  // Offline render: processors trade latency for determinism (the
  // LV2 worker runs inline). Restored on scope exit, including the
  // cancel path
  struct OfflineModeSession
  {
    explicit OfflineModeSession (graph::FinalizedGraph &nodes)
    {
      for (const auto &node : nodes.nodes ())
        {
          auto * processor =
            dynamic_cast<ProcessorBase *> (&node->get_processable ());
          if (processor == nullptr)
            continue;
          processor->set_offline_mode (true);
          flipped_.push_back (processor);
        }
    }
    ~OfflineModeSession ()
    {
      for (auto * processor : flipped_)
        {
          processor->set_offline_mode (false);
        }
    }
    std::vector<ProcessorBase *> flipped_;
  } offline_mode_session (graph_scheduler.get_installed_graph ());

  // Update latencies and get max latency for preroll
  graph_scheduler.get_installed_graph ().update_latencies ();
  auto max_latency_frames =
    graph_scheduler.get_installed_graph ().get_max_route_playback_latency ();

  const auto total_frames = range.second - range.first;
  const auto num_samples = total_frames;

  // Handle empty range case
  if (num_samples <= units::samples (0))
    {
      promise.setException (
        std::make_exception_ptr (
          std::runtime_error ("Cannot render empty range")));
      return;
    }

  // Initialize output buffer with latency preroll added
  const auto total_samples_with_latency = num_samples + max_latency_frames;
  juce::AudioSampleBuffer output{
    2, total_samples_with_latency.in<int> (units::samples)
  };
  output.clear ();

  // Create temporary buffer for processing each block
  utils::audio::AudioBuffer temp_buffer{
    2, options.block_length_.in<int> (units::samples)
  };

  // Setup transport snapshot for rendering
  Transport::TransportSnapshot transport_snapshot{
    std::make_pair (units::samples (0), units::samples (0)), // loop_range
    std::make_pair (units::samples (0), units::samples (0)), // punch_range
    range.first,                         // playhead_position
    units::samples (0),                  // recording_preroll_frames_remaining
    units::samples (0),                  // metronome_countin_frames_remaining
    dsp::ITransport::PlayState::Rolling, // play_state
    false,                               // loop_enabled
    false,                               // punch_enabled
    false                                // recording_enabled
  };

  // Process in blocks
  units::sample_t covered_frames;
  auto            current_pos = range.first;
  auto            latency_preroll_frames = max_latency_frames;

  // Prepare for progress reporting
  promise.setProgressRange (0, output.getNumSamples ());

  while (current_pos < range.second)
    {
      promise.suspendIfRequested ();
      if (promise.isCanceled ())
        {
          return;
        }

      // Calculate number of frames to process in this block
      const auto frames_remaining = range.second - current_pos;
      const auto nframes = [&] () {
        const auto num_frames =
          std::min (frames_remaining, options.block_length_);
        return latency_preroll_frames > units::samples (0)
                 ? std::min (
                     latency_preroll_frames.as<int64_t> (units::samples), num_frames)
                 : num_frames;
      }();

      // Setup time info for this processing cycle
      auto time_nfo = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
        current_pos, nframes);

      // Only update transport position after latency preroll is exhausted
      if (latency_preroll_frames <= units::samples (0))
        {
          transport_snapshot.set_position (current_pos);
        }

      // Process block with latency compensation
      graph_scheduler.run_cycle (
        time_nfo, latency_preroll_frames, transport_snapshot, tempo_map);

      // Collect audio from terminal nodes
      temp_buffer.clear ();
      for (
        const auto &node :
        graph_scheduler.get_installed_graph ().terminal_nodes ())
        {
          auto &processable = node.get ().get_processable ();
          if (auto * audio_port = dynamic_cast<dsp::AudioPort *> (&processable))
            {
              for (
                const auto channel_index : std::views::iota (
                  0,
                  std::min (
                    temp_buffer.getNumChannels (),
                    static_cast<int> (audio_port->num_channels ()))))
                {
                  temp_buffer.addFrom (
                    channel_index, 0, *audio_port->buffers (), channel_index, 0,
                    nframes.in<int> (units::samples));
                }
            }
        }

      // Copy to output buffer
      const auto output_offset = covered_frames;
      for (int ch = 0; ch < output.getNumChannels (); ++ch)
        {
          if (ch < temp_buffer.getNumChannels ())
            {
              output.copyFrom (
                ch, output_offset.in<int> (units::samples), temp_buffer, ch, 0,
                nframes.in<int> (units::samples));
            }
        }

      // Update position and counters
      current_pos +=
        latency_preroll_frames > units::samples (0)
          ? units::samples (0).as<int64_t> (units::samples)
          : nframes;
      covered_frames += nframes;

      // Update latency preroll frames for next iteration
      if (latency_preroll_frames > units::samples (0))
        {
          assert (latency_preroll_frames >= nframes);
          latency_preroll_frames = latency_preroll_frames - nframes;
        }

      // Update progress
      promise.setProgressValueAndText (
        covered_frames.in<int> (units::samples),
        QObject::tr ("Rendering to audio..."));
    }

  z_debug ("Rendered range {}", range);

  promise.addResult (output);
}

QFuture<juce::AudioSampleBuffer>
GraphRenderer::render_async (
  RenderOptions                            options,
  graph::FinalizedGraph                  &&nodes,
  RunOnMainThread                          run_on_main_thread,
  graph::GraphScheduler::TakeReferenceFunc take_reference,
  SampleRange                              range,
  dsp::TempoMap                            tempo_map)
{
  // This is a hack to work around the fact that QtConcurrent::run only supports
  // copyable arguments, and FinalizedGraph is not copyable
  return QtConcurrent::run (
    [inner_nodes = std::move (nodes)] (
      QPromise<juce::AudioSampleBuffer>       &promise,
      GraphRenderer::RenderOptions             inner_options,
      RunOnMainThread                          inner_run_on_main_thread,
      graph::GraphScheduler::TakeReferenceFunc inner_take_reference,
      GraphRenderer::SampleRange               inner_range,
      dsp::TempoMap                            inner_tempo_map) mutable {
      GraphRenderer::render (
        promise, inner_options, std::move (inner_nodes),
        std::move (inner_run_on_main_thread), std::move (inner_take_reference),
        inner_range, inner_tempo_map);
    },
    options, std::move (run_on_main_thread), std::move (take_reference), range,
    std::move (tempo_map));
}
}
