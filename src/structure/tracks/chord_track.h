// SPDX-FileCopyrightText: © 2018-2020, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "dsp/chord_audition_state.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/arrangement/chord_clip.h"
#include "structure/arrangement/scale_object.h"
#include "structure/tracks/track.h"
#include "utils/qt.h"

#include <QTimer>

namespace zrythm::structure::tracks
{
/**
 * The ChordTrack class is responsible for managing the chord and scale
 * information in the project.
 */
class ChordTrack
    : public Track,
      public arrangement::ArrangerObjectOwner<arrangement::ChordClip>,
      public arrangement::ArrangerObjectOwner<arrangement::ScaleObject>
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("")
  DEFINE_ARRANGER_OBJECT_OWNER_QML_PROPERTIES (
    ChordTrack,
    chordClips,
    zrythm::structure::arrangement::ChordClip)
  DEFINE_ARRANGER_OBJECT_OWNER_QML_PROPERTIES (
    ChordTrack,
    scaleObjects,
    zrythm::structure::arrangement::ScaleObject)

public:
  using ScaleObject = arrangement::ScaleObject;
  using ChordClip = arrangement::ChordClip;
  using ChordObject = arrangement::ChordObject;
  using ScaleObjectPtr = ScaleObject *;

  ChordTrack (FinalTrackDependencies dependencies);

  // ========================================================================
  // QML Interface
  // ========================================================================

  /**
   * @brief Start or stop auditioning a chord.
   *
   * Thread-safe: delegates to ChordAuditionState which uses a lock-free
   * container for audio thread access.
   *
   * @param descriptor The chord descriptor to audition (or nullptr to stop all).
   * @param on True to start audition, false to stop.
   * @param velocity MIDI velocity for note-ons (defaults to
   * ChordAuditionState::kDefaultVelocity).
   */
  Q_INVOKABLE void auditionChord (
    const zrythm::dsp::ChordDescriptor * descriptor,
    bool                                 on,
    midi_byte_t velocity = dsp::ChordAuditionState::kDefaultVelocity);

  /**
   * Auditions @p descriptor for @p duration_ms milliseconds, then stops
   * automatically. Re-triggering stops the previous preview and restarts.
   */
  Q_INVOKABLE void previewChord (
    const zrythm::dsp::ChordDescriptor * descriptor,
    int                                  duration_ms = 400);

  /**
   * @brief Returns whether a timed preview is currently running.
   */
  Q_INVOKABLE bool isPreviewing () const { return preview_timer_->isActive (); }

  // ========================================================================

  ScaleObject * get_scale_at (size_t index) const;

  /**
   * Returns the ChordObject active at the given timeline position.
   *
   * Negative timeline ticks are clamped to 0 (this can happen when querying
   * the position of clip content located before the clip start of a clip
   * placed at the timeline origin).
   */
  ChordObject * get_chord_at_ticks (dsp::TimelineTick timeline_ticks) const;

  /**
   * Returns the ScaleObject active at the given timeline position.
   *
   * Negative timeline ticks are clamped to 0 (see @ref get_chord_at_ticks).
   */
  ScaleObject * get_scale_at_ticks (dsp::TimelineTick timeline_ticks) const;

  // ========================================================================
  // QML Interface
  // ========================================================================

  Q_INVOKABLE ChordObject * chordAtTimelineTicks (double ticks) const;
  Q_INVOKABLE ScaleObject * scaleAtTimelineTicks (double ticks) const;

  friend void init_from (
    ChordTrack            &obj,
    const ChordTrack      &other,
    utils::ObjectCloneType clone_type);

  std::string
  get_field_name_for_serialization (const ChordClip *) const override
  {
    return "clips";
  }
  std::string
  get_field_name_for_serialization (const ScaleObject *) const override
  {
    return "scales";
  }

private:
  friend void to_json (nlohmann::json &j, const ChordTrack &track)
  {
    to_json (j, static_cast<const Track &> (track));
    to_json (j, static_cast<const ArrangerObjectOwner<ChordClip> &> (track));
    to_json (j, static_cast<const ArrangerObjectOwner<ScaleObject> &> (track));
  }
  friend void from_json (const nlohmann::json &j, ChordTrack &track)
  {
    from_json (j, static_cast<Track &> (track));
    from_json (j, static_cast<ArrangerObjectOwner<ChordClip> &> (track));
    from_json (j, static_cast<ArrangerObjectOwner<ScaleObject> &> (track));
  }

  bool initialize ();

  /** Pitches currently being previewed (for stopPreview). */
  dsp::ChordDescriptor::ChordPitches previewing_pitches_;
  utils::QObjectUniquePtr<QTimer>    preview_timer_;

  void stopPreview ();
};

} // namespace zrythm::structure::tracks
