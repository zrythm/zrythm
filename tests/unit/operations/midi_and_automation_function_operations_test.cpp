// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "dsp/curve.h"
#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/tick_types.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/project/port_connections_manager.h"
#include "structure/project/project_registry.h"
#include "structure/scenes/clip_slot.h"
#include "structure/scenes/scene.h"
#include "structure/tracks/automation_track.h"
#include "structure/tracks/automation_tracklist.h"
#include "structure/tracks/channel_send_routing.h"
#include "structure/tracks/chord_track.h"
#include "structure/tracks/marker_track.h"
#include "structure/tracks/singleton_tracks.h"
#include "structure/tracks/track_all.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/track_lane.h"
#include "structure/tracks/track_lane_list.h"
#include "structure/tracks/track_routing.h"
#include "undo/undo_stack.h"
#include "utils/composite_object_registry.h"
#include "utils/object_registry.h"
#include "utils/qt.h"
#include "utils/refusal.h"
#include "utils/registry_utils.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QString>
#include <QUuid>

#include "helpers/arranger_object_parts.h"
#include "helpers/scoped_qcoreapplication.h"

#include "operations/arranger_object_operations.h"
#include "operations/builtin_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

namespace
{

using structure::arrangement::ArrangerObjectOwner;
using structure::arrangement::AutomationClip;
using structure::arrangement::AutomationPoint;
using structure::arrangement::MidiClip;
using structure::arrangement::MidiNote;

std::string
id_of (const utils::UuidIdentifiableObject &object)
{
  return utils::Utf8String::
    from_qstring (object.raw_uuid ().toString (QUuid::WithoutBraces))
      .str ();
}

dsp::TimelineTick
at (double ticks)
{
  return dsp::TimelineTick{ units::ticks (ticks) };
}

dsp::ContentTick
inside (double ticks)
{
  return dsp::ContentTick{ units::ticks (ticks) };
}

class MidiAndAutomationFunctionOperationsTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    app_ = std::make_unique<test_helpers::ScopedQCoreApplication> ();
    tempo_map_ = std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
    tempo_map_wrapper_ = std::make_unique<dsp::TempoMapWrapper> (*tempo_map_);
    composite_registry_ = std::make_unique<utils::CompositeObjectRegistry> (
      registry_, app_registry_);
    track_collection_ =
      std::make_unique<structure::tracks::TrackCollection> (registry_);
    track_routing_ =
      std::make_unique<structure::tracks::TrackRouting> (registry_);
    channel_send_routing_ = std::make_unique<
      structure::tracks::ChannelSendRouting> (*track_collection_);
    singleton_tracks_ = std::make_unique<structure::tracks::SingletonTracks> ();
    port_connections_manager_ =
      std::make_unique<structure::project::PortConnectionsManager> ();

    const structure::tracks::FinalTrackDependencies track_deps{
      *tempo_map_wrapper_,
      registry_,
      structure::tracks::SoloedTracksExistGetter{ [] () { return false; } },
      {}
    };
    track_factory_ = std::make_unique<structure::tracks::TrackFactory> (
      [track_deps] () { return track_deps; });

    marker_track_ref_ =
      track_factory_->create_empty_track<structure::tracks::MarkerTrack> ();
    chord_track_ref_ =
      track_factory_->create_empty_track<structure::tracks::ChordTrack> ();
    singleton_tracks_->setMarkerTrack (
      marker_track_ref_->get_object_as<structure::tracks::MarkerTrack> ());
    singleton_tracks_->setChordTrack (
      chord_track_ref_->get_object_as<structure::tracks::ChordTrack> ());

    arranger_parts_ = std::make_unique<test_helpers::ArrangerObjectParts> (
      *tempo_map_wrapper_, registry_, *track_collection_);
    undo_stack_ = std::make_unique<undo::UndoStack> ([] (auto action, bool) {
      action ();
    });

    register_builtin_operations (operation_registry_);
    environment_ = std::make_unique<OperationEnvironment> (
      *composite_registry_, registry_, *undo_stack_, *track_collection_,
      *track_factory_, *track_routing_, *channel_send_routing_,
      *singleton_tracks_, *port_connections_manager_,
      arranger_parts_->arranger_object_factory (),
      arranger_parts_->tempo_object_manager (), *tempo_map_wrapper_,
      arranger_parts_->scenes ());
    dispatcher_ = std::make_unique<OperationDispatcher> (
      operation_registry_, *environment_);
  }

  void TearDown () override
  {
    dispatcher_.reset ();
    environment_.reset ();
    arranger_parts_.reset ();
    singleton_tracks_.reset ();
    channel_send_routing_.reset ();
    track_routing_.reset ();
    track_collection_.reset ();
    marker_track_ref_.reset ();
    chord_track_ref_.reset ();
    track_factory_.reset ();
    port_connections_manager_.reset ();
    undo_stack_.reset ();
    composite_registry_.reset ();
    tempo_map_wrapper_.reset ();
    tempo_map_.reset ();
    app_.reset ();
  }

  OperationReport dispatch (OperationId id, const nlohmann::json &params) const
  {
    const auto * op = operation_registry_.find (id);
    if (op == nullptr)
      {
        return {};
      }
    const auto revision =
      op->requires_expected_revision ()
        ? std::optional<std::uint64_t>{ undo_stack_->revision () }
        : std::nullopt;
    return dispatcher_->dispatch (
      id, params, DispatchOptions{ .expected_revision = revision });
  }

  structure::tracks::MidiTrack * add_midi_track ()
  {
    auto track_ref =
      track_factory_->create_empty_track<structure::tracks::MidiTrack> ();
    auto * track = track_ref.get_object_as<structure::tracks::MidiTrack> ();
    track_collection_->add_track (track_ref);
    track->lanes ()->create_missing_lanes (0);
    return track;
  }

  structure::scenes::Scene * add_scene ()
  {
    auto scene = utils::make_qobject_unique<structure::scenes::Scene> (
      registry_, *track_collection_);
    auto * raw = scene.get ();
    arranger_parts_->scenes ().insert_scene (
      std::move (scene), arranger_parts_->scenes ().rowCount ());
    return raw;
  }

  MidiClip * add_midi_clip (
    structure::tracks::MidiTrack * track,
    double                         start_ticks = 0.0,
    double                         length_ticks = 8000.0)
  {
    auto * lane = track->lanes ()->getFirstLane ();
    EXPECT_TRUE (
      dispatcher_
        ->invoke (
          clip_add_midi_operation (), lane, at (start_ticks),
          units::ticks (length_ticks), std::nullopt, std::nullopt)
        .applied ());
    return lane->ArrangerObjectOwner<MidiClip>::get_children_view ().back ();
  }

  MidiNote * add_note (
    MidiClip * clip,
    double     ticks,
    int        pitch = 60,
    double     length_ticks = 480.0,
    int        velocity = 64)
  {
    EXPECT_TRUE (
      dispatcher_
        ->invoke (
          note_add_operation (), clip, inside (ticks), pitch,
          units::ticks (length_ticks), velocity, 0)
        .applied ());
    return clip->ArrangerObjectOwner<MidiNote>::get_children_view ().back ();
  }

  structure::tracks::AudioTrack * add_audio_track ()
  {
    auto track_ref =
      track_factory_->create_empty_track<structure::tracks::AudioTrack> ();
    auto * track = track_ref.get_object_as<structure::tracks::AudioTrack> ();
    track_collection_->add_track (track_ref);
    return track;
  }

  AutomationClip * add_automation_clip (
    structure::tracks::AudioTrack * track,
    double                          start_ticks = 0.0,
    double                          length_ticks = 4000.0)
  {
    auto * at_track = track->automationTracklist ()->automation_track_at (0);
    EXPECT_TRUE (
      dispatcher_
        ->invoke (
          clip_add_automation_operation (), track, at_track, at (start_ticks),
          units::ticks (length_ticks), std::nullopt)
        .applied ());
    return at_track->ArrangerObjectOwner<AutomationClip>::get_children_view ()
      .back ();
  }

  AutomationPoint *
  add_point (AutomationClip * clip, double ticks, double value)
  {
    EXPECT_TRUE (
      dispatcher_
        ->invoke (automation_add_point_operation (), clip, inside (ticks), value)
        .applied ());
    return clip->ArrangerObjectOwner<AutomationPoint>::get_children_view ()
      .back ();
  }

  std::unique_ptr<test_helpers::ScopedQCoreApplication>  app_;
  std::unique_ptr<dsp::TempoMap>                         tempo_map_;
  std::unique_ptr<dsp::TempoMapWrapper>                  tempo_map_wrapper_;
  structure::project::ProjectRegistry                    registry_;
  utils::ObjectRegistry                                  app_registry_;
  std::unique_ptr<utils::CompositeObjectRegistry>        composite_registry_;
  std::unique_ptr<structure::tracks::TrackCollection>    track_collection_;
  std::unique_ptr<structure::tracks::TrackRouting>       track_routing_;
  std::unique_ptr<structure::tracks::ChannelSendRouting> channel_send_routing_;
  std::unique_ptr<structure::tracks::SingletonTracks>    singleton_tracks_;
  std::unique_ptr<structure::project::PortConnectionsManager>
                                                   port_connections_manager_;
  std::unique_ptr<structure::tracks::TrackFactory> track_factory_;
  std::optional<structure::tracks::TrackUuidReference> marker_track_ref_;
  std::optional<structure::tracks::TrackUuidReference> chord_track_ref_;
  std::unique_ptr<test_helpers::ArrangerObjectParts>   arranger_parts_;
  std::unique_ptr<undo::UndoStack>                     undo_stack_;
  OperationRegistry                                    operation_registry_;
  std::unique_ptr<OperationEnvironment>                environment_;
  std::unique_ptr<OperationDispatcher>                 dispatcher_;
};

// --- note.shift_velocities ---

TEST_F (
  MidiAndAutomationFunctionOperationsTest,
  NoteShiftVelocitiesClampsPerNoteAndSkipsUnchanged)
{
  auto *    track = add_midi_track ();
  auto *    clip = add_midi_clip (track);
  auto *    pinned = add_note (clip, 0.0, 60, 480.0, 127);
  auto *    loud = add_note (clip, 480.0, 62, 480.0, 110);
  auto *    quiet = add_note (clip, 960.0, 64, 480.0, 40);
  const int undo_before = undo_stack_->count ();

  const auto report = dispatch (
    {
      "note", "shift_velocities"
  },
    {
      { "notes",
        nlohmann::json::array (
          { id_of (*pinned), id_of (*loud), id_of (*quiet) }) },
      { "delta", 30 },
    });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (pinned->velocity (), 127);
  EXPECT_EQ (loud->velocity (), 127);
  EXPECT_EQ (quiet->velocity (), 70);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  // Only notes whose velocity changed appear in affected_objects.
  ASSERT_EQ (report.affected_objects.size (), 2u);
  EXPECT_EQ (report.affected_objects[0].uuid, id_of (*loud));
  EXPECT_EQ (report.affected_objects[1].uuid, id_of (*quiet));

  // Shifting pinned notes further into the bound pushes no command.
  const auto noop_pinned = dispatch (
    {
      "note", "shift_velocities"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*pinned), id_of (*loud) }) },
      { "delta", 10 },
    });
  ASSERT_TRUE (noop_pinned.applied ());
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  EXPECT_TRUE (noop_pinned.affected_objects.empty ());

  // Zero delta pushes no command.
  const auto noop_zero = dispatch (
    {
      "note", "shift_velocities"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*quiet) }) },
      { "delta", 0 },
    });
  ASSERT_TRUE (noop_zero.applied ());
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  EXPECT_TRUE (noop_zero.affected_objects.empty ());

  undo_stack_->undo ();
  EXPECT_EQ (loud->velocity (), 110);
  EXPECT_EQ (quiet->velocity (), 40);
  undo_stack_->redo ();
  EXPECT_EQ (loud->velocity (), 127);
  EXPECT_EQ (quiet->velocity (), 70);
}

TEST_F (
  MidiAndAutomationFunctionOperationsTest,
  NoteShiftVelocitiesBackToBackAfterClampPreservesUndoRedo)
{
  auto *    track = add_midi_track ();
  auto *    clip = add_midi_clip (track);
  auto *    note = add_note (clip, 0.0, 60, 480.0, 120);
  const int undo_before = undo_stack_->count ();

  ASSERT_TRUE (
    dispatch (
      {
        "note", "shift_velocities"
  },
      {
        { "notes", nlohmann::json::array ({ id_of (*note) }) },
        { "delta", 50 },
      })
      .applied ());
  EXPECT_EQ (note->velocity (), 127);

  ASSERT_TRUE (
    dispatch (
      {
        "note", "shift_velocities"
  },
      {
        { "notes", nlohmann::json::array ({ id_of (*note) }) },
        { "delta", -10 },
      })
      .applied ());
  EXPECT_EQ (note->velocity (), 117);
  EXPECT_EQ (undo_stack_->count (), undo_before + 2);

  undo_stack_->undo ();
  EXPECT_EQ (note->velocity (), 127);
  undo_stack_->undo ();
  EXPECT_EQ (note->velocity (), 120);
  undo_stack_->redo ();
  EXPECT_EQ (note->velocity (), 127);
  undo_stack_->redo ();
  EXPECT_EQ (note->velocity (), 117);
}

TEST_F (
  MidiAndAutomationFunctionOperationsTest,
  NoteShiftVelocitiesAcceptsClipSlotNotesAndRefusesInvalidInput)
{
  auto * track = add_midi_track ();
  auto * scene = add_scene ();
  auto * slot = scene->clipSlots ()->clipSlotForTrack (track);
  ASSERT_NE (slot, nullptr);
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_add_midi_operation (), slot, std::nullopt, units::ticks (1920.0),
        std::nullopt, std::nullopt)
      .applied ());
  auto * slot_clip = qobject_cast<MidiClip *> (slot->clip ());
  ASSERT_NE (slot_clip, nullptr);
  auto * slot_note = add_note (slot_clip, 0.0, 60, 480.0, 50);

  const auto applied = dispatch (
    {
      "note", "shift_velocities"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*slot_note) }) },
      { "delta", -20 },
    });
  ASSERT_TRUE (applied.applied ()) << applied.message;
  EXPECT_EQ (slot_note->velocity (), 30);

  // Duplicate note UUID is refused.
  const auto dup = dispatch (
    {
      "note", "shift_velocities"
  },
    {
      { "notes",
        nlohmann::json::array ({ id_of (*slot_note), id_of (*slot_note) }) },
      { "delta", 5 },
    });
  EXPECT_TRUE (dup.refused ());
  EXPECT_EQ (dup.refusal_kind, utils::RefusalKind::InvalidParameter);

  // Out-of-range delta is refused.
  const auto oob = dispatch (
    {
      "note", "shift_velocities"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*slot_note) }) },
      { "delta", 128 },
    });
  EXPECT_TRUE (oob.refused ());
  EXPECT_EQ (oob.refusal_kind, utils::RefusalKind::OutOfRange);

  // Note inside a detached clip is refused.
  auto detached_clip_ref =
    utils::create_object<MidiClip> (registry_, *tempo_map_wrapper_, registry_);
  auto detached_note_ref =
    utils::create_object<MidiNote> (registry_, *tempo_map_wrapper_);
  detached_clip_ref.get_object_as<MidiClip> ()
    ->ArrangerObjectOwner<MidiNote>::add_object (detached_note_ref);
  const auto detached = dispatch (
    {
      "note", "shift_velocities"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*detached_note_ref.get ()) }) },
      { "delta", 10 },
    });
  EXPECT_TRUE (detached.refused ());
  EXPECT_EQ (detached.refusal_kind, utils::RefusalKind::InvalidState);
}

// --- note.ramp_velocities ---

TEST_F (
  MidiAndAutomationFunctionOperationsTest,
  NoteRampVelocitiesInterpolatesClampsAndHandlesReversedAndEqualEndpoints)
{
  auto * track = add_midi_track ();
  auto * clip = add_midi_clip (track, 1000.0, 8000.0);
  // Clip starts at timeline 1000: notes land at timeline 1000, 2000, 3000, 5000.
  auto *    n1 = add_note (clip, 0.0, 60, 240.0, 64);
  auto *    n2 = add_note (clip, 1000.0, 62, 240.0, 64);
  auto *    n3 = add_note (clip, 2000.0, 64, 240.0, 64);
  auto *    n4 = add_note (clip, 4000.0, 65, 240.0, 64);
  const int undo_before = undo_stack_->count ();

  // Linear ramp from timeline 1000 (vel 10) to timeline 3000 (vel 110);
  // n4 at 5000 lies past the end and clamps to 110.
  const auto report = dispatch (
    {
      "note", "ramp_velocities"
  },
    {
      { "notes",
        nlohmann::json::array (
          { id_of (*n1), id_of (*n2), id_of (*n3), id_of (*n4) }) },
      { "start_ticks", 1000.0 },
      { "start_velocity", 10 },
      { "end_ticks", 3000.0 },
      { "end_velocity", 110 },
    });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (n1->velocity (), 10);
  EXPECT_EQ (n2->velocity (), 60);
  EXPECT_EQ (n3->velocity (), 110);
  EXPECT_EQ (n4->velocity (), 110);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  EXPECT_EQ (
    undo_stack_->text (undo_before), QStringLiteral ("Ramp Velocities"));
  EXPECT_EQ (report.affected_objects.size (), 4u);

  // Re-applying the same ramp is a no-op and pushes no command.
  const auto noop = dispatch (
    {
      "note", "ramp_velocities"
  },
    {
      { "notes",
        nlohmann::json::array (
          { id_of (*n1), id_of (*n2), id_of (*n3), id_of (*n4) }) },
      { "start_ticks", 1000.0 },
      { "start_velocity", 10 },
      { "end_ticks", 3000.0 },
      { "end_velocity", 110 },
    });
  ASSERT_TRUE (noop.applied ());
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  EXPECT_TRUE (noop.affected_objects.empty ());

  // Reversed endpoints (start_ticks 3000 vel 120 -> end_ticks 2000 vel 20):
  // n1 (1000) clamps to nearest endpoint 20, n4 (5000) clamps to 120.
  const auto reversed = dispatch (
    {
      "note", "ramp_velocities"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*n1), id_of (*n4) }) },
      { "start_ticks", 3000.0 },
      { "start_velocity", 120 },
      { "end_ticks", 2000.0 },
      { "end_velocity", 20 },
    });
  ASSERT_TRUE (reversed.applied ()) << reversed.message;
  EXPECT_EQ (n1->velocity (), 20);
  EXPECT_EQ (n4->velocity (), 120);

  // Equal endpoints assign end_velocity to every note.
  const auto vertical = dispatch (
    {
      "note", "ramp_velocities"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*n1), id_of (*n2) }) },
      { "start_ticks", 2000.0 },
      { "start_velocity", 30 },
      { "end_ticks", 2000.0 },
      { "end_velocity", 90 },
    });
  ASSERT_TRUE (vertical.applied ()) << vertical.message;
  EXPECT_EQ (n1->velocity (), 90);
  EXPECT_EQ (n2->velocity (), 90);

  undo_stack_->undo ();
  undo_stack_->undo ();
  undo_stack_->undo ();
  EXPECT_EQ (n1->velocity (), 64);
  EXPECT_EQ (n2->velocity (), 64);
  EXPECT_EQ (n3->velocity (), 64);
  EXPECT_EQ (n4->velocity (), 64);
}

TEST_F (
  MidiAndAutomationFunctionOperationsTest,
  NoteRampVelocitiesRefusesInvalidInput)
{
  auto * track = add_midi_track ();
  auto * clip = add_midi_clip (track);
  auto * note = add_note (clip, 0.0, 60, 240.0, 64);

  const auto dup = dispatch (
    {
      "note", "ramp_velocities"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*note), id_of (*note) }) },
      { "start_ticks", 0.0 },
      { "start_velocity", 10 },
      { "end_ticks", 1000.0 },
      { "end_velocity", 100 },
    });
  EXPECT_TRUE (dup.refused ());
  EXPECT_EQ (dup.refusal_kind, utils::RefusalKind::InvalidParameter);

  const auto bad_vel = dispatch (
    {
      "note", "ramp_velocities"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*note) }) },
      { "start_ticks", 0.0 },
      { "start_velocity", 200 },
      { "end_ticks", 1000.0 },
      { "end_velocity", 100 },
    });
  EXPECT_TRUE (bad_vel.refused ());
  EXPECT_EQ (bad_vel.refusal_kind, utils::RefusalKind::OutOfRange);

  auto orphan_ref =
    utils::create_object<MidiNote> (registry_, *tempo_map_wrapper_);
  const auto orphan = dispatch (
    {
      "note", "ramp_velocities"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*orphan_ref.get ()) }) },
      { "start_ticks", 0.0 },
      { "start_velocity", 10 },
      { "end_ticks", 1000.0 },
      { "end_velocity", 100 },
    });
  EXPECT_TRUE (orphan.refused ());
  EXPECT_EQ (orphan.refusal_kind, utils::RefusalKind::InvalidState);
}

// --- midi.apply_function ---

TEST_F (
  MidiAndAutomationFunctionOperationsTest,
  MidiApplyFunctionCrescendoTransformsNotesInOneUndoStep)
{
  auto *    track = add_midi_track ();
  auto *    clip = add_midi_clip (track);
  auto *    n1 = add_note (clip, 1000.0, 60, 240.0, 64);
  auto *    n2 = add_note (clip, 2000.0, 62, 240.0, 64);
  auto *    n3 = add_note (clip, 3000.0, 64, 240.0, 64);
  const int undo_before = undo_stack_->count ();

  const auto report = dispatch (
    {
      "midi", "apply_function"
  },
    {
      { "notes",
        nlohmann::json::array ({ id_of (*n1), id_of (*n2), id_of (*n3) }) },
      { "function",
        {
          { "kind", "crescendo" },
          { "start_velocity", 40 },
          { "end_velocity", 100 },
          { "curve_algorithm", "Exponent" },
          { "curviness", 0.0 },
        } },
    });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (n1->velocity (), 40);
  EXPECT_EQ (n2->velocity (), 70);
  EXPECT_EQ (n3->velocity (), 100);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  EXPECT_EQ (
    undo_stack_->text (undo_before), QStringLiteral ("Apply Crescendo"));
  ASSERT_TRUE (report.result.contains ("added_notes"));
  EXPECT_TRUE (report.result.at ("added_notes").empty ());
  EXPECT_EQ (report.affected_objects.size (), 3u);

  undo_stack_->undo ();
  EXPECT_EQ (n1->velocity (), 64);
  EXPECT_EQ (n2->velocity (), 64);
  EXPECT_EQ (n3->velocity (), 64);
  undo_stack_->redo ();
  EXPECT_EQ (n2->velocity (), 70);
}

TEST_F (
  MidiAndAutomationFunctionOperationsTest,
  MidiApplyFunctionFlamAddsGraceNotesAndReturnsTheirUuids)
{
  auto *    track = add_midi_track ();
  auto *    clip = add_midi_clip (track);
  auto *    note = add_note (clip, 1920.0, 60, 960.0, 60);
  const int undo_before = undo_stack_->count ();

  // Positive offset truncates the source note and adds a grace note after it.
  const auto positive = dispatch (
    {
      "midi", "apply_function"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*note) }) },
      { "function",
        {
          { "kind", "flam" },
          { "time_ms", 10.0 },
          { "velocity", 80 },
        } },
    });
  ASSERT_TRUE (positive.applied ()) << positive.message;
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  EXPECT_EQ (undo_stack_->text (undo_before), QStringLiteral ("Apply Flam"));
  EXPECT_NEAR (note->length ()->ticks (), 19.2, 1e-6);
  ASSERT_EQ (positive.result.at ("added_notes").size (), 1u);
  const auto grace_id =
    positive.result.at ("added_notes")[0].get<std::string> ();
  EXPECT_EQ (
    clip->ArrangerObjectOwner<MidiNote>::get_children_view ().size (), 2u);
  EXPECT_EQ (positive.affected_objects.size (), 2u);

  auto * grace_note =
    qobject_cast<MidiNote *> (registry_.find_by_raw_uuid (QUuid (
      utils::Utf8String::from_utf8_encoded_string (grace_id).to_qstring ())));
  ASSERT_NE (grace_note, nullptr);
  EXPECT_EQ (grace_note->velocity (), 80);
  EXPECT_EQ (grace_note->pitch (), 60);

  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 960.0);
  EXPECT_EQ (
    clip->ArrangerObjectOwner<MidiNote>::get_children_view ().size (), 1u);
  undo_stack_->redo ();
  EXPECT_NEAR (note->length ()->ticks (), 19.2, 1e-6);
  EXPECT_EQ (
    clip->ArrangerObjectOwner<MidiNote>::get_children_view ().size (), 2u);

  // Negative offset leaves the source note untouched and adds a grace note
  // before it, still under one "Apply Flam" undo step.
  undo_stack_->undo ();
  const auto negative = dispatch (
    {
      "midi", "apply_function"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*note) }) },
      { "function",
        {
          { "kind", "flam" },
          { "time_ms", -10.0 },
          { "velocity", 95 },
        } },
    });
  ASSERT_TRUE (negative.applied ()) << negative.message;
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 960.0);
  ASSERT_EQ (negative.result.at ("added_notes").size (), 1u);
  EXPECT_EQ (negative.affected_objects.size (), 1u);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  EXPECT_EQ (undo_stack_->text (undo_before), QStringLiteral ("Apply Flam"));
}

TEST_F (
  MidiAndAutomationFunctionOperationsTest,
  MidiApplyFunctionSupportsAllKindsAndClipSlotClips)
{
  auto * track = add_midi_track ();
  auto * scene = add_scene ();
  auto * slot = scene->clipSlots ()->clipSlotForTrack (track);
  ASSERT_NE (slot, nullptr);
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_add_midi_operation (), slot, std::nullopt, units::ticks (4000.0),
        std::nullopt, std::nullopt)
      .applied ());
  auto * clip = qobject_cast<MidiClip *> (slot->clip ());
  ASSERT_NE (clip, nullptr);
  auto *     n1 = add_note (clip, 0.0, 60, 240.0, 80);
  auto *     n2 = add_note (clip, 960.0, 72, 240.0, 80);
  const auto ids = nlohmann::json::array ({ id_of (*n1), id_of (*n2) });

  ASSERT_TRUE (
    dispatch (
      {
        "midi", "apply_function"
  },
      { { "notes", ids }, { "function", { { "kind", "flip_vertical" } } } })
      .applied ());
  EXPECT_EQ (n1->pitch (), 72);
  EXPECT_EQ (n2->pitch (), 60);

  ASSERT_TRUE (
    dispatch (
      {
        "midi", "apply_function"
  },
      { { "notes", ids }, { "function", { { "kind", "flip_horizontal" } } } })
      .applied ());
  EXPECT_DOUBLE_EQ (n1->position ()->ticks (), 960.0);
  EXPECT_DOUBLE_EQ (n2->position ()->ticks (), 0.0);

  ASSERT_TRUE (
    dispatch (
      {
        "midi", "apply_function"
  },
      { { "notes", ids }, { "function", { { "kind", "legato" } } } })
      .applied ());
  EXPECT_DOUBLE_EQ (n2->length ()->ticks (), 960.0);

  ASSERT_TRUE (
    dispatch (
      {
        "midi", "apply_function"
  },
      { { "notes", ids }, { "function", { { "kind", "portato" } } } })
      .applied ());
  EXPECT_DOUBLE_EQ (n2->length ()->ticks (), 912.0);

  ASSERT_TRUE (
    dispatch (
      {
        "midi", "apply_function"
  },
      { { "notes", ids }, { "function", { { "kind", "staccato" } } } })
      .applied ());
  EXPECT_DOUBLE_EQ (n1->length ()->ticks (), 48.0);
  EXPECT_DOUBLE_EQ (n2->length ()->ticks (), 48.0);

  // Staccato on already-48-tick notes pushes nothing.
  const int  undo_before_noop = undo_stack_->count ();
  const auto noop = dispatch (
    {
      "midi", "apply_function"
  },
    { { "notes", ids }, { "function", { { "kind", "staccato" } } } });
  ASSERT_TRUE (noop.applied ());
  EXPECT_EQ (undo_stack_->count (), undo_before_noop);
  EXPECT_TRUE (noop.affected_objects.empty ());
  EXPECT_TRUE (noop.result.at ("added_notes").empty ());

  ASSERT_TRUE (
    dispatch (
      {
        "midi", "apply_function"
  },
      {
        { "notes", ids },
        { "function",
          {
            { "kind", "strum" },
            { "ascending", false },
            { "time_ms", 100.0 },
          } },
      })
      .applied ());
  // Descending strum places the higher pitch (n1=72) at the earliest onset (0)
  // and offsets the lower pitch (n2=60) after it.
  EXPECT_DOUBLE_EQ (n1->position ()->ticks (), 0.0);
  EXPECT_GT (n2->position ()->ticks (), 0.0);

  // Flam on a clip-slot clip attaches its grace notes to the clip-slot clip.
  const auto flam = dispatch (
    {
      "midi", "apply_function"
  },
    { { "notes", nlohmann::json::array ({ id_of (*n1) }) },
      { "function", { { "kind", "flam" } } } });
  ASSERT_TRUE (flam.applied ()) << flam.message;
  EXPECT_EQ (flam.result.at ("added_notes").size (), 1u);
  EXPECT_EQ (
    clip->ArrangerObjectOwner<MidiNote>::get_children_view ().size (), 3u);
}

TEST_F (
  MidiAndAutomationFunctionOperationsTest,
  MidiApplyFunctionRefusesCrossClipDuplicatesAndInvalidOptions)
{
  auto * track = add_midi_track ();
  auto * clip1 = add_midi_clip (track, 0.0, 2000.0);
  auto * clip2 = add_midi_clip (track, 2000.0, 2000.0);
  auto * n1 = add_note (clip1, 0.0, 60, 240.0, 64);
  auto * n2 = add_note (clip2, 0.0, 64, 240.0, 64);

  const auto cross_clip = dispatch (
    {
      "midi", "apply_function"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*n1), id_of (*n2) }) },
      { "function", { { "kind", "staccato" } } },
    });
  EXPECT_TRUE (cross_clip.refused ());
  EXPECT_EQ (cross_clip.refusal_kind, utils::RefusalKind::InvalidParameter);

  const auto dup = dispatch (
    {
      "midi", "apply_function"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*n1), id_of (*n1) }) },
      { "function", { { "kind", "staccato" } } },
    });
  EXPECT_TRUE (dup.refused ());
  EXPECT_EQ (dup.refusal_kind, utils::RefusalKind::InvalidParameter);

  const auto bad_kind = dispatch (
    {
      "midi", "apply_function"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*n1) }) },
      { "function", { { "kind", "unknown" } } },
    });
  EXPECT_TRUE (bad_kind.refused ());
  EXPECT_EQ (bad_kind.refusal_kind, utils::RefusalKind::InvalidParameter);

  const auto extra_field = dispatch (
    {
      "midi", "apply_function"
  },
    {
      { "notes", nlohmann::json::array ({ id_of (*n1) }) },
      { "function", { { "kind", "staccato" }, { "time_ms", 10.0 } } },
    });
  EXPECT_TRUE (extra_field.refused ());
  EXPECT_EQ (extra_field.refusal_kind, utils::RefusalKind::InvalidParameter);
}

// --- automation.apply_function ---

TEST_F (
  MidiAndAutomationFunctionOperationsTest,
  AutomationApplyFunctionSupportsFlipVerticalFlipHorizontalAndFlatten)
{
  auto * track = add_audio_track ();
  auto * clip = add_automation_clip (track);
  auto * p1 = add_point (clip, 100.0, 0.2);
  auto * p2 = add_point (clip, 500.0, 0.9);
  p1->curveOpts ()->setCurviness (0.4);
  p2->curveOpts ()->setCurviness (-0.3);
  const auto ids = nlohmann::json::array ({ id_of (*p1), id_of (*p2) });
  const int  undo_before = undo_stack_->count ();

  const auto flip_v = dispatch (
    {
      "automation", "apply_function"
  },
    { { "automation_points", ids }, { "function", "flip_vertical" } });
  ASSERT_TRUE (flip_v.applied ()) << flip_v.message;
  EXPECT_FLOAT_EQ (p1->value (), 0.8f);
  EXPECT_FLOAT_EQ (p2->value (), 0.1f);
  EXPECT_DOUBLE_EQ (p1->curveOpts ()->curviness (), -0.4);
  EXPECT_DOUBLE_EQ (p2->curveOpts ()->curviness (), 0.3);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  EXPECT_EQ (
    undo_stack_->text (undo_before), QStringLiteral ("Apply Flip Vertical"));
  EXPECT_EQ (flip_v.affected_objects.size (), 2u);

  const auto flip_h = dispatch (
    {
      "automation", "apply_function"
  },
    { { "automation_points", ids }, { "function", "flip_horizontal" } });
  ASSERT_TRUE (flip_h.applied ()) << flip_h.message;
  EXPECT_DOUBLE_EQ (p1->position ()->ticks (), 500.0);
  EXPECT_DOUBLE_EQ (p2->position ()->ticks (), 100.0);
  EXPECT_DOUBLE_EQ (p1->curveOpts ()->curviness (), 0.4);

  const auto flatten = dispatch (
    {
      "automation", "apply_function"
  },
    { { "automation_points", ids }, { "function", "flatten" } });
  ASSERT_TRUE (flatten.applied ()) << flatten.message;
  EXPECT_EQ (
    p1->curveOpts ()->algorithm (), dsp::CurveOptions::Algorithm::Pulse);
  EXPECT_DOUBLE_EQ (p1->curveOpts ()->curviness (), 1.0);
  EXPECT_EQ (
    p2->curveOpts ()->algorithm (), dsp::CurveOptions::Algorithm::Pulse);
  EXPECT_DOUBLE_EQ (p2->curveOpts ()->curviness (), 1.0);

  // Re-applying flatten is a no-op and pushes nothing.
  const int  undo_after_flatten = undo_stack_->count ();
  const auto noop = dispatch (
    {
      "automation", "apply_function"
  },
    { { "automation_points", ids }, { "function", "flatten" } });
  ASSERT_TRUE (noop.applied ());
  EXPECT_EQ (undo_stack_->count (), undo_after_flatten);
  EXPECT_TRUE (noop.affected_objects.empty ());

  undo_stack_->undo ();
  undo_stack_->undo ();
  undo_stack_->undo ();
  EXPECT_FLOAT_EQ (p1->value (), 0.2f);
  EXPECT_DOUBLE_EQ (p1->position ()->ticks (), 100.0);
  EXPECT_DOUBLE_EQ (p1->curveOpts ()->curviness (), 0.4);
}

TEST_F (
  MidiAndAutomationFunctionOperationsTest,
  AutomationApplyFunctionRefusesCrossClipDuplicatesUnownedAndUnknown)
{
  auto * track = add_audio_track ();
  auto * clip1 = add_automation_clip (track, 0.0, 2000.0);
  auto * clip2 = add_automation_clip (track, 2000.0, 2000.0);
  auto * p1 = add_point (clip1, 100.0, 0.2);
  auto * p2 = add_point (clip2, 100.0, 0.8);

  const auto cross_clip = dispatch (
    {
      "automation", "apply_function"
  },
    {
      { "automation_points",
        nlohmann::json::array ({ id_of (*p1), id_of (*p2) }) },
      { "function", "flip_vertical" },
    });
  EXPECT_TRUE (cross_clip.refused ());
  EXPECT_EQ (cross_clip.refusal_kind, utils::RefusalKind::InvalidParameter);

  const auto dup = dispatch (
    {
      "automation", "apply_function"
  },
    {
      { "automation_points",
        nlohmann::json::array ({ id_of (*p1), id_of (*p1) }) },
      { "function", "flatten" },
    });
  EXPECT_TRUE (dup.refused ());
  EXPECT_EQ (dup.refusal_kind, utils::RefusalKind::InvalidParameter);

  const auto unknown = dispatch (
    {
      "automation", "apply_function"
  },
    {
      { "automation_points", nlohmann::json::array ({ id_of (*p1) }) },
      { "function", "flip-vertical" },
    });
  EXPECT_TRUE (unknown.refused ());
  EXPECT_EQ (unknown.refusal_kind, utils::RefusalKind::InvalidParameter);

  auto orphan_ref =
    utils::create_object<AutomationPoint> (registry_, *tempo_map_wrapper_);
  const auto orphan = dispatch (
    {
      "automation", "apply_function"
  },
    {
      { "automation_points",
        nlohmann::json::array ({ id_of (*orphan_ref.get ()) }) },
      { "function", "flatten" },
    });
  EXPECT_TRUE (orphan.refused ());
  EXPECT_EQ (orphan.refusal_kind, utils::RefusalKind::InvalidState);
}

} // namespace

} // namespace zrythm::operations
