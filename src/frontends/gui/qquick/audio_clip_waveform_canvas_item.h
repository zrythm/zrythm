// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "dsp/tick_types.h"
#include "frontends/gui/qquick/waveform_canvas_item.h"
#include "frontends/gui/qquick/waveform_canvas_renderer.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/timeline_data_provider.h"
#include "structure/tracks/track.h"
#include "utils/units.h"

#include <QPointer>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::frontends::gui::qquick
{

/**
 * @brief AudioClip-specific waveform canvas.
 *
 * Supports two display modes:
 * - RenderedClip: shows the clip's rendered playback audio (clip start,
 *   loops, gain, timestretch). The render comes from the audio timeline
 *   data provider of the track, which shares it with the playback cache.
 *   A clip without a track has a provider of its own.
 * - UnwoundContent: shows the clip's full audio source with enabled
 *   transform entries applied, mapped through ContentTimeWarp with no loop
 *   wrapping or clip-start offset.
 */
class AudioClipWaveformCanvasItem : public WaveformCanvasItem
{
  Q_OBJECT
  QML_NAMED_ELEMENT (AudioClipWaveformCanvas)

  Q_PROPERTY (
    zrythm::structure::arrangement::AudioClip * audioClip READ audioClip WRITE
      setAudioClip NOTIFY audioClipChanged)
  Q_PROPERTY (
    zrythm::structure::tracks::Track * track READ track WRITE setTrack NOTIFY
      trackChanged)
  Q_PROPERTY (
    QObject * tempoMap READ tempoMap WRITE setTempoMap NOTIFY tempoMapChanged)
  Q_PROPERTY (
    DisplayMode displayMode READ displayMode WRITE setDisplayMode NOTIFY
      displayModeChanged)

public:
  enum class DisplayMode
  {
    RenderedClip = 0,
    UnwoundContent = 1,
  };
  Q_ENUM (DisplayMode)

  explicit AudioClipWaveformCanvasItem (QQuickItem * parent = nullptr);
  ~AudioClipWaveformCanvasItem () override;

  structure::arrangement::AudioClip * audioClip () const { return audio_clip_; }
  void setAudioClip (structure::arrangement::AudioClip * clip);

  structure::tracks::Track * track () const { return track_; }
  void                       setTrack (structure::tracks::Track * track);

  QObject * tempoMap () const { return tempo_map_; }
  void      setTempoMap (QObject * tempoMap);

  DisplayMode displayMode () const { return display_mode_; }
  void        setDisplayMode (DisplayMode mode);

  /** Returns the rendered clip of the RenderedClip mode, or nullptr. */
  const std::shared_ptr<const dsp::RenderedAudioClip> &renderedClip () const
  {
    return rendered_clip_;
  }

  /**
   * @brief Returns the loop region that the waveform repeats past the end of
   * the clip, or std::nullopt.
   *
   * The region is in samples from the clip start. It spans the loop
   * markers, at the samples where the time warp of the clip puts them after
   * the clip start marker. A rendered clip whose passes the tempo stretches
   * in different ways can hold the loop pass at other samples.
   *
   * The region has a value only in RenderedClip mode, during a loop
   * preview, with a rendered clip that does not repeat, and when the loop
   * starts at or after the clip start marker.
   */
  std::optional<WaveformLoopRegion> loopPreviewRegion () const;

  /**
   * @brief Returns the fades of the fade range of the clip, in samples from
   * the clip start.
   *
   * The fades are empty while the clip has no fade of its own and outside
   * the RenderedClip mode.
   */
  std::span<const dsp::AudioFade> userFades () const { return user_fades_; }

  /**
   * @brief Computes a per-pixel frame mapping for the active display mode.
   *
   * In RenderedClip mode, maps pixels through the tempo map across the
   * clip's timeline length. In UnwoundContent mode, maps pixels through the
   * clip's ContentTimeWarp across the full source length.
   */
  std::vector<int64_t> computeFrameMapping (
    int    canvas_width,
    double reference_width,
    double reference_x) const;

Q_SIGNALS:
  void audioClipChanged ();
  void trackChanged ();
  void tempoMapChanged ();
  void displayModeChanged ();

protected:
  void componentComplete () override;

private Q_SLOTS:
  /** Requests the render of the clip after a change that affects its
   * audio. */
  void handleClipChange ();

  /** Shows the render of the clip that ended at the provider. */
  void handleRenderEnded (const structure::arrangement::AudioClip * clip);

  /** Repaints the waveform after a change of the fades of the clip. */
  void handleFadeChange ();

private:
  /**
   * @brief Returns the provider that holds the render of the clip.
   *
   * This is the timeline audio data provider of the track when the track has
   * an audio processor, and a provider owned by this item otherwise.
   */
  structure::arrangement::AudioTimelineDataProvider * audio_provider ();

  /** Ends the waveform display that the clip holds at its provider. */
  void end_display ();

  /**
   * @brief Updates the cached samples of the loop markers from the clip.
   *
   * @return Whether a sample of a loop marker changed.
   */
  bool update_loop_region ();

  /**
   * @brief Updates the cached fades of the fade range of the clip.
   *
   * @return Whether a fade changed.
   */
  bool update_fades ();

  /**
   * @brief Shows @p render, or clears the shown audio when @p render is
   * null.
   *
   * A render that equals the shown render changes nothing.
   */
  void
  show_render (const std::shared_ptr<const dsp::RenderedAudioClip> &render);

  /**
   * @brief Updates the samples of the loop markers, asks the provider for
   * the render of the clip and shows it when the provider has it.
   *
   * The render shown before stays until a new render arrives. The waveform
   * is repainted when the loop markers moved and the shown render stayed.
   *
   * @param first_new_frame The number of frames of the audio source before
   * an append, or null when no frames were appended.
   */
  void request_display_render (std::optional<units::sample_t> first_new_frame);

  /**
   * @brief Requests the render of the clip on the next event loop pass.
   *
   * Requests that arrive before the event loop pass coalesce into one.
   */
  void schedule_request ();

  /**
   * @brief Requests the render of the clip again after a change of its
   * source content.
   *
   * Appended frames that wait for their render are read again with the
   * whole source.
   */
  void schedule_rerender ();

  void rerender ();

  /**
   * @brief Records the frames appended to the audio source of the clip,
   * with one render per event loop pass.
   *
   * @param first_new_frame The number of frames of the audio source of the
   * clip before this append.
   */
  void handle_frames_appended (units::sample_t first_new_frame);

  void populate_buffer ();
  /** Clears the shown audio and releases the waveform display. */
  void clear_audio ();
  void cancel_pending_rerender ();
  void connect_audio_source_signals ();

  QPointer<structure::arrangement::AudioClip> audio_clip_;
  QPointer<structure::tracks::Track>          track_;
  std::vector<QMetaObject::Connection>        clip_connections_;
  std::vector<QMetaObject::Connection>        source_connections_;
  QPointer<QObject>                           tempo_map_;
  std::vector<QMetaObject::Connection>        tempo_map_connections_;
  QMetaObject::Connection                     provider_connection_;
  QPointer<structure::arrangement::AudioTimelineDataProvider> connected_provider_;
  std::unique_ptr<structure::arrangement::AudioTimelineDataProvider>
              own_provider_;
  DisplayMode display_mode_{ DisplayMode::RenderedClip };
  uint64_t    rerender_token_{};
  bool        rerender_pending_{};
  /** Whether the clip holds a waveform display at the connected provider. */
  bool displays_clip_{};
  /** First frame that the appends since the last render of the clip added,
   * while their render waits in the event loop. */
  std::optional<units::sample_t> pending_first_new_frame_;
  /** Whether the pending request renders the whole clip again. */
  bool pending_full_render_{};
  /** Rendered audio of the RenderedClip mode. */
  std::shared_ptr<const dsp::RenderedAudioClip> rendered_clip_;
  // Cached on the main thread; loopPreviewRegion() runs on Qt Quick's render
  // thread during synchronizeData().
  units::sample_t loop_start_samples_;
  units::sample_t loop_end_samples_;
  // Cached on the main thread; read on Qt Quick's render thread during
  // synchronizeData().
  std::vector<dsp::AudioFade> user_fades_;
  // Cached on the main thread; computeFrameMapping() runs on Qt Quick's render
  // thread during synchronizeData().
  dsp::ContentTick  source_content_ticks_;
  dsp::TimelineTick source_timeline_ticks_;
};

} // namespace zrythm::frontends::gui::qquick
