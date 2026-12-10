// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/tempo_map.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/tracks/detached_lanes.h"
#include "structure/tracks/track_factory.h"
#include "utils/object_registry.h"

#include <gtest/gtest.h>

namespace zrythm::structure::tracks
{

class DetachedLanesTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    tempo_map_ = std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
    tempo_map_wrapper_ = std::make_unique<dsp::TempoMapWrapper> (*tempo_map_);
    SoloedTracksExistGetter soloed_tracks_exist_getter{ [] { return false; } };
    FinalTrackDependencies  dependencies{
      *tempo_map_wrapper_, registry_, soloed_tracks_exist_getter, {}
    };
    TrackFactory track_factory{ [dependencies] () -> FinalTrackDependencies {
      return dependencies;
    } };
    track_ref_ = track_factory.create_empty_track<MidiTrack> ();
    lane_list_ = track_ref_.get_object_as<MidiTrack> ()->lanes ();
  }

  static arrangement::ArrangerObjectOwner<arrangement::MidiClip> *
  midi_clip_owner (TrackLane * lane)
  {
    return static_cast<
      arrangement::ArrangerObjectOwner<arrangement::MidiClip> *> (lane);
  }

  /** A reference to @p lane, as the owner lane of a DetachedLanes. */
  std::optional<TrackLaneUuidReference> lane_ref_of (const TrackLane &lane)
  {
    return TrackLaneUuidReference (lane.get_uuid (), registry_);
  }

  std::unique_ptr<dsp::TempoMap>        tempo_map_;
  std::unique_ptr<dsp::TempoMapWrapper> tempo_map_wrapper_;
  utils::ObjectRegistry                 registry_;
  TrackUuidReference                    track_ref_{ registry_ };
  TrackLaneList *                       lane_list_{};
};

// reattach () puts the lanes a trim removed back at their positions,
// with their settings
TEST_F (DetachedLanesTest, ReattachPutsBackTheLanesATrimRemoved)
{
  lane_list_->create_missing_lanes (2);
  ASSERT_EQ (lane_list_->size (), 4);
  auto * lane_1 = lane_list_->at (1);
  auto * lane_2 = lane_list_->at (2);
  lane_2->setName (QString ("Percussion"));
  lane_list_->at (3)->setHeight (96.0);
  const auto lane_3_id = lane_list_->at (3)->get_uuid ();

  DetachedLanes detached_lanes{ lane_ref_of (*lane_1) };
  detached_lanes.trim (midi_clip_owner (lane_1));
  // All the lanes were empty, so a single lane remains
  ASSERT_EQ (lane_list_->size (), 1);

  detached_lanes.reattach ();
  EXPECT_EQ (lane_list_->size (), 4);
  EXPECT_EQ (lane_list_->at (1), lane_1);
  EXPECT_EQ (lane_list_->at (2), lane_2);
  EXPECT_EQ (lane_2->name (), QString ("Percussion"));
  EXPECT_EQ (lane_list_->at (3)->get_uuid (), lane_3_id);
  EXPECT_DOUBLE_EQ (lane_list_->at (3)->height (), 96.0);
}

// A detached lane has no list to trim
TEST_F (DetachedLanesTest, TrimOfADetachedLaneRemovesNoLane)
{
  lane_list_->create_missing_lanes (2);
  auto *        lane_2 = lane_list_->at (2);
  DetachedLanes detached_lanes{ lane_ref_of (*lane_2) };
  lane_list_->removeLane (2);
  ASSERT_EQ (lane_2->owner_list (), nullptr);

  detached_lanes.trim (midi_clip_owner (lane_2));
  EXPECT_EQ (lane_list_->size (), 3);
}

// reattach () puts the owner lane back at its position when another
// trim detached it
TEST_F (DetachedLanesTest, ReattachPutsBackADetachedOwnerLane)
{
  lane_list_->create_missing_lanes (2);
  auto *        lane_1 = lane_list_->at (1);
  DetachedLanes detached_lanes{ lane_ref_of (*lane_1) };

  // All the lanes above the first are empty, so the trim of the list
  // of lane 2 removes lane 1 too
  DetachedLanes trim_of_lane_2{ lane_ref_of (*lane_list_->at (2)) };
  trim_of_lane_2.trim (midi_clip_owner (lane_list_->at (2)));
  ASSERT_EQ (lane_list_->size (), 1);
  ASSERT_EQ (lane_1->owner_list (), nullptr);

  detached_lanes.reattach ();
  ASSERT_EQ (lane_list_->size (), 2);
  EXPECT_EQ (lane_list_->at (1), lane_1);
}

// A list without a track keeps its lanes
TEST_F (DetachedLanesTest, TrimOfAListWithoutATrackKeepsItsLanes)
{
  TrackLaneList lane_list{ registry_, nullptr };
  auto *        lane_0 = lane_list.addLane ();
  lane_list.addLane ();
  lane_list.addLane ();

  DetachedLanes detached_lanes{ lane_ref_of (*lane_0) };
  detached_lanes.trim (midi_clip_owner (lane_0));
  EXPECT_EQ (lane_list.size (), 3);
}

} // namespace zrythm::structure::tracks
