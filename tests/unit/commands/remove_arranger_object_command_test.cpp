// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <ranges>

#include "commands/add_arranger_object_command.h"
#include "commands/remove_arranger_object_command.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_factory.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/track_lane_list.h"
#include "utils/app_settings.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"

#include "helpers/in_memory_settings_backend.h"

#include <gtest/gtest.h>

namespace zrythm::commands
{

// Simple mock ArrangerObjectOwner for testing
template <structure::arrangement::FinalArrangerObjectSubclass ObjectT>
class MockArrangerObjectOwner
    : public structure::arrangement::ArrangerObjectOwner<ObjectT>
{
public:
  MockArrangerObjectOwner (utils::IObjectRegistry &registry, QObject &derived)
      : structure::arrangement::ArrangerObjectOwner<ObjectT> (registry, derived)
  {
  }

  std::string get_field_name_for_serialization (const ObjectT *) const override
  {
    return "test_objects";
  }

  // Helper methods for testing
  bool contains (const structure::arrangement::ArrangerObjectUuid &id) const
  {
    return std::ranges::any_of (
      this->get_children_vector (),
      [&] (const auto &ref) { return ref.id () == id; });
  }

  size_t size () const { return this->get_children_vector ().size (); }
};

class RemoveArrangerObjectCommandTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    tempo_map = std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
    tempo_map_wrapper = std::make_unique<dsp::TempoMapWrapper> (*tempo_map);

    app_settings = std::make_unique<utils::AppSettings> (
      std::make_unique<test_helpers::InMemorySettingsBackend> (),
      utils::UserDirectories{});

    factory = std::make_unique<structure::arrangement::ArrangerObjectFactory> (
      structure::arrangement::ArrangerObjectFactory::Dependencies{
        .tempo_map_ = *tempo_map_wrapper,
        .registry_ = object_registry,
        .last_timeline_obj_len_provider_ = [] () { return 100.0; },
        .last_editor_obj_len_provider_ = [] () { return 50.0; },
        .automation_curve_algorithm_provider_ =
          [] () { return dsp::CurveOptions::Algorithm::Exponent; } },
      [] () { return units::sample_rate (44100); },
      [] () { return units::bpm (120.0); });

    // Create a test MidiNote
    auto note_builder =
      factory->get_builder<structure::arrangement::MidiNote> ();
    auto note_ref = note_builder.build_in_registry ();
    test_object_ref = note_ref;

    // Initialize mock owner with required dependencies
    mock_owner = std::make_unique<MockArrangerObjectOwner<
      structure::arrangement::MidiNote>> (object_registry, dummy_qobject);

    // Add the object to the owner initially so we can test removal
    mock_owner->add_object (test_object_ref);
  }

  std::unique_ptr<dsp::TempoMap>        tempo_map;
  std::unique_ptr<dsp::TempoMapWrapper> tempo_map_wrapper;
  utils::ObjectRegistry                 object_registry;
  std::unique_ptr<utils::AppSettings>   app_settings;
  std::unique_ptr<structure::arrangement::ArrangerObjectFactory> factory;
  structure::arrangement::ArrangerObjectUuidReference test_object_ref{
    object_registry
  };
  QObject dummy_qobject;
  std::unique_ptr<MockArrangerObjectOwner<structure::arrangement::MidiNote>>
    mock_owner;
};

// Test initial state after construction
TEST_F (RemoveArrangerObjectCommandTest, InitialState)
{
  RemoveArrangerObjectCommand<structure::arrangement::MidiNote> command (
    *mock_owner, test_object_ref);

  // Initially, the object should be in the owner (we added it in SetUp)
  EXPECT_TRUE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 1);
}

// Test redo operation removes object from owner
TEST_F (RemoveArrangerObjectCommandTest, RedoRemovesObject)
{
  RemoveArrangerObjectCommand<structure::arrangement::MidiNote> command (
    *mock_owner, test_object_ref);

  command.redo ();

  // After redo, the object should be removed from the owner
  EXPECT_FALSE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 0);
}

// Test undo operation adds object back to owner
TEST_F (RemoveArrangerObjectCommandTest, UndoAddsObject)
{
  RemoveArrangerObjectCommand<structure::arrangement::MidiNote> command (
    *mock_owner, test_object_ref);

  // First remove the object
  command.redo ();
  EXPECT_FALSE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 0);

  // Then undo should add it back
  command.undo ();
  EXPECT_TRUE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 1);
}

// Test multiple undo/redo cycles
TEST_F (RemoveArrangerObjectCommandTest, MultipleUndoRedoCycles)
{
  RemoveArrangerObjectCommand<structure::arrangement::MidiNote> command (
    *mock_owner, test_object_ref);

  // First cycle
  command.redo ();
  EXPECT_FALSE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 0);

  command.undo ();
  EXPECT_TRUE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 1);

  // Second cycle
  command.redo ();
  EXPECT_FALSE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 0);

  command.undo ();
  EXPECT_TRUE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 1);
}

// Test command text
TEST_F (RemoveArrangerObjectCommandTest, CommandText)
{
  RemoveArrangerObjectCommand<structure::arrangement::MidiNote> command (
    *mock_owner, test_object_ref);

  // The command should have the default text "Remove Object"
  EXPECT_EQ (command.text (), QString ("Remove Object"));
}

// Test with different object types
TEST_F (RemoveArrangerObjectCommandTest, DifferentObjectTypes)
{
  // Test with Marker
  auto marker_builder = factory->get_builder<structure::arrangement::Marker> ();
  auto marker_ref = marker_builder.build_in_registry ();
  MockArrangerObjectOwner<structure::arrangement::Marker> marker_owner{
    object_registry, dummy_qobject
  };
  marker_owner.add_object (marker_ref);

  RemoveArrangerObjectCommand<structure::arrangement::Marker> marker_command (
    marker_owner, marker_ref);

  marker_command.redo ();
  EXPECT_FALSE (marker_owner.contains (marker_ref.id ()));
  EXPECT_EQ (marker_owner.size (), 0);

  marker_command.undo ();
  EXPECT_TRUE (marker_owner.contains (marker_ref.id ()));
  EXPECT_EQ (marker_owner.size (), 1);

  // Test with AutomationPoint
  auto ap_builder =
    factory->get_builder<structure::arrangement::AutomationPoint> ();
  auto automation_point_ref = ap_builder.build_in_registry ();
  MockArrangerObjectOwner<structure::arrangement::AutomationPoint>
    automation_point_owner{ object_registry, dummy_qobject };
  automation_point_owner.add_object (automation_point_ref);

  RemoveArrangerObjectCommand<structure::arrangement::AutomationPoint>
    automation_command (automation_point_owner, automation_point_ref);

  automation_command.redo ();
  EXPECT_FALSE (automation_point_owner.contains (automation_point_ref.id ()));
  EXPECT_EQ (automation_point_owner.size (), 0);

  automation_command.undo ();
  EXPECT_TRUE (automation_point_owner.contains (automation_point_ref.id ()));
  EXPECT_EQ (automation_point_owner.size (), 1);
}

// Test removing multiple objects from same owner
TEST_F (RemoveArrangerObjectCommandTest, MultipleObjectsSameOwner)
{
  // Create second object
  auto second_builder =
    factory->get_builder<structure::arrangement::MidiNote> ();
  auto second_note_ref = second_builder.build_in_registry ();
  mock_owner->add_object (second_note_ref);

  RemoveArrangerObjectCommand<structure::arrangement::MidiNote> command1 (
    *mock_owner, test_object_ref);
  RemoveArrangerObjectCommand<structure::arrangement::MidiNote> command2 (
    *mock_owner, second_note_ref);

  // Initially both objects should be present
  EXPECT_TRUE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_TRUE (mock_owner->contains (second_note_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 2);

  // Remove first object
  command1.redo ();
  EXPECT_FALSE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_TRUE (mock_owner->contains (second_note_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 1);

  // Remove second object
  command2.redo ();
  EXPECT_FALSE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_FALSE (mock_owner->contains (second_note_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 0);

  // Undo second object
  command2.undo ();
  EXPECT_FALSE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_TRUE (mock_owner->contains (second_note_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 1);

  // Undo first object
  command1.undo ();
  EXPECT_TRUE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_TRUE (mock_owner->contains (second_note_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 2);
}

// Test that removing non-existent object throws exception
TEST_F (RemoveArrangerObjectCommandTest, RemoveNonExistentObjectThrows)
{
  // Create a command for an object that's not in the owner
  auto orphan_builder =
    factory->get_builder<structure::arrangement::MidiNote> ();
  auto orphan_ref = orphan_builder.build_in_registry ();

  MockArrangerObjectOwner<structure::arrangement::MidiNote> empty_owner{
    object_registry, dummy_qobject
  };

  RemoveArrangerObjectCommand<structure::arrangement::MidiNote> command (
    empty_owner, orphan_ref);

  // Redo should throw because the object doesn't exist in the owner
  EXPECT_THROW (command.redo (), std::runtime_error);
}

// Undo restores the object into its lane when a later command's undo
// trimmed the lane away
TEST_F (
  RemoveArrangerObjectCommandTest,
  UndoRestoresObjectWhenLaterUndoTrimmedItsLane)
{
  structure::tracks::SoloedTracksExistGetter soloed_tracks_exist_getter{ [] {
    return false;
  } };
  structure::tracks::FinalTrackDependencies dependencies{
    *tempo_map_wrapper, object_registry, soloed_tracks_exist_getter, {}
  };
  structure::tracks::TrackFactory track_factory{
    [dependencies] () -> structure::tracks::FinalTrackDependencies {
      return dependencies;
    }
  };
  const auto track_ref =
    track_factory.create_empty_track<structure::tracks::MidiTrack> ();
  auto * midi_track = track_ref.get_object_as<structure::tracks::MidiTrack> ();

  auto * lane_list = midi_track->lanes ();
  lane_list->create_missing_lanes (1);
  auto * lane = lane_list->at (1);

  auto first_clip_ref =
    factory->get_builder<structure::arrangement::MidiClip> ()
      .build_in_registry ();
  auto second_clip_ref =
    factory->get_builder<structure::arrangement::MidiClip> ()
      .build_in_registry ();
  AddArrangerObjectCommand<structure::arrangement::MidiClip> add_first (
    make_owner_ref (*lane, object_registry), first_clip_ref);
  RemoveArrangerObjectCommand<structure::arrangement::MidiClip> remove_first (
    make_owner_ref (*lane, object_registry), first_clip_ref);
  AddArrangerObjectCommand<structure::arrangement::MidiClip> add_second (
    make_owner_ref (*lane, object_registry), second_clip_ref);

  const auto clips_in_lane = [lane] {
    return lane
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::MidiClip>::get_children_vector ()
      .size ();
  };

  add_first.redo ();
  remove_first.redo ();
  add_second.redo ();
  EXPECT_EQ (clips_in_lane (), 1);

  add_second.undo ();
  EXPECT_EQ (lane->owner_list (), nullptr);

  remove_first.undo ();
  EXPECT_EQ (lane->owner_list (), lane_list);
  const auto lane_index = lane_list->indexOfLane (lane);
  ASSERT_TRUE (lane_index.has_value ());
  EXPECT_EQ (*lane_index, 1);
  EXPECT_EQ (clips_in_lane (), 1);
}

// Removing a lane's last clip collapses the list back to a single
// trailing empty lane; undoing restores the spare lane for the clip
TEST_F (RemoveArrangerObjectCommandTest, RedoTrimsTrailingEmptyLane)
{
  structure::tracks::SoloedTracksExistGetter soloed_tracks_exist_getter{ [] {
    return false;
  } };
  structure::tracks::FinalTrackDependencies dependencies{
    *tempo_map_wrapper, object_registry, soloed_tracks_exist_getter, {}
  };
  structure::tracks::TrackFactory track_factory{
    [dependencies] () -> structure::tracks::FinalTrackDependencies {
      return dependencies;
    }
  };
  const auto track_ref =
    track_factory.create_empty_track<structure::tracks::MidiTrack> ();
  auto * midi_track = track_ref.get_object_as<structure::tracks::MidiTrack> ();

  auto * lane_list = midi_track->lanes ();
  lane_list->create_missing_lanes (1);
  auto * lane = lane_list->at (1);

  auto keep_clip_ref =
    factory->get_builder<structure::arrangement::MidiClip> ()
      .build_in_registry ();
  AddArrangerObjectCommand<structure::arrangement::MidiClip> add_keep_clip (
    make_owner_ref (*lane_list->at (0), object_registry), keep_clip_ref);
  add_keep_clip.redo ();

  auto clip_ref =
    factory->get_builder<structure::arrangement::MidiClip> ()
      .build_in_registry ();
  AddArrangerObjectCommand<structure::arrangement::MidiClip> add_clip (
    make_owner_ref (*lane, object_registry), clip_ref);
  RemoveArrangerObjectCommand<structure::arrangement::MidiClip> remove_clip (
    make_owner_ref (*lane, object_registry), clip_ref);

  add_clip.redo ();
  ASSERT_EQ (lane_list->size (), 3);
  const auto spare_lane_id = lane_list->at (2)->get_uuid ();
  lane_list->at (2)->setHeight (72.0);

  remove_clip.redo ();
  EXPECT_EQ (lane_list->size (), 2);

  remove_clip.undo ();
  // The spare lane is the same lane, with its height
  EXPECT_EQ (lane_list->size (), 3);
  EXPECT_EQ (lane_list->at (1), lane);
  EXPECT_EQ (lane_list->at (2)->get_uuid (), spare_lane_id);
  EXPECT_DOUBLE_EQ (lane_list->at (2)->height (), 72.0);
}

// Undo puts every lane of the track back at its position after the
// removals of the clips of several lanes
TEST_F (RemoveArrangerObjectCommandTest, UndoPutsEachLaneBackAtItsPosition)
{
  structure::tracks::SoloedTracksExistGetter soloed_tracks_exist_getter{ [] {
    return false;
  } };
  structure::tracks::FinalTrackDependencies dependencies{
    *tempo_map_wrapper, object_registry, soloed_tracks_exist_getter, {}
  };
  structure::tracks::TrackFactory track_factory{
    [dependencies] () -> structure::tracks::FinalTrackDependencies {
      return dependencies;
    }
  };
  const auto track_ref =
    track_factory.create_empty_track<structure::tracks::MidiTrack> ();
  auto * midi_track = track_ref.get_object_as<structure::tracks::MidiTrack> ();

  auto * lane_list = midi_track->lanes ();
  lane_list->create_missing_lanes (2);
  ASSERT_EQ (lane_list->size (), 4);
  auto *     lane_0 = lane_list->at (0);
  auto *     lane_1 = lane_list->at (1);
  auto *     lane_2 = lane_list->at (2);
  const auto spare_lane_id = lane_list->at (3)->get_uuid ();
  lane_list->at (3)->setHeight (96.0);

  using MidiClip = structure::arrangement::MidiClip;
  const auto make_clip = [this] {
    return factory->get_builder<MidiClip> ().build_in_registry ();
  };
  const auto                         clip_0_ref = make_clip ();
  const auto                         clip_1_ref = make_clip ();
  const auto                         clip_2_ref = make_clip ();
  AddArrangerObjectCommand<MidiClip> add_0 (
    make_owner_ref (*lane_0, object_registry), clip_0_ref);
  AddArrangerObjectCommand<MidiClip> add_1 (
    make_owner_ref (*lane_1, object_registry), clip_1_ref);
  AddArrangerObjectCommand<MidiClip> add_2 (
    make_owner_ref (*lane_2, object_registry), clip_2_ref);
  add_0.redo ();
  add_1.redo ();
  add_2.redo ();
  ASSERT_EQ (lane_list->size (), 4);

  // The removals are built before the first one runs, as a removal of
  // several objects builds them
  RemoveArrangerObjectCommand<MidiClip> remove_0 (
    make_owner_ref (*lane_0, object_registry), clip_0_ref);
  RemoveArrangerObjectCommand<MidiClip> remove_1 (
    make_owner_ref (*lane_1, object_registry), clip_1_ref);
  RemoveArrangerObjectCommand<MidiClip> remove_2 (
    make_owner_ref (*lane_2, object_registry), clip_2_ref);
  remove_0.redo ();
  remove_1.redo ();
  remove_2.redo ();
  ASSERT_EQ (lane_list->size (), 1);

  remove_2.undo ();
  remove_1.undo ();
  remove_0.undo ();
  EXPECT_EQ (lane_list->size (), 4);
  EXPECT_EQ (lane_list->at (0), lane_0);
  EXPECT_EQ (lane_list->at (1), lane_1);
  EXPECT_EQ (lane_list->at (2), lane_2);
  EXPECT_EQ (lane_list->at (3)->get_uuid (), spare_lane_id);
  EXPECT_DOUBLE_EQ (lane_list->at (3)->height (), 96.0);
  EXPECT_TRUE (
    lane_0->structure::arrangement::ArrangerObjectOwner<
      MidiClip>::contains_object (clip_0_ref.id ()));
  EXPECT_TRUE (
    lane_1->structure::arrangement::ArrangerObjectOwner<
      MidiClip>::contains_object (clip_1_ref.id ()));
  EXPECT_TRUE (
    lane_2->structure::arrangement::ArrangerObjectOwner<
      MidiClip>::contains_object (clip_2_ref.id ()));
}

// Redo of two undone removals leaves the track with the one empty lane
// the removals left, and undo puts each lane back where it was, in
// every round
TEST_F (RemoveArrangerObjectCommandTest, RedoOfTwoUndoneRemovalsKeepsTheLanes)
{
  structure::tracks::SoloedTracksExistGetter soloed_tracks_exist_getter{ [] {
    return false;
  } };
  structure::tracks::FinalTrackDependencies dependencies{
    *tempo_map_wrapper, object_registry, soloed_tracks_exist_getter, {}
  };
  structure::tracks::TrackFactory track_factory{
    [dependencies] () -> structure::tracks::FinalTrackDependencies {
      return dependencies;
    }
  };
  const auto track_ref =
    track_factory.create_empty_track<structure::tracks::MidiTrack> ();
  auto * midi_track = track_ref.get_object_as<structure::tracks::MidiTrack> ();

  auto * lane_list = midi_track->lanes ();
  lane_list->create_missing_lanes (1);
  ASSERT_EQ (lane_list->size (), 3);
  auto *     lane_0 = lane_list->at (0);
  auto *     lane_1 = lane_list->at (1);
  const auto lane_1_id = lane_1->get_uuid ();
  const auto lane_2_id = lane_list->at (2)->get_uuid ();
  using MidiClip = structure::arrangement::MidiClip;
  const auto make_clip = [this] {
    return factory->get_builder<MidiClip> ().build_in_registry ();
  };
  const auto                         clip_0_ref = make_clip ();
  const auto                         clip_1_ref = make_clip ();
  AddArrangerObjectCommand<MidiClip> add_0 (
    make_owner_ref (*lane_0, object_registry), clip_0_ref);
  AddArrangerObjectCommand<MidiClip> add_1 (
    make_owner_ref (*lane_1, object_registry), clip_1_ref);
  add_0.redo ();
  add_1.redo ();
  // The removals are built before the first one runs, as a removal of
  // several objects builds them
  RemoveArrangerObjectCommand<MidiClip> remove_0 (
    make_owner_ref (*lane_0, object_registry), clip_0_ref);
  RemoveArrangerObjectCommand<MidiClip> remove_1 (
    make_owner_ref (*lane_1, object_registry), clip_1_ref);
  const auto clips_in_lane = [] (structure::tracks::TrackLane * lane) {
    return lane
      ->structure::arrangement::ArrangerObjectOwner<
        MidiClip>::get_children_vector ()
      .size ();
  };
  remove_1.redo ();
  remove_0.redo ();
  // Only the first lane is left, and it is empty
  ASSERT_EQ (lane_list->size (), 1);

  for (const auto _ : std::views::iota (0, 2))
    {
      remove_0.undo ();
      remove_1.undo ();
      // The track has its three lanes with its clips, and each lane is
      // the lane it was
      ASSERT_EQ (lane_list->size (), 3);
      EXPECT_EQ (lane_list->at (0), lane_0);
      EXPECT_EQ (lane_list->at (1)->get_uuid (), lane_1_id);
      EXPECT_EQ (lane_list->at (2)->get_uuid (), lane_2_id);
      EXPECT_EQ (clips_in_lane (lane_0), 1);
      EXPECT_EQ (clips_in_lane (lane_1), 1);
      remove_1.redo ();
      remove_0.redo ();
      EXPECT_EQ (lane_list->size (), 1);
      EXPECT_EQ (clips_in_lane (lane_0), 0);
    }
}

} // namespace zrythm::commands
