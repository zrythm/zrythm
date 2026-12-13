// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstdint>
#include <vector>

#include "dsp/tick_types.h"
#include "frontends/gui/qquick/waveform_canvas_item.h"
#include "frontends/gui/qquick/waveform_canvas_renderer.h"
#include "structure/arrangement/audio_clip.h"

#include <QPointer>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::structure::arrangement
{
class AudioClip;
}

namespace zrythm::frontends::gui::qquick
{

/**
 * @brief AudioClip-specific waveform canvas.
 *
 * Supports two display modes:
 * - RenderedClip: renders the clip's serialized timeline playback audio
 *   (clip start, loops, bounds, gain, fades, timestretch), using a cached
 *   property snapshot to avoid redundant re-serializations.
 * - UnwoundContent: renders the clip's full audio source with enabled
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

  /// Only wrap when the clip is actually looped. Non-looped clips may still
  /// have default loop positions, which would cause false wrapping.
  bool hasLoop () const
  {
    return display_mode_ == DisplayMode::RenderedClip && audio_clip_ != nullptr
           && audio_clip_->looped ()
           && last_snapshot_.loop_end_samples > last_snapshot_.loop_start_samples;
  }

  /// Sample-space offset of the loop-start position relative to clip start
  /// (content-space, not buffer-space).
  int64_t loopStartFrame () const { return last_snapshot_.loop_start_samples; }
  int64_t loopEndFrame () const { return last_snapshot_.loop_end_samples; }
  int64_t clipStartFrame () const { return last_snapshot_.clip_start_samples; }

  /// Where the loop region begins in the serialized buffer. The buffer layout
  /// is: [intro: clip_start→loop_end] [loop: loop_start→loop_end] repeated.
  /// So the loop region starts at frame (loop_end - clip_start).
  int64_t loopRegionBufferStart () const
  {
    return last_snapshot_.loop_end_samples - last_snapshot_.clip_start_samples;
  }

  /// Computes a per-pixel frame mapping for the active display mode.
  ///
  /// In RenderedClip mode, maps pixels through the tempo map across the clip's
  /// timeline length. In UnwoundContent mode, maps pixels through the clip's
  /// ContentTimeWarp across the full source length.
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
   * @brief Snapshot of clip properties that affect the waveform.
   *
   * Compared against the current state to determine what changed and
   * whether an incremental append or full re-serialize is needed.
   */
  struct ClipSnapshot
  {
    int64_t clip_start_samples{};
    int64_t loop_start_samples{};
    int64_t loop_end_samples{};
    int64_t length_samples{};
    int64_t fade_in_samples{};
    int64_t fade_out_samples{};
    float   gain{ 1.0f };

    friend bool
    operator== (const ClipSnapshot &, const ClipSnapshot &) = default;
  };

  ClipSnapshot take_snapshot () const;

private Q_SLOTS:
  void handle_property_change ();
  void schedule_reserialize ();

  /// Re-serializes the whole buffer unconditionally, bypassing the snapshot
  /// comparison used for property changes.
  void reserialize ();

private:
  void populate_buffer ();
  void cancel_pending_reserialize ();
  void connect_audio_source_signals ();

  QPointer<structure::arrangement::AudioClip> audio_clip_;
  std::vector<QMetaObject::Connection>        clip_connections_;
  std::vector<QMetaObject::Connection>        source_connections_;
  QPointer<QObject>                           tempo_map_;
  std::vector<QMetaObject::Connection>        tempo_map_connections_;
  ClipSnapshot                                last_snapshot_;
  DisplayMode display_mode_{ DisplayMode::RenderedClip };
  uint64_t    reserialize_token_{};
  bool        reserialize_pending_{};
  // Cached on the main thread; computeFrameMapping() runs on Qt Quick's render
  // thread during synchronizeData().
  dsp::ContentTick  source_content_ticks_;
  dsp::TimelineTick source_timeline_ticks_;
};

} // namespace zrythm::frontends::gui::qquick
