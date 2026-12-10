// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <ranges>

#include "commands/add_arranger_object_command.h"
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

class AddArrangerObjectCommandTest : public ::testing::Test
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
TEST_F (AddArrangerObjectCommandTest, InitialState)
{
  AddArrangerObjectCommand<structure::arrangement::MidiNote> command (
    *mock_owner, test_object_ref);

  // Initially, the object should not be in the owner
  EXPECT_FALSE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 0);
}

// Test redo operation adds object to owner
TEST_F (AddArrangerObjectCommandTest, RedoAddsObject)
{
  AddArrangerObjectCommand<structure::arrangement::MidiNote> command (
    *mock_owner, test_object_ref);

  command.redo ();

  // After redo, the object should be in the owner
  EXPECT_TRUE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 1);
}

// Test undo operation removes object from owner
TEST_F (AddArrangerObjectCommandTest, UndoRemovesObject)
{
  AddArrangerObjectCommand<structure::arrangement::MidiNote> command (
    *mock_owner, test_object_ref);

  // First add the object
  command.redo ();
  EXPECT_TRUE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 1);

  // Then undo should remove it
  command.undo ();
  EXPECT_FALSE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 0);
}

// Test multiple undo/redo cycles
TEST_F (AddArrangerObjectCommandTest, MultipleUndoRedoCycles)
{
  AddArrangerObjectCommand<structure::arrangement::MidiNote> command (
    *mock_owner, test_object_ref);

  // First cycle
  command.redo ();
  EXPECT_TRUE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 1);

  command.undo ();
  EXPECT_FALSE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 0);

  // Second cycle
  command.redo ();
  EXPECT_TRUE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 1);

  command.undo ();
  EXPECT_FALSE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 0);
}

// Test command text
TEST_F (AddArrangerObjectCommandTest, CommandText)
{
  AddArrangerObjectCommand<structure::arrangement::MidiNote> command (
    *mock_owner, test_object_ref);

  // The command should have the default text "Add Object"
  EXPECT_EQ (command.text (), QString ("Add Object"));
}

// Test with different object types
TEST_F (AddArrangerObjectCommandTest, DifferentObjectTypes)
{
  // Test with Marker
  auto marker_builder = factory->get_builder<structure::arrangement::Marker> ();
  auto marker_ref = marker_builder.build_in_registry ();
  MockArrangerObjectOwner<structure::arrangement::Marker> marker_owner{
    object_registry, dummy_qobject
  };

  AddArrangerObjectCommand<structure::arrangement::Marker> marker_command (
    marker_owner, marker_ref);

  marker_command.redo ();
  EXPECT_TRUE (marker_owner.contains (marker_ref.id ()));
  EXPECT_EQ (marker_owner.size (), 1);

  marker_command.undo ();
  EXPECT_FALSE (marker_owner.contains (marker_ref.id ()));
  EXPECT_EQ (marker_owner.size (), 0);

  // Test with AutomationPoint
  auto ap_builder =
    factory->get_builder<structure::arrangement::AutomationPoint> ();
  auto automation_point_ref = ap_builder.build_in_registry ();
  MockArrangerObjectOwner<structure::arrangement::AutomationPoint>
    automation_point_owner{ object_registry, dummy_qobject };

  AddArrangerObjectCommand<structure::arrangement::AutomationPoint>
    automation_command (automation_point_owner, automation_point_ref);

  automation_command.redo ();
  EXPECT_TRUE (automation_point_owner.contains (automation_point_ref.id ()));
  EXPECT_EQ (automation_point_owner.size (), 1);

  automation_command.undo ();
  EXPECT_FALSE (automation_point_owner.contains (automation_point_ref.id ()));
  EXPECT_EQ (automation_point_owner.size (), 0);
}

// Test adding multiple objects to same owner
TEST_F (AddArrangerObjectCommandTest, MultipleObjectsSameOwner)
{
  // Create second object
  auto second_builder =
    factory->get_builder<structure::arrangement::MidiNote> ();
  auto second_note_ref = second_builder.build_in_registry ();

  AddArrangerObjectCommand<structure::arrangement::MidiNote> command1 (
    *mock_owner, test_object_ref);
  AddArrangerObjectCommand<structure::arrangement::MidiNote> command2 (
    *mock_owner, second_note_ref);

  // Add first object
  command1.redo ();
  EXPECT_TRUE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_FALSE (mock_owner->contains (second_note_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 1);

  // Add second object
  command2.redo ();
  EXPECT_TRUE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_TRUE (mock_owner->contains (second_note_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 2);

  // Undo second object
  command2.undo ();
  EXPECT_TRUE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_FALSE (mock_owner->contains (second_note_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 1);

  // Undo first object
  command1.undo ();
  EXPECT_FALSE (mock_owner->contains (test_object_ref.id ()));
  EXPECT_FALSE (mock_owner->contains (second_note_ref.id ()));
  EXPECT_EQ (mock_owner->size (), 0);
}

// Redo reattaches the owning lane after undo trimmed it away, so the
// object lands in a lane the track still shows
TEST_F (AddArrangerObjectCommandTest, RedoReattachesTrimmedLane)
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
  EXPECT_EQ (lane_list->track (), midi_track);
  lane_list->create_missing_lanes (1);
  auto *     lane = lane_list->at (1);
  const auto spare_lane_id = lane_list->at (2)->get_uuid ();
  const auto lane_index = lane_list->indexOfLane (lane).value ();
  auto       clip_ref =
    factory->get_builder<structure::arrangement::MidiClip> ()
      .build_in_registry ();
  AddArrangerObjectCommand<structure::arrangement::MidiClip> command (
    make_owner_ref (*lane, object_registry), clip_ref);

  command.redo ();
  EXPECT_EQ (lane->owner_list (), lane_list);

  command.undo ();
  // The emptied lane was trimmed from the list
  EXPECT_EQ (lane->owner_list (), nullptr);
  EXPECT_EQ (lane_list->size (), lane_index);

  command.redo ();
  // The lane and the spare lane are back at their positions, and the
  // lane holds its clip
  EXPECT_EQ (lane_list->size (), lane_index + 2);
  EXPECT_EQ (lane_list->at (lane_index), lane);
  EXPECT_EQ (lane_list->at (2)->get_uuid (), spare_lane_id);
  EXPECT_EQ (lane->owner_list (), lane_list);
  EXPECT_EQ (
    lane
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::MidiClip>::get_children_vector ()
      .size (),
    1);
}

// Redo puts back the lanes that undo trimmed, above and below the lane
// that owns the object
TEST_F (AddArrangerObjectCommandTest, RedoPutsBackTheLanesTheUndoTrimmed)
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
  auto *     lane = lane_list->at (2);
  const auto lane_1_id = lane_list->at (1)->get_uuid ();
  auto       clip_ref =
    factory->get_builder<structure::arrangement::MidiClip> ()
      .build_in_registry ();
  AddArrangerObjectCommand<structure::arrangement::MidiClip> command (
    make_owner_ref (*lane, object_registry), clip_ref);

  command.redo ();
  // The list has four lanes, and its last lane is the spare lane
  ASSERT_EQ (lane_list->size (), 4);
  const auto spare_lane_id = lane_list->at (3)->get_uuid ();

  command.undo ();
  // The trim collapsed the list below the lane's position
  ASSERT_EQ (lane_list->size (), 1);

  command.redo ();
  EXPECT_EQ (lane_list->size (), 4);
  EXPECT_EQ (lane_list->at (1)->get_uuid (), lane_1_id);
  EXPECT_EQ (lane_list->at (2), lane);
  EXPECT_EQ (lane_list->at (3)->get_uuid (), spare_lane_id);
  EXPECT_EQ (lane->owner_list (), lane_list);
  EXPECT_EQ (
    lane
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::MidiClip>::get_children_vector ()
      .size (),
    1);
}

// Redo of two undone adds to the last lane of the list at their time
// puts every lane back at its position, in every round
TEST_F (AddArrangerObjectCommandTest, RedoOfTwoUndoneAddsKeepsTheLanes)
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
  lane_list->create_missing_lanes (0);
  ASSERT_EQ (lane_list->size (), 2);
  auto * lane_0 = lane_list->at (0);
  auto * lane_1 = lane_list->at (1);
  using MidiClip = structure::arrangement::MidiClip;
  const auto make_clip = [this] {
    return factory->get_builder<MidiClip> ().build_in_registry ();
  };
  AddArrangerObjectCommand<MidiClip> add_a (
    make_owner_ref (*lane_0, object_registry), make_clip ());
  add_a.redo ();
  AddArrangerObjectCommand<MidiClip> add_b (
    make_owner_ref (*lane_1, object_registry), make_clip ());
  // Lane 1 is the last lane, so the add appends a lane
  add_b.redo ();
  auto *                             lane_2 = lane_list->at (2);
  AddArrangerObjectCommand<MidiClip> add_c (
    make_owner_ref (*lane_2, object_registry), make_clip ());
  // Lane 2 is the last lane, so the add appends a lane
  add_c.redo ();
  ASSERT_EQ (lane_list->size (), 4);
  const auto lane_2_id = lane_2->get_uuid ();
  const auto lane_3_id = lane_list->at (3)->get_uuid ();

  for (const auto _ : std::views::iota (0, 2))
    {
      add_c.undo ();
      add_b.undo ();
      // The list has the two lanes it had before the two adds
      ASSERT_EQ (lane_list->size (), 2);
      add_b.redo ();
      add_c.redo ();
      // The list has its four lanes, and each is the lane it was
      ASSERT_EQ (lane_list->size (), 4);
      EXPECT_EQ (lane_list->at (0), lane_0);
      EXPECT_EQ (lane_list->at (1), lane_1);
      EXPECT_EQ (lane_list->at (2)->get_uuid (), lane_2_id);
      EXPECT_EQ (lane_list->at (3)->get_uuid (), lane_3_id);
    }
}

} // namespace zrythm::commands
