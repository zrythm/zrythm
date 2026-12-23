// SPDX-FileCopyrightText: © 2018-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <utility>

#include "dsp/tick_types.h"
#include "dsp/transport.h"
#include "utils/logger.h"

#include <QThread>

#include <nlohmann/json.hpp>

namespace zrythm::dsp
{
Transport::Transport (
  const dsp::TempoMapWrapper &tempo_map_wrapper,
  ConfigProvider              config_provider,
  QObject *                   parent)
    : QObject (parent), playhead_ (tempo_map_wrapper.get_tempo_map ()),
      playhead_adapter_ (new dsp::PlayheadQmlWrapper (playhead_, this)),
      cue_position_ (utils::make_qobject_unique<dsp::TimelinePosition> (this)),
      loop_start_position_ (
        utils::make_qobject_unique<dsp::TimelinePosition> (this)),
      loop_end_position_ (
        utils::make_qobject_unique<dsp::TimelinePosition> (this)),
      punch_in_position_ (
        utils::make_qobject_unique<dsp::TimelinePosition> (this)),
      punch_out_position_ (
        utils::make_qobject_unique<dsp::TimelinePosition> (this)),
      property_notification_timer_ (new QTimer (this)),
      config_provider_ (std::move (config_provider))
{
  z_debug ("Creating transport...");

  property_notification_timer_->setInterval (16);
  property_notification_timer_->callOnTimeout (this, [this] () {
    // Pick up play state changes published by the audio thread
    const auto rt_feedback = rt_feedback_.load ();

    // Ignore feedback from before the audio thread has seen the latest
    // request - it is stale and would clobber the newer main-thread state
    if (rt_feedback.generation < request_generation_)
      return;

    // Reconcile the main-thread display state with the audio thread's
    // settled state
    if (play_state_ != rt_feedback.state)
      {
        const bool was_recording_active = isRecordingActive ();
        play_state_ = rt_feedback.state;
        Q_EMIT playStateChanged (play_state_);
        notifyRecordingActiveIfChanged (was_recording_active);
      }
  });
  property_notification_timer_->start ();

  // Republish RT state whenever any marker position changes
  for (
    auto * pos :
    { cue_position_.get (), loop_start_position_.get (),
      loop_end_position_.get (), punch_in_position_.get (),
      punch_out_position_.get () })
    {
      QObject::connect (pos, &dsp::Position::positionChanged, this, [this] () {
        publish_rt_state ();
      });
    }

  // Republish RT state when tempo changes (BPM, time signature, etc.)
  // — tick values stay the same but sample positions change.
  QObject::connect (
    &tempo_map_wrapper, &dsp::TempoMapWrapper::tempoEventsChanged, this,
    [this] () {
      publish_rt_state ();

      // Keep a paused playhead anchored to its musical position, which the
      // tempo change remaps. While rolling or transitioning (including a
      // pending pause request), the sample position is kept so playback
      // continues uninterrupted; the tick position re-syncs from the sample
      // position via the playhead adapter's timer
      if (play_state_ == PlayState::Paused)
        {
          playhead_.set_position_ticks (playhead_.position_ticks ());
        }
    });

  // Republish RT state when the sample rate changes.
  QObject::connect (
    &tempo_map_wrapper, &dsp::TempoMapWrapper::sampleRateChanged, this,
    [this] () { publish_rt_state (); });

  if (parent == nullptr)
    {
      publish_rt_state ();
      return;
    }

  loop_end_position_->setTicks (
    tempo_map_wrapper.get_tempo_map ()
      .musical_position_to_tick (
        { .bar = 5, .beat = 1, .sixteenth = 1, .tick = 0 })
      .asDouble ());
  punch_in_position_->setTicks (
    tempo_map_wrapper.get_tempo_map ()
      .musical_position_to_tick (
        { .bar = 3, .beat = 1, .sixteenth = 1, .tick = 0 })
      .asDouble ());
  punch_out_position_->setTicks (
    tempo_map_wrapper.get_tempo_map ()
      .musical_position_to_tick (
        { .bar = 5, .beat = 1, .sixteenth = 1, .tick = 0 })
      .asDouble ());

  publish_rt_state ();
}

void
Transport::publish_rt_state ()
{
  // Publishers must run on the object's thread so that they are serialized
  // with the property notification timer
  Q_ASSERT (QThread::currentThread () == thread ());

  const auto &tm = playhead_.get_tempo_map ();
  rt_state_.nonRealtimeReplace (
    TransportRtState{
      .loop_start_samples =
        tm.tick_to_samples_rounded (loop_start_position_->asTick ())
          .in (units::samples),
      .loop_end_samples =
        tm.tick_to_samples_rounded (loop_end_position_->asTick ())
          .in (units::samples),
      .punch_in_samples =
        tm.tick_to_samples_rounded (punch_in_position_->asTick ())
          .in (units::samples),
      .punch_out_samples =
        tm.tick_to_samples_rounded (punch_out_position_->asTick ())
          .in (units::samples),
      .countin_frames = countin_request_frames_.in (units::samples),
      .recording_preroll_frames = preroll_request_frames_.in (units::samples),
      .request_generation = request_generation_,
      .play_state_request = play_state_request_,
      .loop_enabled = loop_,
      .punch_enabled = punch_mode_,
      .recording_enabled = recording_,
    });
}

void
Transport::setLoopEnabled (bool enabled)
{
  if (loop_ == enabled)
    {
      return;
    }

  loop_ = enabled;
  publish_rt_state ();
  Q_EMIT (loopEnabledChanged (loop_));
}

void
Transport::setRecordEnabled (bool enabled)
{
  if (recording_ == enabled)
    {
      return;
    }

  const bool was_recording_active = isRecordingActive ();
  recording_ = enabled;
  publish_rt_state ();
  Q_EMIT recordEnabledChanged (recording_);
  notifyRecordingActiveIfChanged (was_recording_active);
}

void
Transport::setPunchEnabled (bool enabled)
{
  if (punch_mode_ == enabled)
    return;

  punch_mode_ = enabled;
  publish_rt_state ();
  Q_EMIT punchEnabledChanged (enabled);
}

void
Transport::request_play_state (PlayState state)
{
  play_state_request_ = state;

  // A non-roll request cancels any in-flight count-in/preroll
  if (state != PlayState::RollRequested)
    {
      countin_request_frames_ = units::samples (0);
      preroll_request_frames_ = units::samples (0);
    }

  ++request_generation_;
  publish_rt_state ();

  if (play_state_ != state)
    {
      const bool was_recording_active = isRecordingActive ();
      play_state_ = state;
      Q_EMIT playStateChanged (play_state_);
      notifyRecordingActiveIfChanged (was_recording_active);
    }
}

void
Transport::set_play_state (PlayState state)
{
  if (play_state_ == state)
    {
      return;
    }

  request_play_state (state);
}

void
init_from (
  Transport             &obj,
  const Transport       &other,
  utils::ObjectCloneType clone_type)
{
  obj.loop_start_position_->setTicks (other.loop_start_position_->ticks ());
  obj.playhead_.set_position_ticks (other.playhead_.position_ticks ());
  obj.loop_end_position_->setTicks (other.loop_end_position_->ticks ());
  obj.cue_position_->setTicks (other.cue_position_->ticks ());
  obj.punch_in_position_->setTicks (other.punch_in_position_->ticks ());
  obj.punch_out_position_->setTicks (other.punch_out_position_->ticks ());
  obj.publish_rt_state ();
}

void
Transport::notifyRecordingActiveIfChanged (bool was_recording_active)
{
  if (isRecordingActive () != was_recording_active)
    {
      Q_EMIT recordingActiveChanged ();
    }
}

void
Transport::set_play_state_rt_safe (PlayState state) noexcept
{
  rt_feedback_.set_state (state);
}

void
Transport::pause_for_engine_internal ()
{
  request_play_state (PlayState::PauseRequested);
}

void
Transport::request_pause ()
{
  pause_for_engine_internal ();

  playhead_before_pause_ = playhead_.position_ticks ();
  if (config_provider_.return_to_cue_on_pause_ ())
    {
      move_playhead (cue_position_->asTick (), false);
    }
}

void
Transport::request_roll ()
{
  // Generic lambda to calculate target position for bars
  auto calculate_target_position_for_n_bars_before =
    [this] (int num_bars) -> units::sample_t {
    const auto &tempo_map = playhead_.get_tempo_map ();
    const auto  playhead_ticks = playhead_.position_ticks ();
    if (num_bars <= 0)
      return tempo_map.tick_to_samples_rounded (playhead_ticks);

    // Get time signature at current position to calculate ticks per bar
    const auto time_sig = tempo_map.time_signature_at_tick (
      au::round_as<int64_t> (units::ticks, playhead_ticks.asQuantity ()));
    const int64_t ticks_per_bar = time_sig.ticks_per_bar ().in (units::ticks);

    // Calculate target position: current position - (num_bars * ticks_per_bar)
    const auto target_ticks =
      playhead_ticks - TimelineTick{ units::ticks (num_bars * ticks_per_bar) };
    // A target before the start of the timeline maps to a negative sample
    // position
    return target_ticks < TimelineTick{}
             ? -tempo_map.tick_to_samples_rounded (-target_ticks)
             : tempo_map.tick_to_samples_rounded (target_ticks);
  };

  // Get current position in samples for calculations
  const auto current_samples =
    playhead_.get_tempo_map ().tick_to_samples_rounded (
      playhead_.position_ticks ());

  /* handle countin */
  const auto countin_target_pos = calculate_target_position_for_n_bars_before (
    config_provider_.metronome_countin_bars_ ());
  countin_request_frames_ = current_samples - countin_target_pos;

  if (recording_)
    {
      /* handle preroll */
      const auto preroll_target_pos =
        calculate_target_position_for_n_bars_before (
          config_provider_.recording_preroll_bars_ ());
      preroll_request_frames_ = current_samples - preroll_target_pos;

      // Move playhead to preroll position
      playhead_adapter_->set_ticks (
        playhead_.get_tempo_map ().samples_to_tick (preroll_target_pos));
    }

  request_play_state (PlayState::RollRequested);
}

void
Transport::add_to_playhead_in_audio_thread (
  const dsp::Transport::TransportSnapshot &transport_snapshot,
  const units::sample_t                    nframes) noexcept
{
  const auto cur_pos = playhead_position_in_audio_thread ();
  const auto new_pos = dsp::playhead_position_after_adding_frames (
    cur_pos, nframes, transport_snapshot.loop_enabled (),
    transport_snapshot.loop_range_positions ().first,
    transport_snapshot.loop_range_positions ().second);
  playhead_.advance_processing (new_pos - cur_pos);
}

bool
Transport::can_user_move_playhead () const
{
  return !isRecordingActive ();
}

void
Transport::move_playhead (TimelineTick target_ticks, bool set_cue_point)
{
  // Negative timeline positions are invalid
  assert (target_ticks >= TimelineTick{});

  /* if currently recording, do nothing */
  if (!can_user_move_playhead ())
    {
      z_info ("currently recording - refusing to move playhead manually");
      return;
    }

  /* move to new pos */
  playhead_adapter_->set_ticks (target_ticks);

  if (set_cue_point)
    {
      /* move cue point */
      cue_position_->set_ticks (target_ticks);
    }
}

bool
Transport::position_is_inside_punch_range (const units::sample_t pos) const
{
  const auto &tm = playhead_.get_tempo_map ();
  return pos >= tm.tick_to_samples_rounded (punch_in_position_->asTick ())
         && pos < tm.tick_to_samples_rounded (punch_out_position_->asTick ());
}

void
to_json (nlohmann::json &j, const Transport &transport)
{
  j = nlohmann::json{
    { Transport::kPlayheadKey,     transport.playhead_             },
    { Transport::kCuePosKey,       *transport.cue_position_        },
    { Transport::kLoopStartPosKey, *transport.loop_start_position_ },
    { Transport::kLoopEndPosKey,   *transport.loop_end_position_   },
    { Transport::kPunchInPosKey,   *transport.punch_in_position_   },
    { Transport::kPunchOutPosKey,  *transport.punch_out_position_  },
    { Transport::kLoopEnabledKey,  transport.loopEnabled ()        },
    { Transport::kPunchEnabledKey, transport.punchEnabled ()       },
  };
}

void
from_json (const nlohmann::json &j, Transport &transport)
{
  // All fields are optional: an absent field keeps its current value
  if (j.contains (Transport::kPlayheadKey))
    {
      j.at (Transport::kPlayheadKey).get_to (transport.playhead_);
      transport.playhead ()->set_ticks (transport.playhead_.position_ticks ());
    }
  if (j.contains (Transport::kCuePosKey))
    {
      j.at (Transport::kCuePosKey).get_to (*transport.cue_position_);
    }
  if (j.contains (Transport::kLoopStartPosKey))
    {
      j.at (Transport::kLoopStartPosKey).get_to (*transport.loop_start_position_);
    }
  if (j.contains (Transport::kLoopEndPosKey))
    {
      j.at (Transport::kLoopEndPosKey).get_to (*transport.loop_end_position_);
    }
  if (j.contains (Transport::kPunchInPosKey))
    {
      j.at (Transport::kPunchInPosKey).get_to (*transport.punch_in_position_);
    }
  if (j.contains (Transport::kPunchOutPosKey))
    {
      j.at (Transport::kPunchOutPosKey).get_to (*transport.punch_out_position_);
    }
  if (j.contains (Transport::kLoopEnabledKey))
    {
      transport.setLoopEnabled (j.at (Transport::kLoopEnabledKey).get<bool> ());
    }
  if (j.contains (Transport::kPunchEnabledKey))
    {
      transport.setPunchEnabled (
        j.at (Transport::kPunchEnabledKey).get<bool> ());
    }
  transport.publish_rt_state ();
}
}
