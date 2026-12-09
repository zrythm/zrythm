// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <type_traits>
#include <utility>
#include <vector>

#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/tracks/track_all.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/tracklist.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/units.h"

#include "helpers/scoped_qcoreapplication.h"

#include <gtest/gtest.h>

namespace zrythm::structure::tracks
{

class TracklistTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    app_ = std::make_unique<test_helpers::ScopedQCoreApplication> ();
    tempo_map_ = std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
    tempo_map_wrapper_ = std::make_unique<dsp::TempoMapWrapper> (*tempo_map_);
    const FinalTrackDependencies track_deps{
      *tempo_map_wrapper_,
      registry_,
      SoloedTracksExistGetter{ [] () { return false; } },
      {}
    };
    track_factory_ = std::make_unique<TrackFactory> ([track_deps] () {
      return track_deps;
    });
    tracklist_ = std::make_unique<Tracklist> (registry_);
  }

  /**
   * Adds a track of @p TrackT to the tracklist. A marker track also
   * becomes the tracklist's marker track.
   */
  template <FinalTrackSubclass TrackT> TrackT * add_track ()
  {
    track_refs_.push_back (track_factory_->create_empty_track<TrackT> ());
    tracklist_->collection ()->add_track (track_refs_.back ());
    auto * track = track_refs_.back ().template get_object_as<TrackT> ();
    if constexpr (std::is_same_v<TrackT, MarkerTrack>)
      tracklist_->singletonTracks ()->setMarkerTrack (track);
    return track;
  }

  /** Registers an arranger object and returns it. */
  template <typename ObjectT, typename... Args>
  ObjectT * make_object (Args &&... args)
  {
    object_refs_.push_back (
      utils::create_object<ObjectT> (
        registry_, *tempo_map_wrapper_, std::forward<Args> (args)...));
    return object_refs_.back ().template get_object_as<ObjectT> ();
  }

  utils::ObjectRegistry                                 registry_;
  std::unique_ptr<test_helpers::ScopedQCoreApplication> app_;
  std::unique_ptr<dsp::TempoMap>                        tempo_map_;
  std::unique_ptr<dsp::TempoMapWrapper>                 tempo_map_wrapper_;
  std::unique_ptr<TrackFactory>                         track_factory_;
  std::vector<TrackUuidReference>                       track_refs_;
  std::vector<arrangement::ArrangerObjectUuidReference> object_refs_;
  std::unique_ptr<Tracklist>                            tracklist_;
};

// The lookups of the tracklist answer the track, the lane and the
// automation track that own an object of the timeline
TEST_F (TracklistTest, LookupsReturnTheOwnersOfTimelineObjects)
{
  auto * midi_track = add_track<MidiTrack> ();
  midi_track->lanes ()->create_missing_lanes (0);
  auto * lane = midi_track->lanes ()->getFirstLane ();
  auto * audio_track = add_track<AudioTrack> ();
  auto * marker_track = add_track<MarkerTrack> ();
  auto * midi_clip = make_object<arrangement::MidiClip> (registry_);
  lane->arrangement::ArrangerObjectOwner<arrangement::MidiClip>::add_object (
    object_refs_.back ());
  auto * audio_clip = make_object<arrangement::AudioClip> (registry_);
  lane->arrangement::ArrangerObjectOwner<arrangement::AudioClip>::add_object (
    object_refs_.back ());
  auto * automation_clip = make_object<arrangement::AutomationClip> (registry_);
  auto * automation_track =
    audio_track->automationTracklist ()->automation_track_at (0);
  automation_track->arrangement::ArrangerObjectOwner<
    arrangement::AutomationClip>::add_object (object_refs_.back ());
  auto * marker =
    make_object<arrangement::Marker> (arrangement::Marker::MarkerType::Custom);
  marker_track->arrangement::ArrangerObjectOwner<
    arrangement::Marker>::add_object (object_refs_.back ());

  EXPECT_EQ (tracklist_->getTrackForTimelineObject (midi_clip), midi_track);
  EXPECT_EQ (tracklist_->getTrackForTimelineObject (audio_clip), midi_track);
  EXPECT_EQ (tracklist_->getTrackLaneForObject (midi_clip), lane);
  EXPECT_EQ (tracklist_->getTrackLaneForObject (audio_clip), lane);
  EXPECT_EQ (
    tracklist_->getTrackForTimelineObject (automation_clip), audio_track);
  EXPECT_EQ (
    tracklist_->getAutomationTrackForObject (automation_clip), automation_track);
  EXPECT_EQ (tracklist_->getTrackForTimelineObject (marker), marker_track);
}

// The lookups answer null for an object that no track holds: a null
// object, an object inside a clip and a clip attached to nothing
TEST_F (TracklistTest, LookupsReturnNullForAnObjectNoTrackHolds)
{
  auto * midi_track = add_track<MidiTrack> ();
  midi_track->lanes ()->create_missing_lanes (0);
  auto * lane = midi_track->lanes ()->getFirstLane ();
  auto * midi_clip = make_object<arrangement::MidiClip> (registry_);
  lane->arrangement::ArrangerObjectOwner<arrangement::MidiClip>::add_object (
    object_refs_.back ());
  auto * note = make_object<arrangement::MidiNote> ();
  midi_clip->arrangement::ArrangerObjectOwner<arrangement::MidiNote>::add_object (
    object_refs_.back ());
  auto * detached_clip = make_object<arrangement::AudioClip> (registry_);

  EXPECT_EQ (tracklist_->getTrackForTimelineObject (nullptr), nullptr);
  EXPECT_EQ (tracklist_->getTrackLaneForObject (nullptr), nullptr);
  EXPECT_EQ (tracklist_->getTrackForTimelineObject (note), nullptr);
  EXPECT_EQ (tracklist_->getTrackLaneForObject (note), nullptr);
  EXPECT_EQ (tracklist_->getTrackForTimelineObject (detached_clip), nullptr);
  EXPECT_EQ (tracklist_->getTrackLaneForObject (detached_clip), nullptr);
}

} // namespace zrythm::structure::tracks
