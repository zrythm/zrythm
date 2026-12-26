// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstdint>
#include <expected>
#include <optional>

#include "dsp/file_audio_source.h"
#include "dsp/position.h"
#include "dsp/rendered_clip.h"
#include "frontends/gui/qquick/audio_clip_waveform_canvas_item.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/audio_source_object.h"
#include "structure/arrangement/clip_renderer.h"
#include "utils/logger.h"
#include "utils/units.h"

#include <QMetaObject>

#include <au/math.hh>

namespace zrythm::frontends::gui::qquick
{

namespace
{

/** Returns the rendered clip of @p rendered, or nullptr after a warning
 * that names @p clip and the reason of the error. */
std::shared_ptr<const dsp::RenderedAudioClip>
unpack_render (
  const structure::arrangement::AudioClip &clip,
  const std::expected<
    std::shared_ptr<const dsp::RenderedAudioClip>,
    structure::arrangement::ClipRenderError> &rendered)
{
  if (!rendered.has_value ())
    {
      z_warning (
        "Cannot show the audio of clip {}: {}", clip.get_uuid (),
        structure::arrangement::to_string (rendered.error ()));
      return nullptr;
    }
  return *rendered;
}

} // namespace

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
  auto * warp = audio_clip_->contentWarp ();

  // Loop positions are content-space. Their samples are counted from the
  // clip position on the timeline, through ContentTimeWarp.
  const auto content_offset_samples =
    [&] (dsp::ContentPosition * pos) -> units::sample_t {
    if (pos == nullptr || warp == nullptr)
      return units::samples (0);
    const auto abs_samples = warp->contentToTimelineSamples (pos->asTick ());
    return abs_samples - clip_start_samples;
  };

  snap.length_samples =
    audio_clip_->get_end_position_samples (true) - clip_start_samples;
  snap.gain = audio_clip_->gain ();

  snap.clip_start_samples =
    content_offset_samples (audio_clip_->clipStartPosition ());
  // The rendered clip starts at the clip start marker, so the samples of
  // the loop markers are counted from there.
  snap.loop_start_samples =
    content_offset_samples (audio_clip_->loopStartPosition ())
    - snap.clip_start_samples;
  snap.loop_end_samples =
    content_offset_samples (audio_clip_->loopEndPosition ())
    - snap.clip_start_samples;
  snap.plays_the_source_once =
    structure::arrangement::ClipRenderer::plays_the_source_once (*audio_clip_);

  return snap;
}

std::optional<WaveformLoopRegion>
AudioClipWaveformCanvasItem::loopPreviewRegion () const
{
  const auto &snapshot = last_snapshot_;
  if (
    display_mode_ != DisplayMode::RenderedClip || !loopPreview ()
    || rendered_clip_ == nullptr || rendered_clip_->repeats ()
    || snapshot.loop_start_samples < units::samples (0)
    || snapshot.loop_end_samples <= snapshot.loop_start_samples)
    return std::nullopt;
  return WaveformLoopRegion{
    .start = snapshot.loop_start_samples,
    .end = snapshot.loop_end_samples,
  };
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
  // underlying change).
  if (current == last_snapshot_)
    return;

  // When only the length of the clip grew, and the clip plays its source
  // once as the last render does, the audio of the new part is appended to
  // the last render. A recording grows its clip with every packet.
  const bool grew_only =
    rendered_clip_ != nullptr && last_snapshot_.plays_the_source_once
    && current.plays_the_source_once && current.is_longer_than (last_snapshot_);
  // The number of samples of the last render, which an extension keeps.
  const auto earlier_render_length =
    rendered_clip_ != nullptr
      ? units::samples (rendered_clip_->samples.getNumSamples ())
      : units::samples (0);
  const auto rendered =
    grew_only
      ? structure::arrangement::ClipRenderer::extend_audio_render (
          *audio_clip_, *rendered_clip_)
      : structure::arrangement::ClipRenderer::render_audio (
          *audio_clip_, structure::arrangement::ClipRenderMode::Timeline);
  rendered_clip_ = unpack_render (*audio_clip_, rendered);
  setAudioBufferSource (
    rendered_clip_ != nullptr ? &rendered_clip_->samples : nullptr);
  last_snapshot_ = current;
  // A render of the whole clip reads the source after the appends, so their
  // queued render has nothing to add. An extension keeps the samples of the
  // earlier render, which were read before the appends, and reads the source
  // after the appends from the end of the earlier render on. The queued
  // render has something to add when the first appended frame lies before
  // that end.
  if (
    pending_first_new_frame_.has_value ()
    && (!grew_only || *pending_first_new_frame_ >= earlier_render_length))
    pending_first_new_frame_.reset ();
  notifyBufferChanged ();
}

void
AudioClipWaveformCanvasItem::handle_frames_appended (
  units::sample_t first_new_frame)
{
  // The appends that arrive before the queued render runs are shown by one
  // render. It starts at the first frame they appended. The render is
  // queued when the first of them arrives.
  if (pending_first_new_frame_.has_value ())
    {
      pending_first_new_frame_ =
        min (*pending_first_new_frame_, first_new_frame);
      return;
    }
  pending_first_new_frame_ = first_new_frame;
  QMetaObject::invokeMethod (
    this,
    [this] {
      const auto pending = pending_first_new_frame_;
      pending_first_new_frame_.reset ();
      if (pending.has_value ())
        show_appended_frames (*pending);
    },
    Qt::QueuedConnection);
}

void
AudioClipWaveformCanvasItem::show_appended_frames (
  units::sample_t first_new_frame)
{
  // The unwound content shows the whole source. The samples of the last
  // render are the frames of the source only when the clip played its
  // source once and kept its markers and gain, so the clip is rendered
  // again otherwise.
  if (
    display_mode_ != DisplayMode::RenderedClip || audio_clip_ == nullptr
    || rendered_clip_ == nullptr || !last_snapshot_.plays_the_source_once)
    {
      schedule_rerender ();
      return;
    }
  const auto current = take_snapshot ();
  if (!current.has_same_markers_and_gain (last_snapshot_))
    {
      schedule_rerender ();
      return;
    }

  // The render keeps its samples up to the first appended frame and reads
  // the rest again.
  rendered_clip_ = unpack_render (
    *audio_clip_,
    structure::arrangement::ClipRenderer::render_audio_from_source_frame (
      *audio_clip_, *rendered_clip_, first_new_frame));
  setAudioBufferSource (
    rendered_clip_ != nullptr ? &rendered_clip_->samples : nullptr);
  // The render shows the clip as it was when this snapshot was taken.
  last_snapshot_ = current;
  notifyBufferChanged ();
}

void
AudioClipWaveformCanvasItem::componentComplete ()
{
  WaveformCanvasItem::componentComplete ();
  cancel_pending_rerender ();
  if (audio_clip_ != nullptr)
    populate_buffer ();
}

void
AudioClipWaveformCanvasItem::populate_buffer ()
{
  // A render made here reads the source after the appends, so their queued
  // render has nothing to add.
  pending_first_new_frame_.reset ();
  if (audio_clip_ == nullptr || audio_clip_->get_children_view ().empty ())
    {
      audio_buffer_ = juce::AudioSampleBuffer ();
      rendered_clip_.reset ();
      setAudioBufferSource (nullptr);
      last_snapshot_ = {};
      source_content_ticks_ = {};
      source_timeline_ticks_ = {};
      notifyBufferChanged ();
      return;
    }

  if (display_mode_ == DisplayMode::UnwoundContent)
    {
      auto window = structure::arrangement::AudioFunction::
        audio_clip_content_window (*audio_clip_);
      audio_buffer_ = juce::AudioSampleBuffer ();
      if (window.has_value ())
        audio_buffer_ = std::move (*window);
      else
        z_warning (
          "Cannot show the audio source of clip {}: {}",
          audio_clip_->get_uuid (), window.error ());
      rendered_clip_.reset ();
      setAudioBufferSource (nullptr);
      last_snapshot_ = {};
      source_content_ticks_ = audio_clip_->source_length_ticks ();
      source_timeline_ticks_ = audio_clip_->source_timeline_length_ticks ();
    }
  else
    {
      audio_buffer_ = juce::AudioSampleBuffer ();
      const auto rendered = structure::arrangement::ClipRenderer::render_audio (
        *audio_clip_, structure::arrangement::ClipRenderMode::Timeline);
      rendered_clip_ = unpack_render (*audio_clip_, rendered);
      setAudioBufferSource (
        rendered_clip_ != nullptr ? &rendered_clip_->samples : nullptr);
      last_snapshot_ = take_snapshot ();
      source_content_ticks_ = {};
      source_timeline_ticks_ = {};
    }
  notifyBufferChanged ();
}

void
AudioClipWaveformCanvasItem::cancel_pending_rerender ()
{
  ++rerender_token_;
  rerender_pending_ = false;
}

void
AudioClipWaveformCanvasItem::schedule_rerender ()
{
  if (!isComponentComplete () || rerender_pending_)
    return;
  rerender_pending_ = true;
  const auto token = ++rerender_token_;
  QMetaObject::invokeMethod (
    this,
    [this, token] {
      if (token != rerender_token_)
        return;
      rerender ();
    },
    Qt::QueuedConnection);
}

void
AudioClipWaveformCanvasItem::rerender ()
{
  rerender_pending_ = false;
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
  // Watch the source object's own propertiesChanged, and the samplesChanged
  // and framesAppended of the source it currently points at.
  source_connections_.push_back (
    QObject::connect (
      source_object, &structure::arrangement::ArrangerObject::propertiesChanged,
      this, &AudioClipWaveformCanvasItem::schedule_rerender));
  source_connections_.push_back (
    QObject::connect (
      &source_object->file_audio_source (), &dsp::FileAudioSource::samplesChanged,
      this, &AudioClipWaveformCanvasItem::schedule_rerender));
  source_connections_.push_back (
    QObject::connect (
      &source_object->file_audio_source (), &dsp::FileAudioSource::framesAppended,
      this, &AudioClipWaveformCanvasItem::handle_frames_appended));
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
  cancel_pending_rerender ();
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
  cancel_pending_rerender ();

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

      // Re-render when loop points or bounds change
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_, &structure::arrangement::Clip::loopablePropertiesChanged,
          this, &AudioClipWaveformCanvasItem::handle_property_change,
          Qt::ConnectionType::QueuedConnection));
      // Re-render when warp map changes (e.g. switching to/from absolute mode)
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_, &structure::arrangement::Clip::timelineLengthTicksChanged,
          this, &AudioClipWaveformCanvasItem::handle_property_change,
          Qt::ConnectionType::QueuedConnection));
      // Re-render when the clip's source or transform entries change
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_, &structure::arrangement::AudioClip::renderedAudioChanged,
          this, &AudioClipWaveformCanvasItem::schedule_rerender));
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_, &structure::arrangement::Clip::contentChanged, this,
          &AudioClipWaveformCanvasItem::schedule_rerender));
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_,
          &structure::arrangement::AudioClip::sourceLengthTicksChanged, this,
          [this] {
            if (display_mode_ == DisplayMode::UnwoundContent)
              schedule_rerender ();
          }));
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_, &structure::arrangement::AudioClip::gainChanged, this,
          &AudioClipWaveformCanvasItem::handle_property_change,
          Qt::ConnectionType::QueuedConnection));
      // Refresh unwound waveforms on warp changes without rebuilding the
      // source buffer
      if (const auto * warp = audio_clip_->contentWarp (); warp != nullptr)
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
