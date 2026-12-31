// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "dsp/file_audio_source.h"
#include "dsp/position.h"
#include "dsp/rendered_clip.h"
#include "dsp/rendered_clip_reader.h"
#include "frontends/gui/qquick/audio_clip_waveform_canvas_item.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/audio_source_object.h"
#include "structure/arrangement/fadeable_object.h"
#include "structure/arrangement/timeline_data_provider.h"
#include "structure/tracks/track_processor.h"
#include "utils/logger.h"
#include "utils/units.h"

#include <QMetaObject>

#include <au/math.hh>

namespace zrythm::frontends::gui::qquick
{

AudioClipWaveformCanvasItem::AudioClipWaveformCanvasItem (QQuickItem * parent)
    : WaveformCanvasItem (parent)
{
}

AudioClipWaveformCanvasItem::~AudioClipWaveformCanvasItem ()
{
  end_display ();
}

std::optional<WaveformLoopRegion>
AudioClipWaveformCanvasItem::loopPreviewRegion () const
{
  if (
    display_mode_ != DisplayMode::RenderedClip || !loopPreview ()
    || rendered_clip_ == nullptr || rendered_clip_->repeats ()
    || loop_start_samples_ < units::samples (0)
    || loop_end_samples_ <= loop_start_samples_)
    return std::nullopt;
  return WaveformLoopRegion{
    .start = loop_start_samples_,
    .end = loop_end_samples_,
  };
}

void
AudioClipWaveformCanvasItem::handleClipChange ()
{
  if (audio_clip_ == nullptr || display_mode_ != DisplayMode::RenderedClip)
    return;
  schedule_request ();
}

void
AudioClipWaveformCanvasItem::handleRenderEnded (
  const structure::arrangement::AudioClip * clip)
{
  if (
    audio_clip_ == nullptr || display_mode_ != DisplayMode::RenderedClip
    || clip != audio_clip_.data ())
    return;
  if (
    const auto render = audio_provider ()->render_of_clip (*audio_clip_, *this);
    render != nullptr)
    show_render (render);
}

void
AudioClipWaveformCanvasItem::handleFadeChange ()
{
  if (audio_clip_ == nullptr || display_mode_ != DisplayMode::RenderedClip)
    return;
  if (update_fades ())
    notifyBufferChanged ();
}

void
AudioClipWaveformCanvasItem::handle_frames_appended (
  units::sample_t first_new_frame)
{
  if (audio_clip_ == nullptr)
    return;
  if (display_mode_ != DisplayMode::RenderedClip)
    {
      schedule_request ();
      return;
    }
  if (pending_full_render_)
    return;
  if (pending_first_new_frame_.has_value ())
    {
      pending_first_new_frame_ =
        min (*pending_first_new_frame_, first_new_frame);
    }
  else
    {
      pending_first_new_frame_ = first_new_frame;
    }
  schedule_request ();
}

void
AudioClipWaveformCanvasItem::componentComplete ()
{
  WaveformCanvasItem::componentComplete ();
  cancel_pending_rerender ();
  if (audio_clip_ != nullptr)
    populate_buffer ();
}

structure::arrangement::AudioTimelineDataProvider *
AudioClipWaveformCanvasItem::audio_provider ()
{
  structure::arrangement::AudioTimelineDataProvider * provider = nullptr;
  if (track_ != nullptr)
    {
      if (
        auto * processor = track_->get_track_processor ();
        processor != nullptr && processor->is_audio ())
        {
          provider = &processor->timeline_audio_data_provider ();
        }
    }
  if (provider == nullptr)
    {
      if (own_provider_ == nullptr)
        {
          own_provider_ = std::make_unique<
            structure::arrangement::AudioTimelineDataProvider> ();
        }
      provider = own_provider_.get ();
    }
  if (connected_provider_.data () != provider)
    {
      QObject::disconnect (provider_connection_);
      connected_provider_ = provider;
      provider_connection_ = QObject::connect (
        provider,
        &structure::arrangement::AudioTimelineDataProvider::renderOfClipEnded,
        this, &AudioClipWaveformCanvasItem::handleRenderEnded,
        Qt::ConnectionType::QueuedConnection);
    }
  return provider;
}

void
AudioClipWaveformCanvasItem::end_display ()
{
  if (!displays_clip_ || audio_clip_ == nullptr)
    return;
  if (const auto provider = connected_provider_.data (); provider != nullptr)
    provider->end_display_of_clip (*audio_clip_, *this);
  displays_clip_ = false;
}

bool
AudioClipWaveformCanvasItem::update_loop_region ()
{
  const auto loop_start_before = loop_start_samples_;
  const auto loop_end_before = loop_end_samples_;
  if (audio_clip_ == nullptr)
    {
      loop_start_samples_ = units::samples (0);
      loop_end_samples_ = units::samples (0);
    }
  else
    {
      const auto &tempo_map = audio_clip_->get_tempo_map ();
      const auto  clip_position_samples =
        tempo_map.tick_to_samples_rounded (audio_clip_->position ()->asTick ());
      auto * warp = audio_clip_->contentWarp ();

      // Loop positions are content-space. Their samples are counted from the
      // clip position on the timeline, through ContentTimeWarp.
      const auto content_offset_samples =
        [&] (dsp::ContentPosition * pos) -> units::sample_t {
        if (pos == nullptr || warp == nullptr)
          return units::samples (0);
        return (
          warp->contentToTimelineSamples (pos->asTick ())
          - clip_position_samples);
      };

      const auto clip_start_samples =
        content_offset_samples (audio_clip_->clipStartPosition ());
      // The rendered clip starts at the clip start marker, so the samples of
      // the loop markers are counted from there.
      loop_start_samples_ =
        content_offset_samples (audio_clip_->loopStartPosition ())
        - clip_start_samples;
      loop_end_samples_ =
        content_offset_samples (audio_clip_->loopEndPosition ())
        - clip_start_samples;
    }
  return loop_start_samples_ != loop_start_before
         || loop_end_samples_ != loop_end_before;
}

bool
AudioClipWaveformCanvasItem::update_fades ()
{
  auto fades =
    audio_clip_ != nullptr
      ? structure::arrangement::get_user_fades (*audio_clip_)
      : std::vector<dsp::AudioFade>{};
  if (fades == user_fades_)
    return false;
  user_fades_ = std::move (fades);
  return true;
}

void
AudioClipWaveformCanvasItem::show_render (
  const std::shared_ptr<const dsp::RenderedAudioClip> &render)
{
  if (render == rendered_clip_)
    return;
  rendered_clip_ = render;
  setAudioBufferSource (
    rendered_clip_ != nullptr ? &rendered_clip_->samples : nullptr);
  notifyBufferChanged ();
}

void
AudioClipWaveformCanvasItem::request_display_render (
  std::optional<units::sample_t> first_new_frame)
{
  if (audio_clip_ == nullptr)
    return;
  const bool loop_region_changed = update_loop_region ();
  const bool fades_changed = update_fades ();
  displays_clip_ = true;
  auto * const provider = audio_provider ();
  const auto   render =
    first_new_frame.has_value ()
      ? provider->request_render_of_clip_from_source_frame (
          *audio_clip_, *first_new_frame, *this)
      : provider->request_render_of_clip (*audio_clip_, *this);
  const auto shown_before = rendered_clip_;
  if (render != nullptr)
    show_render (render);
  // Moved loop markers and changed fades repaint the waveform without a new
  // render.
  if (
    (loop_region_changed || fades_changed) && rendered_clip_ != nullptr
    && rendered_clip_ == shown_before)
    notifyBufferChanged ();
}

void
AudioClipWaveformCanvasItem::clear_audio ()
{
  pending_first_new_frame_.reset ();
  pending_full_render_ = false;
  end_display ();
  audio_buffer_ = juce::AudioSampleBuffer ();
  rendered_clip_.reset ();
  setAudioBufferSource (nullptr);
  displays_clip_ = false;
  loop_start_samples_ = units::samples (0);
  loop_end_samples_ = units::samples (0);
  user_fades_.clear ();
  source_content_ticks_ = {};
  source_timeline_ticks_ = {};
  notifyBufferChanged ();
}

void
AudioClipWaveformCanvasItem::populate_buffer ()
{
  // A render made here reads the source after the appends, so their queued
  // render has nothing to add.
  pending_first_new_frame_.reset ();
  pending_full_render_ = false;
  if (audio_clip_ == nullptr || audio_clip_->get_children_view ().empty ())
    {
      clear_audio ();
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
      displays_clip_ = false;
      loop_start_samples_ = units::samples (0);
      loop_end_samples_ = units::samples (0);
      user_fades_.clear ();
      source_content_ticks_ = audio_clip_->source_length_ticks ();
      source_timeline_ticks_ = audio_clip_->source_timeline_length_ticks ();
      notifyBufferChanged ();
      return;
    }

  audio_buffer_ = juce::AudioSampleBuffer ();
  if (rendered_clip_ != nullptr)
    show_render (nullptr);
  source_content_ticks_ = {};
  source_timeline_ticks_ = {};
  request_display_render (std::nullopt);
}

void
AudioClipWaveformCanvasItem::cancel_pending_rerender ()
{
  ++rerender_token_;
  rerender_pending_ = false;
  pending_first_new_frame_.reset ();
  pending_full_render_ = false;
}

void
AudioClipWaveformCanvasItem::schedule_request ()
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
AudioClipWaveformCanvasItem::schedule_rerender ()
{
  pending_first_new_frame_.reset ();
  pending_full_render_ = true;
  schedule_request ();
}

void
AudioClipWaveformCanvasItem::rerender ()
{
  rerender_pending_ = false;
  if (audio_clip_ == nullptr)
    return;
  connect_audio_source_signals ();
  if (display_mode_ == DisplayMode::UnwoundContent)
    {
      populate_buffer ();
      return;
    }
  if (audio_clip_->get_children_view ().empty ())
    {
      clear_audio ();
      return;
    }
  if (pending_full_render_)
    {
      pending_full_render_ = false;
      pending_first_new_frame_.reset ();
      request_display_render (std::nullopt);
      return;
    }
  if (pending_first_new_frame_.has_value ())
    {
      const auto first_new_frame = *pending_first_new_frame_;
      pending_first_new_frame_.reset ();
      request_display_render (first_new_frame);
      return;
    }
  pending_first_new_frame_.reset ();
  request_display_render (std::nullopt);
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
  if (display_mode_ == DisplayMode::RenderedClip)
    end_display ();
  display_mode_ = mode;
  cancel_pending_rerender ();
  if (isComponentComplete () && audio_clip_ != nullptr)
    populate_buffer ();
  Q_EMIT displayModeChanged ();
}

void
AudioClipWaveformCanvasItem::setTrack (structure::tracks::Track * track)
{
  if (track_ == track)
    return;
  end_display ();
  track_ = track;
  if (
    isComponentComplete () && audio_clip_ != nullptr
    && display_mode_ == DisplayMode::RenderedClip
    && !audio_clip_->get_children_view ().empty ())
    {
      cancel_pending_rerender ();
      request_display_render (std::nullopt);
    }
  Q_EMIT trackChanged ();
}

void
AudioClipWaveformCanvasItem::setAudioClip (
  structure::arrangement::AudioClip * clip)
{
  if (audio_clip_ == clip)
    return;
  end_display ();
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
          this, &AudioClipWaveformCanvasItem::handleClipChange));
      // Re-render when the warp map changes (e.g. switching to/from absolute
      // mode)
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_, &structure::arrangement::Clip::timelineLengthTicksChanged,
          this, &AudioClipWaveformCanvasItem::handleClipChange));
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
              schedule_request ();
          }));
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_, &structure::arrangement::AudioClip::gainChanged, this,
          &AudioClipWaveformCanvasItem::handleClipChange));
      // Repaint when the fades of the clip change, which leaves the render
      // of the clip as it is.
      if (auto * fade_range = audio_clip_->fadeRange (); fade_range != nullptr)
        {
          clip_connections_.push_back (
            QObject::connect (
              fade_range,
              &structure::arrangement::ArrangerObjectFadeRange::
                fadePropertiesChanged,
              this, &AudioClipWaveformCanvasItem::handleFadeChange));
        }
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
          &AudioClipWaveformCanvasItem::handleClipChange));
      clip_connections_.push_back (
        QObject::connect (
          audio_clip_->position (), &dsp::Position::positionChanged, this,
          &AudioClipWaveformCanvasItem::handleClipChange));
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
          SLOT (handleClipChange ())));
    }

  Q_EMIT tempoMapChanged ();
}

} // namespace zrythm::frontends::gui::qquick
