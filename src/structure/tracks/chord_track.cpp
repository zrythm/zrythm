// SPDX-FileCopyrightText: © 2018-2022, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>

#include "structure/tracks/chord_track.h"

namespace zrythm::structure::tracks
{

ChordTrack::ChordTrack (FinalTrackDependencies dependencies)
    : Track (
        Track::Type::Chord,
        PortType::Midi,
        PortType::Midi,
        TrackFeatures::Automation | TrackFeatures::Recording
          | TrackFeatures::Modulators,
        dependencies.to_base_dependencies ()),
      arrangement::ArrangerObjectOwner<ChordClip> (dependencies.registry_, *this),
      arrangement::ArrangerObjectOwner<ScaleObject> (dependencies.registry_, *this)
{
  icon_name_ = u8"gnome-icon-library-library-music-symbolic";

  processor_ = make_track_processor ();

  preview_timer_ = utils::make_qobject_unique<QTimer> (this);
  preview_timer_->setSingleShot (true);
  QObject::connect (
    preview_timer_.get (), &QTimer::timeout, this, &ChordTrack::stopPreview);

  QObject::connect (
    chordClips (), &arrangement::ArrangerObjectListModel::rowsInserted, this,
    [this] (const QModelIndex &, int first, int last) {
      for (int i = first; i <= last; ++i)
        {
          auto * clip_obj =
            qobject_cast<arrangement::Clip *> (chordClips ()->object_at (i));
          if (clip_obj != nullptr)
            {
              if (auto * tp = clip_obj->timebaseProvider ())
                tp->setSource (this->timebaseProvider ());
            }
        }
    });
}

void
init_from (
  ChordTrack            &obj,
  const ChordTrack      &other,
  utils::ObjectCloneType clone_type)
{
  init_from (
    static_cast<Track &> (obj), static_cast<const Track &> (other), clone_type);
  init_from (
    static_cast<arrangement::ArrangerObjectOwner<arrangement::ChordClip> &> (obj),
    static_cast<
      const arrangement::ArrangerObjectOwner<arrangement::ChordClip> &> (other),
    clone_type);
  init_from (
    static_cast<arrangement::ArrangerObjectOwner<arrangement::ScaleObject> &> (
      obj),
    static_cast<const arrangement::ArrangerObjectOwner<
      arrangement::ScaleObject> &> (other),
    clone_type);
}

auto
ChordTrack::get_scale_at (size_t index) const -> ScaleObject *
{
  return ArrangerObjectOwner<ScaleObject>::get_children_view ()[index];
}

auto
ChordTrack::get_scale_at_ticks (dsp::TimelineTick timeline_ticks) const
  -> ScaleObject *
{
  timeline_ticks =
    std::max (timeline_ticks, dsp::TimelineTick{ units::ticks (0.0) });

  auto view = std::ranges::reverse_view (
    ArrangerObjectOwner<ScaleObject>::get_children_view ());
  auto it = std::ranges::find_if (view, [timeline_ticks] (const auto &scale) {
    return scale->position ()->asTick () <= timeline_ticks;
  });

  return it != view.end () ? (*it) : nullptr;
}

auto
ChordTrack::get_chord_at_ticks (dsp::TimelineTick timeline_ticks) const
  -> ChordObject *
{
  timeline_ticks =
    std::max (timeline_ticks, dsp::TimelineTick{ units::ticks (0.0) });

  const auto timeline_frames =
    base_dependencies_.tempo_map_.get_tempo_map ().tick_to_samples_rounded (
      dsp::TimelineTick{ timeline_ticks });

  auto chord_clips_view = arrangement::ArrangerObjectOwner<
    arrangement::ChordClip>::get_children_view ();
  auto clip_var = std::ranges::find_if (
    chord_clips_view, [timeline_frames] (const auto &chord_clip) {
      return chord_clip->is_hit (timeline_frames, false);
    });
  if (clip_var == chord_clips_view.end ())
    return nullptr;

  const auto * clip = *clip_var;

  const auto played =
    clip->content_position_at_timeline (dsp::TimelineTick{ timeline_ticks });

  auto chord_objects_view = clip->get_children_view () | std::views::reverse;
  auto it = std::ranges::find_if (chord_objects_view, [&] (const auto &co) {
    return co->position ()->asTick () <= played;
  });

  return it != chord_objects_view.end () ? (*it) : nullptr;
}

auto
ChordTrack::chordAtTimelineTicks (double ticks) const -> ChordObject *
{
  return get_chord_at_ticks (dsp::TimelineTick{ units::ticks (ticks) });
}

auto
ChordTrack::scaleAtTimelineTicks (double ticks) const -> ScaleObject *
{
  return get_scale_at_ticks (dsp::TimelineTick{ units::ticks (ticks) });
}

void
ChordTrack::auditionChord (
  const zrythm::dsp::ChordDescriptor * descriptor,
  bool                                 on,
  midi_byte_t                          velocity)
{
  auto &audition_state = processor_->chord_audition_state ();
  if (on && descriptor != nullptr)
    audition_state.start (*descriptor, velocity);
  else if (!on && descriptor != nullptr)
    audition_state.stop (*descriptor);
  else
    audition_state.stopAll ();
}

void
ChordTrack::previewChord (
  const zrythm::dsp::ChordDescriptor * descriptor,
  int                                  duration_ms)
{
  if (descriptor == nullptr)
    return;

  auto &audition_state = processor_->chord_audition_state ();
  if (preview_timer_->isActive ())
    audition_state.stop (previewing_pitches_);

  previewing_pitches_ = descriptor->getMidiPitches ();
  audition_state.start (*descriptor);
  preview_timer_->start (duration_ms);
}

void
ChordTrack::stopPreview ()
{
  processor_->chord_audition_state ().stop (previewing_pitches_);
}

}
