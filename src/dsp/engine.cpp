// SPDX-FileCopyrightText: © 2018-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense
/*
 * This file incorporates work (namely, the preroll-related cycle splitting
 * logic) covered by the following copyright and permission notice:
 *
 * ---
 *
 * Copyright (C) 1999-2002 Paul Davis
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
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * ---
 */

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <ranges>
#include <thread>

#include "dsp/engine.h"
#include "dsp/midi_device_buffer.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "utils/enum_utils.h"
#include "utils/float_ranges.h"
#include "utils/logger.h"
#include "utils/registry_utils.h"
#include "utils/tracy.h"
#include "utils/typed_uuid_reference.h"

#include <QThread>

namespace zrythm::dsp
{

int
AudioEngine::sampleRate () const
{
  return sample_rate ().in (units::sample_rate);
}

int
AudioEngine::blockLength () const
{
  return block_length ().in<int> (units::samples);
}

units::sample_rate_t
AudioEngine::sample_rate () const
{
  return hw_interface_.get_device_info ().sample_rate;
}

units::sample_u32_t
AudioEngine::block_length () const
{
  return hw_interface_.get_device_info ().block_length;
}

utils::Utf8String
AudioEngine::device_name () const
{
  return hw_interface_.get_device_info ().device_name;
}

AudioEngine::AudioEngine (
  dsp::Transport             &transport,
  IHardwareAudioInterface    &hw_interface,
  IHardwareMidiInterface     &midi_interface,
  dsp::DspGraphDispatcher    &graph_dispatcher,
  const dsp::TempoMapWrapper &tempo_map_wrapper,
  QObject *                   parent)
    : QObject (parent), transport_ (transport),
      tempo_map_wrapper_ (tempo_map_wrapper),
      published_tempo_map_ (tempo_map_wrapper.get_tempo_map ()),
      graph_dispatcher_ (graph_dispatcher), hw_interface_ (hw_interface),
      midi_interface_ (midi_interface),
      midi_in_ (
        std::make_unique<dsp::MidiPort> (u8"MIDI in", dsp::PortFlow::Input)),
      midi_panic_processor_ (
        utils::create_object<
          dsp::MidiPanicProcessor> (local_registry_, local_registry_)),
      audio_callback_ (
        std::make_unique<AudioCallback> (
          [this] (
            std::span<const float * const> inputChannels,
            std::span<float * const>       outputChannels,
            units::sample_u32_t            numSamples) {
            current_hw_input_ = inputChannels;

            ScopedFrame audio_frame{ "Audio" };

            block_start_time_ = au::milli (units::seconds) (
              juce::Time::getMillisecondCounterHiRes ());

            juce::AudioProcessLoadMeasurer::ScopedTimer scoped_timer{
              load_measurer_
            };

            auto       processing_lock = try_get_processing_lock ();
            const auto process_status =
              this->process (processing_lock, numSamples);
            current_hw_input_ = {};
            if (process_status == ProcessReturnStatus::ProcessCompleted)
              {
                // Note: the monitor output source below requires the
                // processing graph to be operational. We are guarding against
                // other cases by checking the process() return status
                if (
                  monitor_out_source_ != nullptr
                  && monitor_out_source_->buffers () != nullptr)
                  {
                    const auto samples = numSamples.in<size_t> (units::samples);
                    if (!outputChannels.empty ())
                      {
                        utils::float_ranges::copy (
                          { outputChannels[0], samples },
                          { monitor_out_source_->buffers ()->getReadPointer (0, 0),
                            samples });
                      }
                    if (outputChannels.size () > 1)
                      {
                        utils::float_ranges::copy (
                          { outputChannels[1], samples },
                          { monitor_out_source_->buffers ()->getReadPointer (1, 0),
                            samples });
                      }
                  }
              }
          },
          [this] () {
            const auto info = hw_interface_.get_device_info ();
            cached_device_info_ = info;

            audio_input_processor_.emplace (
              utils::create_object<AudioInputProcessor> (
                local_registry_,
                [this] () -> std::span<const float * const> {
                  return current_hw_input_;
                },
                info.input_channel_count, local_registry_));
            midi_interface_.set_device_change_callback ([this] () {
              with_paused_processing ([this] () {
                update_midi_processors (midi_interface_.device_buffers ());
                // Builds and installs the graph of the new processor list
                // while processing is paused
                graph_dispatcher_.rebuild_graph_while_suspended ();
              });
            });
            update_midi_processors (midi_interface_.device_buffers ());
            graph_dispatcher_.rebuild_graph ();
            Q_EMIT sampleRateChanged (info.sample_rate.in (units::sample_rate));
            Q_EMIT blockLengthChanged (
              info.block_length.in<int> (units::samples));
            audio_callback_active_ = true;
          },
          [this] () {
            midi_interface_.set_device_change_callback (std::nullopt);
            graph_dispatcher_.clear_graph ();
            midi_input_processor_ptrs_.clear ();
            midi_input_processors_.clear ();
            cached_device_info_.reset ();
            audio_callback_active_ = false;
          }))
{
  // Each change of the tempo map is published as the version that the
  // cycles of the next buffer read
  QObject::connect (
    &tempo_map_wrapper_, &dsp::TempoMapWrapper::contentsChanged, this,
    [this] () { publish_tempo_map (tempo_map_wrapper_.get_tempo_map ()); });
  midi_in_->set_symbol (u8"midi_in");
  z_debug ("Audio engine created");
}

AudioEngine::ProcessingPauseScope::ProcessingPauseScope (AudioEngine &engine)
    : ProcessingPauseScope (engine, Options ())
{
}

AudioEngine::ProcessingPauseScope::ProcessingPauseScope (
  AudioEngine &engine,
  Options      options)
    : engine_ (engine)
{
  Q_ASSERT (QThread::currentThread () == engine_.thread ());
  nested_ = ++engine_.pause_depth_ > 1;
  if (nested_)
    return;

  try
    {
      z_debug ("waiting for engine to pause...");

      saved_running_ = engine_.run_.load ();
      saved_playing_ = engine_.transport_.isRolling ();
      saved_looping_ = engine_.transport_.loopEnabled ();
      if (!saved_running_)
        {
          z_debug ("engine not running - won't wait for pause");
          return;
        }

      /* send panic */
      engine_.panic_all ();

      if (saved_playing_)
        {
          engine_.transport_.pause_for_engine_internal ();

          if (options.hard_transport_pause)
            {
              engine_.transport_.set_play_state (
                dsp::Transport::PlayState::Paused);
            }
          else
            {
              // Best-effort drain of an in-flight audio cycle that has
              // already latched the pause request. This may exit immediately
              // if no cycle has latched it yet - the flush cycle below is
              // what actually applies the pause.
              constexpr auto kPauseDrainTimeout = std::chrono::seconds (2);
              const auto     start_time = std::chrono::steady_clock::now ();
              while (
                engine_.transport_.effective_rt_play_state ()
                == dsp::Transport::PlayState::PauseRequested)
                {
                  if (
                    std::chrono::steady_clock::now () - start_time
                    >= kPauseDrainTimeout)
                    {
                      // The audio callback is likely wedged - continue
                      // anyway; the flush cycle below applies the pause
                      z_warning (
                        "timed out waiting for the audio thread to pause");
                      break;
                    }
                  std::this_thread::sleep_for (std::chrono::microseconds (100));
                }
            }
        }

      z_debug ("setting run to false and waiting for cycle to finish...");
      engine_.run_.store (false);
      {
        // Note: if the audio callback is wedged while holding the lock, this
        // still blocks indefinitely - the drain timeout above only bounds the
        // polling phase
        auto lock = engine_.get_processing_lock ();
      }
      z_debug ("cycle finished");

      if (engine_.audio_callback_active_)
        {
          /* run 1 more time to flush panic messages */
          auto                         lock = engine_.get_processing_lock ();
          dsp::PlayheadProcessingGuard playhead_processing_guard{
            engine_.transport_.playhead ()->playhead ()
          };
          auto current_transport_state = engine_.transport_.get_snapshot ();

          // The graph published last is installed before the engine reads
          // from the graph, as in process(): a roll that starts with the
          // flush cycle prerolls with the latency of the graph the cycle
          // runs
          engine_.graph_dispatcher_.install_published_graph ();

          // The flush cycle reads the tempo map version published last, as
          // the cycles of process() do. The audio thread does not hold the
          // version: this code runs with the processing lock taken
          auto tempo_map_access = engine_.access_published_tempo_map ();

          engine_.preprocess (current_transport_state, lock);

          auto time_nfo = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
            engine_.transport_.playhead_position_in_audio_thread (),
            units::samples (1));

          engine_.graph_dispatcher_.start_cycle (
            current_transport_state, time_nfo,
            engine_.remaining_latency_preroll_, false, *tempo_map_access);
          engine_.advance_playhead_after_processing (
            current_transport_state, playhead_processing_guard,
            units::samples (0), units::samples (1));
        }
    }
  catch (...)
    {
      // No destructor runs when construction fails, so the nesting depth
      // must be restored here
      --engine_.pause_depth_;
      throw;
    }
}

AudioEngine::ProcessingPauseScope::~ProcessingPauseScope ()
{
  Q_ASSERT (QThread::currentThread () == engine_.thread ());
  Q_ASSERT (engine_.pause_depth_ > 0);
  --engine_.pause_depth_;

  if (nested_ || keep_paused_called_)
    return;

  z_debug ("resuming engine...");
  if (!saved_running_)
    {
      z_debug ("engine was not running - won't resume");
      return;
    }

  // A throwing transport call must not propagate out of a destructor: the
  // engine is left paused, which callers can still recover from
  try
    {
      engine_.transport_.setLoopEnabled (saved_looping_);
      if (saved_playing_)
        {
          // Resume from the current position: the pause did not move the
          // playhead. Any tempo change made during the pause was handled by
          // the tempoEventsChanged handler, which re-anchors a paused
          // playhead to its musical position
          engine_.transport_.request_roll ();
        }
      // when not playing, the transport was never touched during the pause
      // so there is nothing to restore
      engine_.run_.store (true);
    }
  catch (...)
    {
      z_critical ("resuming the engine failed");
    }
}

void
AudioEngine::ProcessingPauseScope::keep_paused () noexcept
{
  keep_paused_called_ = true;
}

void
AudioEngine::activate ()
{
  // The start callback of the audio device builds the graph: it installs
  // the graph of the first activation and publishes the next ones, which
  // the engine installs before its first cycle
  activate_impl (true);
}

void
AudioEngine::deactivate ()
{
  activate_impl (false);
}

void
AudioEngine::update_midi_processors (
  const IHardwareMidiInterface::BufferMap &active_buffers)
{
  // Remove processors for devices no longer active
  for (
    auto it = midi_input_processors_.begin ();
    it != midi_input_processors_.end ();)
    {
      if (active_buffers.contains (it->first))
        {
          ++it;
        }
      else
        {
          it = midi_input_processors_.erase (it);
        }
    }

  // Create processors for new devices
  for (const auto &[ident, buffer] : active_buffers)
    {
      if (!midi_input_processors_.contains (ident))
        {
          midi_input_processors_.emplace (
            ident,
            utils::create_object<MidiInputProcessor> (
              local_registry_, buffer, local_registry_));
        }
    }

  midi_input_processor_ptrs_.clear ();
  for (const auto &processor : midi_input_processors_ | std::views::values)
    {
      midi_input_processor_ptrs_.push_back (processor.get ());
    }
}

void
AudioEngine::activate_impl (const bool activate)
{
  const auto new_state = activate ? State::Active : State::Initialized;
  const auto is_active = state_.load () == State::Active;
  if (is_active == activate)
    {
      return;
    }

  if (activate)
    {
      load_measurer_.reset (sampleRate (), blockLength ());

      hw_interface_.add_audio_callback (audio_callback_.get ());
      set_state (new_state);
    }
  else
    {
      // This check and the offline-render ownership transitions both run
      // on the engine's thread, so a session cannot begin between the
      // check and the teardown below
      if (offline_render_active_.load ())
        {
          z_warning (
            "an offline render owns processing; refusing engine "
            "deactivation");
          return;
        }

      ProcessingPauseScope pause (*this, { .hard_transport_pause = true });
      hw_interface_.remove_audio_callback (audio_callback_.get ());
      set_state (new_state);
      // Deactivation leaves the engine paused with the transport stopped
      pause.keep_paused ();
    }
}

void
AudioEngine::set_state (State new_state)
{
  Q_ASSERT (QThread::currentThread () == thread ());
  const auto old_state = state_.exchange (new_state);
  z_debug ("audio engine state: {} -> {}", old_state, new_state);
}

void
AudioEngine::claim_offline_render ()
{
  Q_ASSERT (QThread::currentThread () == thread ());
  z_debug ("claiming processing for an offline render");
  offline_render_active_.store (true);
}

void
AudioEngine::release_offline_render ()
{
  Q_ASSERT (QThread::currentThread () == thread ());
  z_debug ("releasing processing after an offline render");
  const bool was_claimed = offline_render_active_.exchange (false);
  if (!was_claimed)
    {
      z_error ("releasing an offline render that was not claimed");
    }
  Q_ASSERT (was_claimed);
}

EngineProcessingLockGuard::EngineProcessingLockGuard (
  moodycamel::LightweightSemaphore &sem,
  std::atomic<RTThreadId::IdType>  &owner,
  bool                              try_acquire)
    : owner_ (owner)
{
  // Check before acquiring: re-entrancy is a bug in both modes (in blocking
  // mode the offending thread could never make progress, so check before
  // blocking)
  if (held_by_current_thread (owner_))
    {
      static constexpr auto message =
        "re-entrant acquisition of the non-recursive engine processing lock";
      // Logged for the thread name, source location and backtrace, then
      // repeated on stderr: the log's console sink writes to stdout, and
      // the error sink only aborts outside test builds
      z_error ("{}", message);
      std::fprintf (stderr, "%s\n", message);
      std::abort ();
    }
  // force_acquire = true blocks until acquired; false only tries once
  lock_.emplace (sem, !try_acquire);
  if (lock_->is_acquired ())
    {
      owner_.store (current_thread_id.get (), std::memory_order_release);
    }
}

EngineProcessingLockGuard::~EngineProcessingLockGuard ()
{
  if (lock_->is_acquired ())
    {
      owner_.store (RTThreadId::IdType{}, std::memory_order_release);
    }
}

EngineProcessingLockGuard
AudioEngine::get_processing_lock ()
{
  return EngineProcessingLockGuard (process_lock_, process_lock_owner_);
}

EngineProcessingLockGuard
AudioEngine::try_get_processing_lock () noexcept
{
  return EngineProcessingLockGuard (process_lock_, process_lock_owner_, true);
}

void
AudioEngine::preprocess (
  dsp::Transport::TransportSnapshot &transport_snapshot,
  const EngineProcessingLockGuard   &processing_lock) noexcept
{
  assert (processing_lock.is_acquired ());
  assert (cached_device_info_.has_value ());
  const auto block_length = cached_device_info_->block_length;

  const auto update_transport_play_state =
    [&] (dsp::ITransport::PlayState play_state) {
      transport_.set_play_state_rt_safe (play_state);
      transport_snapshot.set_play_state (play_state);
    };

  if (
    transport_snapshot.play_state ()
    == dsp::Transport::PlayState::PauseRequested)
    {
      update_transport_play_state (dsp::Transport::PlayState::Paused);
    }
  else if (
    transport_snapshot.play_state () == dsp::Transport::PlayState::RollRequested
    && transport_snapshot.metronome_countin_frames_remaining ()
         == units::samples (0))
    {
      update_transport_play_state (dsp::Transport::PlayState::Rolling);
      remaining_latency_preroll_ =
        graph_dispatcher_.get_max_route_playback_latency ();
    }

  // Clear all buffers
  midi_in_->clear_buffer (0, block_length.in (units::samples));
}

auto
AudioEngine::process (
  const EngineProcessingLockGuard &processing_lock,
  const units::sample_u32_t        total_frames_to_process) noexcept
  -> ProcessReturnStatus
{
  if (total_frames_to_process == units::samples (0))
    {
      return ProcessReturnStatus::ProcessFailed;
    }

  if (!run_.load ()) [[unlikely]]
    {
      // z_info ("skipping processing...");
      return ProcessReturnStatus::ProcessSkipped;
    }

  // Skip the cycle before touching any shared state when the lock was not
  // acquired (e.g., the main thread is flushing or rebuilding the graph)
  if (!processing_lock.is_acquired ()) [[unlikely]]
    {
      return ProcessReturnStatus::ProcessSkipped;
    }

  // The cycles of the buffer run the graph published last. It is installed
  // before the engine reads from the graph, so the latency preroll of a
  // roll that starts in this buffer and the splits of the buffer belong to
  // the graph the cycles run
  graph_dispatcher_.install_published_graph ();

  // The cycles of the buffer read the tempo map version published last.
  // The access holds the version until the buffer ended, so a version
  // published meanwhile takes effect with the next buffer, and its
  // publication waits for this buffer (see publish_tempo_map())
  auto        tempo_map_access = access_published_tempo_map ();
  const auto &tempo_map = *tempo_map_access;

  // The playhead's processing state may only be touched with the processing
  // lock held
  dsp::PlayheadProcessingGuard playhead_processing_guard{
    transport_.playhead ()->playhead ()
  };

  for (auto * mip : midi_input_processor_ptrs_)
    {
      mip->set_block_start_time (block_start_time_);
    }

  // We create a temporary ITransport snapshot and inject it here (graph
  // nodes will use this instead of the main Transport instance, thus
  // avoiding the need to synchronize access to it)
  auto current_transport_state = transport_.get_snapshot ();

  const auto consume_metronome_countin_samples =
    [&] (const units::sample_t samples) {
      transport_.consume_metronome_countin_samples (samples);
      current_transport_state.consume_metronome_countin_samples (samples);
    };

  const auto consume_recording_preroll_samples =
    [&] (const units::sample_t samples) {
      transport_.consume_recording_preroll_samples (samples);
      current_transport_state.consume_recording_preroll_samples (samples);
    };

  /* run pre-process code */
  preprocess (current_transport_state, processing_lock);

  /* puts MIDI in events in the MIDI in port */
  // receive_midi_events (total_frames_to_process);

  /* process HW processor to get audio/MIDI data from hardware */
  // hw_in_processor_->process (total_frames_to_process);

  auto total_frames_remaining = total_frames_to_process;

  /* Every chunk of the cycle gets the latency preroll frames left when
   * the cycle started. GraphNode::process() tells the chunks apart from
   * their buffer offsets. */
  const auto latency_preroll_frames_at_buffer_start = remaining_latency_preroll_;

  /* --- handle preroll --- */
  dsp::graph::ProcessBlockInfo split_time_nfo = {
    .transport_position_ =
      current_transport_state.playhead_position_in_audio_thread (),
    .buffer_offset_ = units::samples (0),
    .nframes_ = units::samples (0),
  };

  while (remaining_latency_preroll_ > units::samples (0))
    {
      auto num_preroll_frames =
        std::min (total_frames_remaining, remaining_latency_preroll_);

      /* loop through each route */
      for (const auto start_node : graph_dispatcher_.current_trigger_nodes ())
        {
          const auto route_latency =
            start_node.get ().wiring ().route_playback_latency_;

          if (remaining_latency_preroll_ > route_latency + num_preroll_frames)
            {
              /* this route will no-roll for the complete pre-roll cycle */
            }
          else if (remaining_latency_preroll_ > route_latency)
            {
              /* route may need partial no-roll and partial roll from
               * (transport_sample - remaining_latency_preroll_) .. +
               * num_preroll_frames.
               * shorten and split the process cycle */
              num_preroll_frames = std::min (
                num_preroll_frames, remaining_latency_preroll_ - route_latency);

              /* this route will do a partial roll from num_preroll_frames */
            }
          else
            {
              /* this route will do a normal roll for the complete pre-roll
               * cycle */
            }
        }

      /* offset to start processing at in this cycle */
      auto preroll_offset = total_frames_to_process - total_frames_remaining;
      assert (preroll_offset + num_preroll_frames <= total_frames_to_process);

      split_time_nfo.buffer_offset_ = preroll_offset;
      split_time_nfo.nframes_ = num_preroll_frames;
      graph_dispatcher_.start_cycle (
        current_transport_state, split_time_nfo,
        latency_preroll_frames_at_buffer_start, true, tempo_map);

      remaining_latency_preroll_ -= num_preroll_frames;
      total_frames_remaining -= num_preroll_frames;

      if (total_frames_remaining == units::samples (0))
        break;

    } /* while latency preroll frames remaining */

  /* if we still have frames to process (i.e., if preroll finished completely
   * and can start processing normally) */
  if (total_frames_remaining > units::samples (0))
    {
      [&] () {
        auto cur_offset = total_frames_to_process - total_frames_remaining;

        /* split at countin */
        if (
          current_transport_state.metronome_countin_frames_remaining ()
          > units::samples (0))
          {
            const auto countin_frames = std::min (
              total_frames_remaining,
              current_transport_state.metronome_countin_frames_remaining ()
                .as<uint32_t> (units::samples));

            /* process for countin frames */
            split_time_nfo.buffer_offset_ = cur_offset;
            split_time_nfo.nframes_ = countin_frames;
            graph_dispatcher_.start_cycle (
              current_transport_state, split_time_nfo,
              latency_preroll_frames_at_buffer_start, true, tempo_map);
            consume_metronome_countin_samples (countin_frames);

            /* adjust total frames remaining to process and current offset */
            total_frames_remaining -= countin_frames;
            if (total_frames_remaining == units::samples (0))
              return;
            cur_offset += countin_frames;
          }

        /* split at preroll */
        if (
          current_transport_state.metronome_countin_frames_remaining ()
            == units::samples (0)
          && current_transport_state.has_recording_preroll_frames_remaining ())
          {
            auto preroll_frames = std::min (
              total_frames_remaining,
              current_transport_state.recording_preroll_frames_remaining ()
                .as<uint32_t> (units::samples));

            /* process for preroll frames */
            split_time_nfo.buffer_offset_ = cur_offset;
            split_time_nfo.nframes_ = preroll_frames;
            graph_dispatcher_.start_cycle (
              current_transport_state, split_time_nfo,
              latency_preroll_frames_at_buffer_start, true, tempo_map);
            consume_recording_preroll_samples (preroll_frames);

            /* process for remaining frames */
            cur_offset += preroll_frames;
            const auto remaining_frames =
              total_frames_remaining - preroll_frames;
            if (remaining_frames > units::samples (0))
              {
                split_time_nfo.buffer_offset_ = cur_offset;
                split_time_nfo.nframes_ = remaining_frames;
                graph_dispatcher_.start_cycle (
                  current_transport_state, split_time_nfo,
                  latency_preroll_frames_at_buffer_start, true, tempo_map);
              }
          }
        else
          {
            /* run the cycle for the remaining frames - this will also play the
             * queued metronome events (if any) */
            split_time_nfo.buffer_offset_ = cur_offset;
            split_time_nfo.nframes_ = total_frames_remaining;
            graph_dispatcher_.start_cycle (
              current_transport_state, split_time_nfo,
              latency_preroll_frames_at_buffer_start, true, tempo_map);
          }
      }();
    }

  /* run post-process code for the number of frames remaining after handling
   * preroll (if any) */
  advance_playhead_after_processing (
    current_transport_state, playhead_processing_guard, total_frames_remaining,
    total_frames_to_process);

  cycle_.fetch_add (1);

  return ProcessReturnStatus::ProcessCompleted;
}

void
AudioEngine::advance_playhead_after_processing (
  dsp::Transport::TransportSnapshot  &transport_snapshot,
  const dsp::PlayheadProcessingGuard &playhead_guard,
  const units::sample_u32_t           roll_nframes,
  const units::sample_u32_t           nframes) noexcept
{
  /* move the playhead if rolling and not pre-rolling */
  if (
    transport_snapshot.play_state () == dsp::ITransport::PlayState::Rolling
    && remaining_latency_preroll_ == units::samples (0))
    {
      transport_.add_to_playhead_in_audio_thread (
        transport_snapshot, roll_nframes);
      transport_snapshot.set_position (
        transport_.playhead_position_in_audio_thread ());
    }
}

std::weak_ptr<AudioEngine::OfflineRenderSession>
AudioEngine::create_offline_render_session ()
{
  Q_ASSERT (QThread::currentThread () == thread ());
  if (offline_render_active_.load ())
    {
      z_warning (
        "an offline render owns processing; refusing a second offline "
        "render session");
      return {};
    }
  if (active_offline_render_)
    {
      // The parked session already finished; dropping it here runs its
      // no-op destructor backstop on this thread
      active_offline_render_.reset ();
    }
  active_offline_render_ =
    std::shared_ptr<OfflineRenderSession> (new OfflineRenderSession (*this));
  return active_offline_render_;
}

AudioEngine::OfflineRenderSession::OfflineRenderSession (AudioEngine &engine)
    : engine_ (engine),
      pause_scope_ (std::make_unique<ProcessingPauseScope> (engine))
{
  engine_.claim_offline_render ();
}

AudioEngine::OfflineRenderSession::~OfflineRenderSession ()
{
  // The engine owns the session and drops it on its own thread
  Q_ASSERT (QThread::currentThread () == engine_.thread ());
  if (!finished_.load ())
    {
      finish ();
    }
}

void
AudioEngine::OfflineRenderSession::finish () noexcept
{
  Q_ASSERT (QThread::currentThread () == engine_.thread ());
  if (finished_.exchange (true))
    return;
  engine_.release_offline_render ();
  // Each step runs on its own: a failed graph rebuild must not
  // keep the engine paused
  try
    {
      // FIXME: the resources of the processables are not per graph: the
      // renderer released them, so the graph is built and prepared again
      engine_.graph_dispatcher_.rebuild_graph_while_suspended ();
    }
  catch (...)
    {
      z_warning ("graph rebuild after the offline render failed");
    }
  pause_scope_.reset ();
}

bool
AudioEngine::offline_render_owns_processing (std::string_view request) const
{
  // This check and the offline-render ownership transitions both run on
  // the engine's thread, so a session cannot begin between the check and
  // the work of the caller
  if (!offline_render_active_.load ())
    {
      return false;
    }
  // The render thread processes the same instances as the engine: a
  // request must not run until the render finishes
  z_warning (
    "an offline render owns processing; refusing the {} until the render "
    "finishes",
    request);
  return true;
}

void
AudioEngine::with_paused_processing (utils::InplaceCallback func)
{
  if (
    offline_render_owns_processing ("call of a function with processing paused"))
    {
      return;
    }

  // The scope restores the engine while the exception unwinds when the
  // function throws
  ProcessingPauseScope pause (*this);
  func ();
}

void
AudioEngine::run_then_rebuild_graph (utils::InplaceCallback func)
{
  Q_ASSERT (QThread::currentThread () == thread ());

  if (
    offline_render_owns_processing (
      "call of a function followed by a graph rebuild"))
    {
      return;
    }

  // Nothing is built again when the function throws
  func ();
  graph_dispatcher_.rebuild_graph ();
}

void
AudioEngine::run_with_processing_suspended (const std::function<void ()> &func)
{
  Q_ASSERT (QThread::currentThread () == thread ());
  const bool engine_was_running = run_.load ();
  run_.store (false);
  try
    {
      auto lock = get_processing_lock ();
      func ();
      run_.store (engine_was_running);
    }
  catch (...)
    {
      run_.store (engine_was_running);
      throw;
    }
}

void
AudioEngine::publish_tempo_map (const dsp::TempoMap &tempo_map)
{
  Q_ASSERT (QThread::currentThread () == thread ());
  published_tempo_map_.nonRealtimeReplace (tempo_map);
}

AudioEngine::PublishedTempoMap::ScopedAccess<farbot::ThreadType::realtime>
AudioEngine::access_published_tempo_map () noexcept
{
  Q_ASSERT (
    EngineProcessingLockGuard::held_by_current_thread (process_lock_owner_));
  return AudioEngine::PublishedTempoMap::ScopedAccess<
    farbot::ThreadType::realtime>{ published_tempo_map_ };
}

void
AudioEngine::panic_all ()
{
  z_info ("~ midi panic all ~");
  midi_panic_processor_->request_panic ();
}

AudioEngine::~AudioEngine ()
{
  z_debug ("Destroying audio engine...");

  // A session whose completion callbacks never ran is finished here,
  // inline on the engine's thread
  active_offline_render_.reset ();

  if (state_ == State::Active)
    {
      deactivate ();
    }

  z_debug ("Audio engine destroyed");
}
}
