// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>

#include "dsp/file_audio_source.h"
#include "frontends/gui/qquick/audio_clip_waveform_canvas_item.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/audio_source_object.h"
#include "structure/arrangement/clip_renderer.h"

#include <QMetaObject>

namespace zrythm::frontends::gui::qquick
{

AudioClipWaveformCanvasItem::AudioClipWaveformCanvasItem (QQuickItem * parent)
    : WaveformCanvasItem (parent)
{
}

auto
AudioClipWaveformCanvasItem::take_snapshot () const -> ClipSnapshot
{
  ClipSnapshot snap;
  if (audio_clip_ == nullptr)
    return snap;

  const auto &tempo_map = audio_clip_->get_tempo_map ();
  const auto  clip_start_samples =
    tempo_map.tick_to_samples_rounded (audio_clip_->position ()->asTick ());

  // Loop positions are content-space — convert via ContentTimeWarp (handles
  // arbitrary warp markers). Returns samples relative to the clip start.
  auto *     warp = audio_clip_->contentWarp ();
  const auto content_offset_samples =
    [&] (dsp::ContentPosition * pos) -> int64_t {
    if (pos == nullptr || warp == nullptr)
      return 0;
    const auto abs_samples = warp->contentToTimelineSamples (pos->asTick ());
    return (abs_samples - clip_start_samples).in (units::samples);
  };

  // Fade lengths are plain project ticks from the clip start, not warped.
  // The lambda takes the position where the fade starts, counted from the
  // clip start.
  const auto unwarped_offset_samples = [&] (double ticks_from_start) -> int64_t {
    const auto abs_samples = tempo_map.tick_to_samples_rounded (
      audio_clip_->position ()->asTick ()
      + dsp::TimelineTick{ units::ticks (ticks_from_start) });
    return (abs_samples - clip_start_samples).in (units::samples);
  };

  snap.length_samples =
    (audio_clip_->get_end_position_samples (true) - clip_start_samples)
      .in (units::samples);
  snap.gain = audio_clip_->gain ();

  snap.clip_start_samples =
    content_offset_samples (audio_clip_->clipStartPosition ());
  snap.loop_start_samples =
    content_offset_samples (audio_clip_->loopStartPosition ());
  snap.loop_end_samples =
    content_offset_samples (audio_clip_->loopEndPosition ());

  auto * fade_range = audio_clip_->fadeRange ();
  if (fade_range != nullptr)
    {
      snap.fade_in_samples =
        unwarped_offset_samples (fade_range->fadeInLength ()->ticks ());
      const auto length_ticks = audio_clip_->length ()->ticks ();
      snap.fade_out_samples = unwarped_offset_samples (
        length_ticks - fade_range->fadeOutLength ()->ticks ());
    }

  return snap;
}

void
AudioClipWaveformCanvasItem::handle_property_change ()
{
  if (
    audio_clip_ == nullptr || display_mode_ == DisplayMode::UnwoundContent
    || audio_clip_->get_children_view ().empty ())
    return;

  const auto current = take_snapshot ();
  // Skip if nothing changed (multiple signals often fire for the same
  // underlying change — e.g., setSamples() cascades through loop/fade
  // signals even when those properties didn't change).
  if (current == last_snapshot_)
    return;

  const auto prev_samples = audio_buffer_.getNumSamples ();
  const auto new_samples = static_cast<int> (current.length_samples);

  // Fast path: if only the clip length grew (no structural changes
  // to loop, fades, or gain), serialize only the new portion and
  // append it to the existing buffer instead of re-reading the
  // entire clip.
  if (
    current.clip_start_samples == last_snapshot_.clip_start_samples
    && current.loop_start_samples == last_snapshot_.loop_start_samples
    && current.loop_end_samples == last_snapshot_.loop_end_samples
    && current.fade_in_samples == last_snapshot_.fade_in_samples
    && current.fade_out_samples == last_snapshot_.fade_out_samples
    && current.gain == last_snapshot_.gain && new_samples > prev_samples)
    {
      // Compute the absolute timeline tick positions at the old and new
      // buffer ends. prev_samples/new_samples are relative to the clip
      // start, so we must add the clip's absolute sample position before
      // converting to ticks.
      const auto &tempo_map = audio_clip_->get_tempo_map ();
      const auto  clip_start_samples =
        tempo_map.tick_to_samples_rounded (audio_clip_->position ()->asTick ())
          .in (units::samples);
      const auto prev_end_tick = tempo_map.samples_to_tick (
        units::precise_sample_t (
          units::samples (clip_start_samples + prev_samples)));
      const auto new_end_tick = tempo_map.samples_to_tick (
        units::precise_sample_t (
          units::samples (clip_start_samples + new_samples)));

      juce::AudioSampleBuffer new_data;
      structure::arrangement::ClipRenderer::serialize_to_buffer (
        *audio_clip_, new_data, std::make_pair (prev_end_tick, new_end_tick));

      audio_buffer_.setSize (2, new_samples, true, true, false);

      const auto new_data_samples = new_data.getNumSamples ();
      // The delta window above is derived via a samples→tick→samples
      // round-trip, which can drift by ±1 sample per leg and make
      // new_data_samples exceed the room left in the buffer. Clamp the copy
      // length to the available space to avoid overrunning audio_buffer_.
      const auto to_copy =
        std::clamp (new_data_samples, 0, new_samples - prev_samples);
      for (int ch = 0; ch < 2; ++ch)
        {
          audio_buffer_.copyFrom (ch, prev_samples, new_data, ch, 0, to_copy);
        }
    }
  else
    {
      // Structural change (loop, fade, gain, or shrink) — full re-serialize.
      structure::arrangement::ClipRenderer::serialize_to_buffer (
        *audio_clip_, audio_buffer_);
    }

  last_snapshot_ = current;
  notifyBufferChanged ();
}

void
AudioClipWaveformCanvasItem::componentComplete ()
{
  WaveformCanvasItem::componentComplete ();
  cancel_pending_reserialize ();
  if (audio_clip_ != nullptr)
    populate_buffer ();
}

void
AudioClipWaveformCanvasItem::populate_buffer ()
{
  if (audio_clip_ == nullptr || audio_clip_->get_children_view ().empty ())
    {
      audio_buffer_ = juce::AudioSampleBuffer ();
      last_snapshot_ = {};
      source_content_ticks_ = {};
      source_timeline_ticks_ = {};
      notifyBufferChanged ();
      return;
    }

  if (display_mode_ == DisplayMode::UnwoundContent)
    {
      audio_buffer_ = structure::arrangement::AudioFunction::
        audio_clip_content_window (*audio_clip_);
      last_snapshot_ = {};
      source_content_ticks_ = audio_clip_->source_length_ticks ();
      source_timeline_ticks_ = audio_clip_->source_timeline_length_ticks ();
    }
  else
    {
      last_snapshot_ = take_snapshot ();
      source_content_ticks_ = {};
      source_timeline_ticks_ = {};
      structure::arrangement::ClipRenderer::serialize_to_buffer (
        *audio_clip_, audio_buffer_);
    }
  notifyBufferChanged ();
}

void
AudioClipWaveformCanvasItem::cancel_pending_reserialize ()
{
  ++reserialize_token_;
  reserialize_pending_ = false;
}

void
AudioClipWaveformCanvasItem::schedule_reserialize ()
{
  if (!isComponentComplete () || reserialize_pending_)
    return;
  reserialize_pending_ = true;
  const auto token = ++reserialize_token_;
  QMetaObject::invokeMethod (
    this,
    [this, token] {
      if (token != reserialize_token_)
        return;
      reserialize ();
    },
    Qt::QueuedConnection);
}

void
AudioClipWaveformCanvasItem::reserialize ()
{
  reserialize_pending_ = false;
  if (audio_clip_ == nullptr)
    return;
  connect_audio_source_signals ();
  populate_buffer ();
}

void
AudioClipWaveformCanvasItem::connect_audio_source_signals ()
{
  for (auto &connection : source_connections_)
    QObject::disconnect (connection);
  source_connections_.clear ();
  if (audio_clip_ == nullptr)
    return;

  const auto source_objects =
    audio_clip_->structure::arrangement::ArrangerObjectOwner<
      structure::arrangement::AudioSourceObject>::get_children_view ();
  if (source_objects.empty ())
    return;
  auto * source_object = source_objects.front ();
  // Watch the source object's own propertiesChanged and the samplesChanged
  // of the source it currently points at.
  source_connections_.push_back (
    QObject::connect (
      source_object, &structure::arrangement::ArrangerObject::propertiesChanged,
      this, &AudioClipWaveformCanvasItem::schedule_reserialize));
  source_connections_.push_back (
    QObject::connect (
      &source_object->file_audio_source (), &dsp::FileAudioSource::samplesChanged,
      this, &AudioClipWaveformCanvasItem::schedule_reserialize));
}

std::vector<int64_t>
AudioClipWaveformCanvasItem::computeFrameMapping (
  int    canvas_width,
  double reference_width,
  double reference_x) const
{
  if (audio_clip_ == nullptr)
    return {};

  if (display_mode_ == DisplayMode::UnwoundContent)
    {
      const auto total_frames =
        static_cast<int64_t> (audio_buffer_.getNumSamples ());
      const auto * warp = audio_clip_->contentWarp ();
      if (warp == nullptr)
        {
          return compute_linear_frame_mapping (
            canvas_width, reference_width, reference_x, total_frames);
        }
      return compute_source_frame_mapping (
        canvas_width, reference_width, reference_x, *warp,
        source_content_ticks_, source_timeline_ticks_, total_frames);
    }

  const auto &tempo_map = audio_clip_->get_tempo_map ();
  return compute_timeline_frame_mapping (
    canvas_width, reference_width, reference_x, tempo_map,
    audio_clip_->position ()->asTick (), audio_clip_->timelineLengthTicks ());
}

void
AudioClipWaveformCanvasItem::setDisplayMode (DisplayMode mode)
{
  if (display_mode_ == mode)
    return;
  display_mode_ = mode;
  cancel_pending_reserialize ();
  if (isComponentComplete () && audio_clip_ != nullptr)
    populate_buffer ();
  Q_EMIT displayModeChanged ();
}

void
AudioClipWaveformCanvasItem::setAudioClip (
  structure::arrangement::AudioClip * clip)
{
  if (audio_clip_ == clip)
    return;
  audio_clip_ = clip;
  cancel_pending_reserialize ();

  // Disconnect old signal connections from previous clip
  for (auto &connection : clip_connections_)
    QObject::disconnect (connection);
  clip_connections_.clear ();
  for (auto &connection : source_connections_)
    QObject::disconnect (connection);
  source_connections_.clear ();

  if (isComponentComplete ())
    populate_buffer ();

  if (audio_clip_ != nullptr)
    {
      connect_audio_source_signals ();

      // Re-serialize when loop points or bounds change
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_, &structure::arrangement::Clip::loopablePropertiesChanged,
          this, &AudioClipWaveformCanvasItem::handle_property_change,
          Qt::ConnectionType::QueuedConnection));
      // Re-serialize when warp map changes (e.g. switching to/from absolute mode)
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_, &structure::arrangement::Clip::timelineLengthTicksChanged,
          this, &AudioClipWaveformCanvasItem::handle_property_change,
          Qt::ConnectionType::QueuedConnection));
      // Re-serialize when the clip's source or transform entries change
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_, &structure::arrangement::AudioClip::renderedAudioChanged,
          this, &AudioClipWaveformCanvasItem::schedule_reserialize));
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_, &structure::arrangement::Clip::contentChanged, this,
          &AudioClipWaveformCanvasItem::schedule_reserialize));
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_,
          &structure::arrangement::AudioClip::sourceLengthTicksChanged, this,
          [this] {
            if (display_mode_ == DisplayMode::UnwoundContent)
              schedule_reserialize ();
          }));
      // Refresh unwound waveforms on warp changes without rebuilding the
      // source buffer
      if (auto * warp = audio_clip_->contentWarp (); warp != nullptr)
        {
          clip_connections_.push_back (
            QObject::connect (
              warp, &dsp::ContentTimeWarp::mapChanged, this, [this] {
                if (
                  audio_clip_ != nullptr
                  && display_mode_ == DisplayMode::UnwoundContent)
                  {
                    source_content_ticks_ = audio_clip_->source_length_ticks ();
                    source_timeline_ticks_ =
                      audio_clip_->source_timeline_length_ticks ();
                    notifyBufferChanged ();
                  }
              }));
        }
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_->length (), &dsp::Position::positionChanged, this,
          &AudioClipWaveformCanvasItem::handle_property_change,
          Qt::ConnectionType::QueuedConnection));
      auto * fade_range = audio_clip_->fadeRange ();
      if (fade_range != nullptr)
        {
          clip_connections_.push_back (
            QObject::connect (
              fade_range,
              &structure::arrangement::ArrangerObjectFadeRange::
                fadePropertiesChanged,
              this, &AudioClipWaveformCanvasItem::handle_property_change,
              Qt::ConnectionType::QueuedConnection));
        }
    }

  Q_EMIT audioClipChanged ();
}

void
AudioClipWaveformCanvasItem::setTempoMap (QObject * tempoMap)
{
  if (tempo_map_ == tempoMap)
    return;

  for (auto &connection : tempo_map_connections_)
    QObject::disconnect (connection);
  tempo_map_connections_.clear ();

  tempo_map_ = tempoMap;

  if (tempo_map_ != nullptr)
    {
      tempo_map_connections_.push_back (
        QObject::connect (
          tempo_map_, SIGNAL (tempoEventsChanged ()), this,
          SLOT (handle_property_change ()),
          Qt::ConnectionType::QueuedConnection));
    }

  Q_EMIT tempoMapChanged ();
}

} // namespace zrythm::frontends::gui::qquick
