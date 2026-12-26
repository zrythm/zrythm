// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "dsp/tick_types.h"
#include "frontends/gui/qquick/waveform_canvas_item.h"
#include "frontends/gui/qquick/waveform_canvas_renderer.h"
#include "structure/arrangement/audio_clip.h"
#include "utils/units.h"

#include <QPointer>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::dsp
{
struct RenderedAudioClip;
}

namespace zrythm::frontends::gui::qquick
{

/**
 * @brief AudioClip-specific waveform canvas.
 *
 * Supports two display modes:
 * - RenderedClip: shows the clip's rendered playback audio (clip start,
 *   loops, gain, timestretch), held as one rendered clip.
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

  structure::arrangement::AudioClip * audioClip () const { return audio_clip_; }
  void setAudioClip (structure::arrangement::AudioClip * clip);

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
  void tempoMapChanged ();
  void displayModeChanged ();

protected:
  void componentComplete () override;

private:
  /**
   * @brief Snapshot of clip properties that affect the rendered audio.
   */
  struct ClipSnapshot
  {
    /** Samples of the clip start marker after the clip position. */
    units::sample_t clip_start_samples{};
    /** Samples of the loop start marker after the clip start marker. */
    units::sample_t loop_start_samples{};
    /** Samples of the loop end marker after the clip start marker. */
    units::sample_t loop_end_samples{};
    /** Samples from the clip position to the clip end. */
    units::sample_t length_samples{};
    float           gain{ 1.0f };
    /** Whether the clip plays its audio source once, as
     * ClipRenderer::plays_the_source_once() tells. */
    bool plays_the_source_once{};

    friend bool
    operator== (const ClipSnapshot &, const ClipSnapshot &) = default;

    /** Returns whether @p other has the same clip start marker, loop
     * markers and gain as this snapshot. The loop end of a clip that
     * tracks its bounds moves with its end, so its distance from the clip
     * end is compared. */
    [[nodiscard]] bool
    has_same_markers_and_gain (const ClipSnapshot &other) const
    {
      return clip_start_samples == other.clip_start_samples
             && loop_start_samples == other.loop_start_samples
             && loop_end_samples - length_samples
                  == other.loop_end_samples - other.length_samples
             && gain == other.gain;
    }

    /** Returns whether @p other has the same markers and gain as this
     * snapshot, and a shorter length. */
    [[nodiscard]] bool is_longer_than (const ClipSnapshot &other) const
    {
      return length_samples > other.length_samples
             && has_same_markers_and_gain (other);
    }
  };

  ClipSnapshot take_snapshot () const;

private Q_SLOTS:
  void handle_property_change ();
  void schedule_rerender ();

  /**
   * @brief Shows the frames that were appended to the audio source of the
   * clip, with one render per event loop pass.
   *
   * @param first_new_frame The number of frames of the audio source of the
   * clip before this append.
   */
  void handle_frames_appended (units::sample_t first_new_frame);

  /// Re-renders the buffer without comparing the snapshot.
  void rerender ();
  /// Shows the frames appended to the audio source of the clip from
  /// @p first_new_frame on.
  void show_appended_frames (units::sample_t first_new_frame);

private:
  void populate_buffer ();
  void cancel_pending_rerender ();
  void connect_audio_source_signals ();

  QPointer<structure::arrangement::AudioClip> audio_clip_;
  std::vector<QMetaObject::Connection>        clip_connections_;
  std::vector<QMetaObject::Connection>        source_connections_;
  QPointer<QObject>                           tempo_map_;
  std::vector<QMetaObject::Connection>        tempo_map_connections_;
  ClipSnapshot                                last_snapshot_;
  DisplayMode display_mode_{ DisplayMode::RenderedClip };
  uint64_t    rerender_token_{};
  bool        rerender_pending_{};
  /// First frame that the appends since the last render of the clip added,
  /// while their render waits in the event loop.
  std::optional<units::sample_t> pending_first_new_frame_;
  /** Rendered audio of the RenderedClip mode. */
  std::shared_ptr<const dsp::RenderedAudioClip> rendered_clip_;
  // Cached on the main thread; computeFrameMapping() runs on Qt Quick's render
  // thread during synchronizeData().
  dsp::ContentTick  source_content_ticks_;
  dsp::TimelineTick source_timeline_ticks_;
};

} // namespace zrythm::frontends::gui::qquick
