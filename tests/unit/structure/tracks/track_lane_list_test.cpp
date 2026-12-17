// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/tracks/track_lane_list.h"
#include "utils/exceptions.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"

#include <QObject>
#include <QSignalSpy>

#include "helpers/scoped_qcoreapplication.h"

#include "unit/dsp/graph_helpers.h"
#include <gtest/gtest.h>

using zrythm::utils::ZrythmException;

namespace zrythm::structure::tracks
{

class TrackLaneListTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    scoped_qapplication_ =
      std::make_unique<test_helpers::ScopedQCoreApplication> ();

    registry_ = std::make_unique<utils::ObjectRegistry> ();

    lane_list_ = std::make_unique<TrackLaneList> (*registry_, nullptr);
  }

  void TearDown () override { lane_list_.reset (); }

  std::unique_ptr<utils::ObjectRegistry>                registry_;
  std::unique_ptr<TrackLaneList>                        lane_list_;
  std::unique_ptr<test_helpers::ScopedQCoreApplication> scoped_qapplication_;
};

TEST_F (TrackLaneListTest, ConstructionAndBasicProperties)
{
  // Test default construction
  EXPECT_NE (lane_list_, nullptr);
  EXPECT_EQ (lane_list_->size (), 0);
  EXPECT_TRUE (lane_list_->empty ());
}

TEST_F (TrackLaneListTest, AddLanes)
{
  // Test adding lanes
  auto * lane1 = lane_list_->addLane ();
  EXPECT_EQ (lane_list_->size (), 1);
  EXPECT_FALSE (lane_list_->empty ());
  EXPECT_EQ (lane1->name (), QString ("Lane 1"));

  auto * lane2 = lane_list_->addLane ();
  EXPECT_EQ (lane_list_->size (), 2);
  EXPECT_EQ (lane2->name (), QString ("Lane 2"));

  auto * lane3 = lane_list_->addLane ();
  EXPECT_EQ (lane_list_->size (), 3);
  EXPECT_EQ (lane3->name (), QString ("Lane 3"));

  // Lanes are registry-owned (QObject-parented to the registry; the list
  // only holds references)
  EXPECT_EQ (lane1->parent (), registry_.get ());
  EXPECT_EQ (lane2->parent (), registry_.get ());
  EXPECT_EQ (lane3->parent (), registry_.get ());
}

TEST_F (TrackLaneListTest, InsertLanes)
{
  // Add initial lanes
  lane_list_->addLane ();
  lane_list_->addLane ();
  lane_list_->addLane ();

  // Test inserting at beginning
  auto * inserted_lane = lane_list_->insertLane (0);
  EXPECT_EQ (lane_list_->size (), 4);
  EXPECT_EQ (inserted_lane->name (), QString ("Lane 1"));
  EXPECT_EQ (lane_list_->at (0), inserted_lane);
  EXPECT_EQ (lane_list_->at (1)->name (), QString ("Lane 2"));

  // Test inserting in middle
  auto * middle_lane = lane_list_->insertLane (2);
  EXPECT_EQ (lane_list_->size (), 5);
  EXPECT_EQ (middle_lane->name (), QString ("Lane 3"));
  EXPECT_EQ (lane_list_->at (2), middle_lane);

  // Test inserting at end
  auto * end_lane = lane_list_->insertLane (5);
  EXPECT_EQ (lane_list_->size (), 6);
  EXPECT_EQ (end_lane->name (), QString ("Lane 6"));
  EXPECT_EQ (lane_list_->at (5), end_lane);
}

TEST_F (TrackLaneListTest, RemoveLanes)
{
  // Add test lanes
  auto * lane1 = lane_list_->addLane ();
  lane_list_->addLane ();
  auto * lane3 = lane_list_->addLane ();

  // Test removing from middle
  lane_list_->removeLane (1);
  EXPECT_EQ (lane_list_->size (), 2);
  EXPECT_EQ (lane_list_->at (0), lane1);
  EXPECT_EQ (lane_list_->at (1), lane3);

  // Test removing from beginning
  lane_list_->removeLane (0);
  EXPECT_EQ (lane_list_->size (), 1);
  EXPECT_EQ (lane_list_->at (0), lane3);

  // A track keeps at least one lane: removing the last lane is refused
  lane_list_->removeLane (0);
  EXPECT_EQ (lane_list_->size (), 1);
  EXPECT_FALSE (lane_list_->empty ());
}

TEST_F (TrackLaneListTest, MoveLanes)
{
  // Add test lanes
  auto * lane0 = lane_list_->addLane ();
  auto * lane1 = lane_list_->addLane ();
  auto * lane2 = lane_list_->addLane ();
  auto * lane3 = lane_list_->addLane ();

  // Test moving lane up (earlier in list)
  lane_list_->moveLane (2, 0); // Move lane2 to position 0
  EXPECT_EQ (lane_list_->size (), 4);
  EXPECT_EQ (lane_list_->at (0), lane2);
  EXPECT_EQ (lane_list_->at (1), lane0);
  EXPECT_EQ (lane_list_->at (2), lane1);
  EXPECT_EQ (lane_list_->at (3), lane3);

  // Test moving lane down (later in list)
  lane_list_->moveLane (1, 3); // Move lane1 to position 3
  EXPECT_EQ (lane_list_->at (0), lane2);
  EXPECT_EQ (lane_list_->at (1), lane1);
  EXPECT_EQ (lane_list_->at (2), lane3);
  EXPECT_EQ (lane_list_->at (3), lane0);

  // Test moving to same position (no-op)
  lane_list_->moveLane (1, 1);
  EXPECT_EQ (lane_list_->at (0), lane2);
  EXPECT_EQ (lane_list_->at (1), lane1);
  EXPECT_EQ (lane_list_->at (2), lane3);
  EXPECT_EQ (lane_list_->at (3), lane0);
}

TEST_F (TrackLaneListTest, LaneAccess)
{
  // Add test lanes
  auto * lane1 = lane_list_->addLane ();
  auto * lane2 = lane_list_->addLane ();
  auto * lane3 = lane_list_->addLane ();

  // Test at() access
  EXPECT_EQ (lane_list_->at (0), lane1);
  EXPECT_EQ (lane_list_->at (1), lane2);
  EXPECT_EQ (lane_list_->at (2), lane3);

  // Test bounds checking
  EXPECT_THROW (lane_list_->at (3), std::out_of_range);
  EXPECT_THROW (lane_list_->at (-1), std::out_of_range);
}

TEST_F (TrackLaneListTest, LaneNaming)
{
  // Test automatic naming
  auto * lane1 = lane_list_->addLane ();
  EXPECT_EQ (lane1->name (), QString ("Lane 1"));

  auto * lane2 = lane_list_->addLane ();
  EXPECT_EQ (lane2->name (), QString ("Lane 2"));

  // Test naming after removal
  lane_list_->removeLane (0);
  auto * lane3 = lane_list_->addLane ();
  EXPECT_EQ (
    lane3->name (), QString ("Lane 2")); // All lanes should be renumbered

  // Test naming after insertion
  auto * inserted_lane = lane_list_->insertLane (0);
  EXPECT_EQ (inserted_lane->name (), QString ("Lane 1")); // Should renumber

  // Test naming after move
  lane_list_->moveLane (0, 2);
  EXPECT_EQ (lane_list_->at (0)->name (), QString ("Lane 1"));
  EXPECT_EQ (lane_list_->at (1)->name (), QString ("Lane 2"));
  EXPECT_EQ (lane_list_->at (2)->name (), QString ("Lane 3"));
}

TEST_F (TrackLaneListTest, JsonSerializationRoundtrip)
{
  // Add test lanes with properties
  auto * lane1 = lane_list_->addLane ();
  lane1->setName ("MIDI Lane");
  lane1->setHeight (64.0);
  lane1->setMuted (false);
  lane1->setSoloed (true);

  auto * lane2 = lane_list_->addLane ();
  lane2->setName ("Audio Lane");
  lane2->setHeight (48.0);
  lane2->setMuted (true);
  lane2->setSoloed (false);

  lane_list_->setLanesVisible (true);

  // Serialize to JSON
  nlohmann::json j = *lane_list_;

  // Create new list from JSON
  TrackLaneList deserialized_list (*registry_, nullptr);

  // Deserialize from JSON
  from_json (j, deserialized_list);

  // Verify properties
  EXPECT_TRUE (deserialized_list.lanesVisible ());

  EXPECT_EQ (deserialized_list.size (), 2);
  EXPECT_EQ (deserialized_list.at (0)->name (), QString ("MIDI Lane"));
  EXPECT_DOUBLE_EQ (deserialized_list.at (0)->height (), 64.0);
  EXPECT_FALSE (deserialized_list.at (0)->muted ());
  EXPECT_TRUE (deserialized_list.at (0)->soloed ());

  EXPECT_EQ (deserialized_list.at (1)->name (), QString ("Audio Lane"));
  EXPECT_DOUBLE_EQ (deserialized_list.at (1)->height (), 48.0);
  EXPECT_TRUE (deserialized_list.at (1)->muted ());
  EXPECT_FALSE (deserialized_list.at (1)->soloed ());
}

TEST_F (TrackLaneListTest, EmptyListSerialization)
{
  // Test serialization of empty list
  EXPECT_TRUE (lane_list_->empty ());

  nlohmann::json j = *lane_list_;

  TrackLaneList deserialized_list (*registry_, nullptr);

  from_json (j, deserialized_list);

  EXPECT_TRUE (deserialized_list.empty ());
  EXPECT_EQ (deserialized_list.size (), 0);
}

TEST_F (TrackLaneListTest, SingleLaneOperations)
{
  // Test single lane operations
  auto * lane = lane_list_->addLane ();
  EXPECT_EQ (lane_list_->size (), 1);
  EXPECT_EQ (lane_list_->at (0), lane);

  // A track keeps at least one lane: removing the single lane is
  // refused
  lane_list_->removeLane (0);
  EXPECT_EQ (lane_list_->size (), 1);
  EXPECT_FALSE (lane_list_->empty ());
}

TEST_F (TrackLaneListTest, LargeNumberOfLanes)
{
  // Test with many lanes
  const int                num_lanes = 100;
  std::vector<TrackLane *> lanes;

  lanes.reserve (num_lanes);
  for (int i = 0; i < num_lanes; ++i)
    {
      lanes.push_back (lane_list_->addLane ());
    }

  EXPECT_EQ (lane_list_->size (), num_lanes);

  // Verify all lanes have correct names
  for (int i = 0; i < num_lanes; ++i)
    {
      EXPECT_EQ (lane_list_->at (i)->name (), QString ("Lane %1").arg (i + 1));
    }

  // Test removing from middle
  lane_list_->removeLane (50);
  EXPECT_EQ (lane_list_->size (), num_lanes - 1);
  EXPECT_EQ (lane_list_->at (50)->name (), QString ("Lane 51"));
}

TEST_F (TrackLaneListTest, LaneOwnership)
{
  // Lanes are registry-owned (QObject-parented to the registry; the list
  // only holds references)
  auto * lane1 = lane_list_->addLane ();
  auto * lane2 = lane_list_->addLane ();

  EXPECT_EQ (lane1->parent (), registry_.get ());
  EXPECT_EQ (lane2->parent (), registry_.get ());

  // Removing a lane drops its reference: an unreferenced lane is deleted
  // from the registry
  const auto removed_id = lane1->raw_uuid ();
  lane_list_->removeLane (0);
  EXPECT_EQ (lane_list_->size (), 1);
  EXPECT_FALSE (registry_->contains (removed_id));
}

TEST_F (TrackLaneListTest, Iteration)
{
  // Add test lanes
  auto * lane1 = lane_list_->addLane ();
  auto * lane2 = lane_list_->addLane ();
  auto * lane3 = lane_list_->addLane ();

  // Test iteration using range-based for
  std::vector<TrackLane *> collected_lanes;
  for (auto * lane : lane_list_->lanes_view ())
    {
      collected_lanes.push_back (lane);
    }

  EXPECT_EQ (collected_lanes.size (), 3);
  EXPECT_EQ (collected_lanes[0], lane1);
  EXPECT_EQ (collected_lanes[1], lane2);
  EXPECT_EQ (collected_lanes[2], lane3);

  // Test const iteration
  const TrackLaneList           &const_list = *lane_list_;
  std::vector<const TrackLane *> const_collected_lanes;
  for (const auto * lane : const_list.lanes_view ())
    {
      const_collected_lanes.push_back (lane);
    }

  EXPECT_EQ (const_collected_lanes.size (), 3);
  EXPECT_EQ (const_collected_lanes[0], lane1);
  EXPECT_EQ (const_collected_lanes[1], lane2);
  EXPECT_EQ (const_collected_lanes[2], lane3);
}

TEST_F (TrackLaneListTest, EdgeCases)
{
  // Test operations on empty list
  EXPECT_THROW (lane_list_->at (0), std::out_of_range);
  // A track keeps at least one lane: removal on an empty list is a
  // no-op
  lane_list_->removeLane (0);
  EXPECT_TRUE (lane_list_->empty ());
  EXPECT_THROW (lane_list_->moveLane (0, 1), std::out_of_range);

  // Test invalid indices
  lane_list_->addLane ();
  EXPECT_THROW (lane_list_->at (-1), std::out_of_range);
  EXPECT_THROW (lane_list_->at (1), std::out_of_range);
  EXPECT_THROW (lane_list_->insertLane (-1), std::out_of_range);
  EXPECT_THROW (lane_list_->insertLane (2), std::out_of_range);
  EXPECT_THROW (lane_list_->moveLane (-1, 0), std::out_of_range);
  EXPECT_THROW (lane_list_->moveLane (1, 0), std::out_of_range);
  EXPECT_THROW (lane_list_->moveLane (0, -1), std::out_of_range);
  EXPECT_THROW (lane_list_->moveLane (0, 2), std::out_of_range);
}

TEST_F (TrackLaneListTest, LanesVisibleProperty)
{
  // Test default value
  EXPECT_FALSE (lane_list_->lanesVisible ());

  // Test setting lanes visible
  bool signal_emitted = false;
  QObject::connect (
    lane_list_.get (), &TrackLaneList::lanesVisibleChanged, lane_list_.get (),
    [&signal_emitted] (bool visible) { signal_emitted = true; });

  lane_list_->setLanesVisible (true);
  EXPECT_TRUE (lane_list_->lanesVisible ());
  EXPECT_TRUE (signal_emitted);

  // Test setting same value (should not emit signal)
  signal_emitted = false;
  lane_list_->setLanesVisible (true);
  EXPECT_FALSE (signal_emitted);
  EXPECT_TRUE (lane_list_->lanesVisible ());

  // Test setting back to false
  lane_list_->setLanesVisible (false);
  EXPECT_FALSE (lane_list_->lanesVisible ());
}

TEST_F (TrackLaneListTest, GetVisibleLaneHeights)
{
  // Test with no lanes
  lane_list_->setLanesVisible (true);
  EXPECT_DOUBLE_EQ (lane_list_->get_visible_lane_heights (), 0.0);

  // Test with lanes visible
  auto * lane1 = lane_list_->addLane ();
  lane1->setHeight (64.0);
  auto * lane2 = lane_list_->addLane ();
  lane2->setHeight (48.0);
  auto * lane3 = lane_list_->addLane ();
  lane3->setHeight (32.0);

  EXPECT_DOUBLE_EQ (lane_list_->get_visible_lane_heights (), 144.0);

  // Test with lanes hidden
  lane_list_->setLanesVisible (false);
  EXPECT_DOUBLE_EQ (lane_list_->get_visible_lane_heights (), 0.0);

  // Test with lanes visible again
  lane_list_->setLanesVisible (true);
  EXPECT_DOUBLE_EQ (lane_list_->get_visible_lane_heights (), 144.0);
}

TEST_F (TrackLaneListTest, CreateMissingLanes)
{
  // Test creating missing lanes
  EXPECT_EQ (lane_list_->size (), 0);

  lane_list_->create_missing_lanes (2);
  EXPECT_EQ (lane_list_->size (), 4); // Creates lanes 0, 1, 2, 3

  // Test creating fewer lanes (should not remove)
  lane_list_->create_missing_lanes (1);
  EXPECT_EQ (lane_list_->size (), 4);

  // Test creating more lanes
  lane_list_->create_missing_lanes (4);
  EXPECT_EQ (lane_list_->size (), 6); // Creates lanes 3, 4, 5

  // Verify lane names
  for (size_t i = 0; i < lane_list_->size (); ++i)
    {
      EXPECT_EQ (lane_list_->at (i)->name (), QString ("Lane %1").arg (i + 1));
    }
}

TEST_F (TrackLaneListTest, RemoveEmptyLastLanes)
{
  // Test with no lanes
  lane_list_->remove_empty_last_lanes ();
  EXPECT_EQ (lane_list_->size (), 0);

  // Add lanes with no clips (all empty)
  lane_list_->addLane ();
  lane_list_->addLane ();
  lane_list_->addLane ();
  EXPECT_EQ (lane_list_->size (), 3);

  // Remove empty last lanes (should keep at least one)
  lane_list_->remove_empty_last_lanes ();
  EXPECT_EQ (lane_list_->size (), 1);

  // Add more lanes
  lane_list_->addLane ();
  lane_list_->addLane ();
  EXPECT_EQ (lane_list_->size (), 3);

  // Remove empty last lanes (should keep only first lane)
  lane_list_->remove_empty_last_lanes ();
  EXPECT_EQ (lane_list_->size (), 1);
}

// ensure_trailing_empty_lane appends a lane to an empty list and keeps
// a list that already ends with an empty lane unchanged
TEST_F (TrackLaneListTest, EnsureTrailingEmptyLane)
{
  lane_list_->ensure_trailing_empty_lane ();
  EXPECT_EQ (lane_list_->size (), 1);
  EXPECT_TRUE (lane_list_->at (0)->is_empty ());

  lane_list_->ensure_trailing_empty_lane ();
  EXPECT_EQ (lane_list_->size (), 1);

  lane_list_->addLane ();
  lane_list_->ensure_trailing_empty_lane ();
  EXPECT_EQ (lane_list_->size (), 2);
}

// trim_trailing_empty_lanes keeps a single lane in lists with only
// empty lanes and returns the lanes it removed
TEST_F (TrackLaneListTest, TrimTrailingEmptyLanes)
{
  auto *     lane_1 = lane_list_->addLane ();
  auto *     lane_2 = lane_list_->addLane ();
  auto *     lane_3 = lane_list_->addLane ();
  const auto lane_2_id = lane_2->get_uuid ();
  const auto lane_3_id = lane_3->get_uuid ();

  // The removed lanes come back in the order of their positions
  const auto removed = lane_list_->trim_trailing_empty_lanes ();
  ASSERT_EQ (removed.size (), 2);
  EXPECT_EQ (removed[0].id (), lane_2_id);
  EXPECT_EQ (removed[1].id (), lane_3_id);
  EXPECT_EQ (lane_list_->size (), 1);
  EXPECT_EQ (lane_list_->at (0), lane_1);

  // Nothing is removed from a list with a single lane
  EXPECT_TRUE (lane_list_->trim_trailing_empty_lanes ().empty ());
  EXPECT_EQ (lane_list_->size (), 1);

  lane_list_->addLane ();
  EXPECT_EQ (lane_list_->trim_trailing_empty_lanes ().size (), 1);
  EXPECT_EQ (lane_list_->size (), 1);

  lane_list_->addLane ();
  lane_list_->addLane ();
  lane_list_->addLane ();
  EXPECT_EQ (lane_list_->trim_trailing_empty_lanes ().size (), 3);
  EXPECT_EQ (lane_list_->size (), 1);
}

// Test laneObjectsNeedRecache signal emission on lane object changes
TEST_F (TrackLaneListTest, LaneObjectsNeedRecacheSignal)
{
  // Add a lane
  auto * lane = lane_list_->addLane ();

  QSignalSpy recacheSpy (
    lane_list_.get (), &TrackLaneList::laneObjectsNeedRecache);

  // Create a MIDI clip and add it to the lane
  auto tempo_map =
    std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
  auto tempo_map_wrapper = std::make_unique<dsp::TempoMapWrapper> (*tempo_map);
  auto clip_ref = utils::create_object<arrangement::MidiClip> (
    *registry_, *tempo_map_wrapper, *registry_, lane);

  // Add the clip to the lane - this should trigger the signal
  lane->arrangement::ArrangerObjectOwner<arrangement::MidiClip>::add_object (
    clip_ref);

  // Wait for queued connections to process
  QCoreApplication::processEvents ();

  // Verify the signal was emitted
  EXPECT_GT (recacheSpy.count (), 0);
}

// Test signal connections when lanes are added/removed
TEST_F (TrackLaneListTest, SignalConnectionsOnLaneOperations)
{
  QSignalSpy recacheSpy (
    lane_list_.get (), &TrackLaneList::laneObjectsNeedRecache);

  // Add a lane
  auto * lane = lane_list_->addLane ();

  // Clear any signals from lane addition
  recacheSpy.clear ();

  // Create and add a MIDI clip to the lane
  auto tempo_map =
    std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
  auto tempo_map_wrapper = std::make_unique<dsp::TempoMapWrapper> (*tempo_map);
  auto clip_ref = utils::create_object<arrangement::MidiClip> (
    *registry_, *tempo_map_wrapper, *registry_, lane);

  lane->arrangement::ArrangerObjectOwner<arrangement::MidiClip>::add_object (
    clip_ref);

  // Wait for queued connections to process
  QCoreApplication::processEvents ();

  // Verify signal was emitted
  EXPECT_GT (recacheSpy.count (), 0);

  // Remove the lane - this should disconnect signals
  recacheSpy.clear ();
  lane_list_->removeLane (0);

  // The signal connections should be disconnected, so no more signals
  // should be emitted even if we try to trigger them
  EXPECT_EQ (recacheSpy.count (), 0);
}

// Test ExpandableTickRange calculation in lane context
TEST_F (TrackLaneListTest, ExpandableTickRangeInLaneContext)
{
  // Add a lane
  auto * lane = lane_list_->addLane ();

  QSignalSpy recacheSpy (
    lane_list_.get (), &TrackLaneList::laneObjectsNeedRecache);

  // Create a MIDI clip with specific position and bounds
  auto tempo_map =
    std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
  auto tempo_map_wrapper = std::make_unique<dsp::TempoMapWrapper> (*tempo_map);
  auto clip_ref = utils::create_object<arrangement::MidiClip> (
    *registry_, *tempo_map_wrapper, *registry_, lane);
  auto * clip = clip_ref.get_object_as<arrangement::MidiClip> ();
  clip->position ()->setTicks (100.0);
  clip->setLengthTicks (50.0);

  // Add the clip to the lane
  lane->arrangement::ArrangerObjectOwner<arrangement::MidiClip>::add_object (
    clip_ref);

  // Wait for queued connections to process
  QCoreApplication::processEvents ();

  // Verify the signal was emitted with correct range
  EXPECT_GT (recacheSpy.count (), 0);

  // Check that the signal contains the expected range
  if (recacheSpy.count () > 0)
    {
      auto firstSignal = recacheSpy.takeFirst ();
      auto range = firstSignal.at (0).value<utils::ExpandableTickRange> ();
      auto rangeOpt = range.range ();

      if (rangeOpt.has_value ())
        {
          EXPECT_EQ (rangeOpt->first, 100.0);
          EXPECT_EQ (rangeOpt->second, 150.0);
        }
    }
}

// Test signal connections and disconnections work correctly
TEST_F (TrackLaneListTest, SignalConnectionManagement)
{
  QSignalSpy recacheSpy (
    lane_list_.get (), &TrackLaneList::laneObjectsNeedRecache);

  // Add multiple lanes
  auto * lane1 = lane_list_->addLane ();
  auto * lane2 = lane_list_->addLane ();

  // Clear any initial signals
  recacheSpy.clear ();

  // Add objects to both lanes
  auto tempo_map =
    std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
  auto tempo_map_wrapper = std::make_unique<dsp::TempoMapWrapper> (*tempo_map);

  // Add to first lane
  auto region1_ref = utils::create_object<arrangement::MidiClip> (
    *registry_, *tempo_map_wrapper, *registry_, lane1);
  lane1->arrangement::ArrangerObjectOwner<arrangement::MidiClip>::add_object (
    region1_ref);

  // Add to second lane
  auto region2_ref = utils::create_object<arrangement::MidiClip> (
    *registry_, *tempo_map_wrapper, *registry_, lane2);
  lane2->arrangement::ArrangerObjectOwner<arrangement::MidiClip>::add_object (
    region2_ref);

  // Wait for queued connections to process
  QCoreApplication::processEvents ();

  // Should have signals from both lanes
  EXPECT_GE (recacheSpy.count (), 2);

  // Remove one lane
  recacheSpy.clear ();
  lane_list_->removeLane (0);

  // Only the remaining lane should trigger signals
  auto region3_ref = utils::create_object<arrangement::MidiClip> (
    *registry_, *tempo_map_wrapper, *registry_, lane_list_->at (0));
  lane_list_->at (0)->arrangement::ArrangerObjectOwner<arrangement::MidiClip>::
    add_object (region3_ref);

  QCoreApplication::processEvents ();

  // Should get signal from remaining lane only
  EXPECT_EQ (recacheSpy.count (), 1);
}

TEST_F (TrackLaneListTest, DeserializationRejectsDuplicateLaneIds)
{
  lane_list_->addLane ();
  nlohmann::json j = *lane_list_;
  auto          &lane_ids = j.at ("laneIds");
  lane_ids.push_back (lane_ids.at (0));

  TrackLaneList deserialized (*registry_, nullptr);
  EXPECT_THROW (from_json (j, deserialized), ZrythmException);
  EXPECT_EQ (deserialized.size (), 0);
}

TEST_F (TrackLaneListTest, DeserializedLanesPropagateContentChanged)
{
  // 1. Build a TrackLaneList with a lane and a MIDI clip
  auto * lane = lane_list_->addLane ();
  auto   tempo_map =
    std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
  auto tempo_map_wrapper = std::make_unique<dsp::TempoMapWrapper> (*tempo_map);
  auto clip_ref = utils::create_object<arrangement::MidiClip> (
    *registry_, *tempo_map_wrapper, *registry_, lane);
  auto * clip = clip_ref.get_object_as<arrangement::MidiClip> ();
  clip->position ()->setTicks (100.0);
  clip->setLengthTicks (50.0);
  lane->arrangement::ArrangerObjectOwner<arrangement::MidiClip>::add_object (
    clip_ref);
  lane_list_->setLanesVisible (true);

  // 2. Serialize to JSON
  nlohmann::json j = *lane_list_;

  // 3. Deserialize into a fresh TrackLaneList
  auto deserialized = std::make_unique<TrackLaneList> (*registry_, nullptr);
  from_json (j, *deserialized);

  // The clip attach kept a trailing empty lane after the content lane
  ASSERT_EQ (deserialized->size (), 2);

  // 4. Verify signal connections work after deserialization:
  // changing a clip's position should trigger laneObjectsNeedRecache.
  QSignalSpy recacheSpy (
    deserialized.get (), &TrackLaneList::laneObjectsNeedRecache);
  ASSERT_TRUE (recacheSpy.isValid ());

  // Get the deserialized clip and modify it
  auto * deser_lane = deserialized->at (0);
  auto   deser_regions = deser_lane->arrangement::ArrangerObjectOwner<
    arrangement::MidiClip>::get_children_view ();
  ASSERT_EQ (deser_regions.size (), 1);
  auto * deser_region = deser_regions.front ();
  deser_region->position ()->setTicks (200.0);

  QCoreApplication::processEvents ();

  EXPECT_GT (recacheSpy.count (), 0);
}

} // namespace zrythm::structure::tracks
