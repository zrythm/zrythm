// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "dsp/chord_descriptor.h"
#include "dsp/curve.h"
#include "dsp/musical_scale.h"
#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/tick_types.h"
#include "dsp/timebase.h"
#include "dsp/timestretch_engine.h"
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
#include "utils/color.h"
#include "utils/composite_object_registry.h"
#include "utils/object_registry.h"
#include "utils/qt.h"
#include "utils/refusal.h"
#include "utils/registry_utils.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QSignalSpy>

#include "helpers/arranger_object_parts.h"
#include "helpers/scoped_qcoreapplication.h"

#include "operations/arranger_object_operations.h"
#include "operations/arranger_object_queries.h"
#include "operations/arranger_operations.h"
#include "operations/builtin_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"
#include "operations_test_helpers.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

namespace
{

using structure::arrangement::ArrangerObject;
using structure::arrangement::ArrangerObjectOwner;
using structure::arrangement::AudioClip;
using structure::arrangement::AutomationClip;
using structure::arrangement::AutomationPoint;
using structure::arrangement::ChordClip;
using structure::arrangement::ChordObject;
using structure::arrangement::Clip;
using structure::arrangement::Marker;
using structure::arrangement::MidiClip;
using structure::arrangement::MidiControlEvent;
using structure::arrangement::MidiNote;
using structure::arrangement::ScaleObject;
using structure::arrangement::TempoObject;
using structure::arrangement::TimeSignatureObject;

class ArrangerPropertyOperationsTest : public ::testing::Test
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
      *tempo_map_wrapper_, registry_, {}, processing_registry_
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
    auto ref =
      track_factory_->create_empty_track<structure::tracks::MidiTrack> ();
    auto * track = ref.get_object_as<structure::tracks::MidiTrack> ();
    track_collection_->add_track (ref);
    track->lanes ()->create_missing_lanes (0);
    return track;
  }

  structure::tracks::AudioTrack * add_audio_track ()
  {
    auto ref =
      track_factory_->create_empty_track<structure::tracks::AudioTrack> ();
    auto * track = ref.get_object_as<structure::tracks::AudioTrack> ();
    track_collection_->add_track (ref);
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

  MidiClip * add_midi_clip (structure::tracks::MidiTrack &track, double ticks)
  {
    auto * lane = track.lanes ()->getFirstLane ();
    EXPECT_TRUE (
      dispatcher_
        ->invoke (
          clip_add_midi_operation (), lane, at (ticks), units::ticks (960.0),
          std::nullopt, std::nullopt)
        .applied ());
    return lane->ArrangerObjectOwner<MidiClip>::get_children_view ().back ();
  }

  AudioClip *
  add_audio_clip (structure::tracks::AudioTrack &track, double ticks)
  {
    auto * lane = track.lanes ()->getFirstLane ();
    EXPECT_TRUE (
      dispatcher_
        ->invoke (clip_add_audio_operation (), lane, at (ticks), std::nullopt)
        .applied ());
    return lane->ArrangerObjectOwner<AudioClip>::get_children_view ().back ();
  }

  std::unique_ptr<test_helpers::ScopedQCoreApplication> app_;
  std::unique_ptr<dsp::TempoMap>                        tempo_map_;
  std::unique_ptr<dsp::TempoMapWrapper>                 tempo_map_wrapper_;
  // Declared before registry_ so that it is destroyed after it: the tracks
  // of registry_ hold references on the processors in it
  utils::ObjectRegistry                                  processing_registry_;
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

// ============================================================================
// arranger.mute and arranger.unmute
// ============================================================================

TEST_F (
  ArrangerPropertyOperationsTest,
  ArrangerMuteAndUnmuteCoverAllMuteableKindsAndClipSlots)
{
  auto * midi_track = add_midi_track ();
  auto * audio_track = add_audio_track ();
  auto * scene = add_scene ();

  auto * midi_clip = add_midi_clip (*midi_track, 0.0);
  auto * audio_clip = add_audio_clip (*audio_track, 0.0);

  auto * slot = scene->clipSlots ()->clipSlotForTrack (midi_track);
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_add_midi_operation (), slot, std::nullopt, units::ticks (960.0),
        std::nullopt, std::nullopt)
      .applied ());
  auto * slot_clip = slot->clip ();
  ASSERT_NE (slot_clip, nullptr);

  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        note_add_operation (), midi_clip, inside (0.0), 60,
        units::ticks (480.0), 90, 0)
      .applied ());
  auto * note =
    midi_clip->ArrangerObjectOwner<MidiNote>::get_children_view ().front ();

  auto * chord_track = singleton_tracks_->chordTrack ();
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_add_chord_operation (), chord_track, at (0.0),
        units::ticks (1920.0), std::nullopt)
      .applied ());
  auto * chord_clip =
    chord_track->ArrangerObjectOwner<ChordClip>::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        chord_add_operation (), chord_clip, inside (0.0), dsp::MusicalNote::C,
        dsp::ChordType::Major, dsp::ChordAccent::None, std::nullopt, 0)
      .applied ());
  auto * chord =
    chord_clip->ArrangerObjectOwner<ChordObject>::get_children_view ().front ();

  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        scale_add_operation (), chord_track, at (0.0), dsp::MusicalNote::C,
        dsp::MusicalScale::ScaleType::Major)
      .applied ());
  auto * scale =
    chord_track->ArrangerObjectOwner<ScaleObject>::get_children_view ().front ();

  auto * automation_track =
    audio_track->automationTracklist ()->automation_track_at (0);
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_add_automation_operation (), audio_track, automation_track,
        at (0.0), units::ticks (960.0), std::nullopt)
      .applied ());
  auto * automation_clip =
    automation_track->ArrangerObjectOwner<AutomationClip>::get_children_view ()
      .front ();

  const std::vector<ArrangerObject *> all{
    midi_clip,  audio_clip, slot_clip, note,
    chord_clip, chord,      scale,     automation_clip
  };
  const int undo_before = undo_stack_->count ();

  auto report = dispatcher_->invoke (arranger_mute_operation (), all);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.affected_objects.size (), all.size ());
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  for (const auto * object : all)
    {
      EXPECT_TRUE (object->mute ()->muted ());
    }

  // Muting already-muted objects is a no-op with no undo step.
  report = dispatcher_->invoke (arranger_mute_operation (), all);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.affected_objects.empty ());
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);

  // Undo restores all objects to unmuted in one step.
  undo_stack_->undo ();
  for (const auto * object : all)
    {
      EXPECT_FALSE (object->mute ()->muted ());
    }
  undo_stack_->redo ();
  for (const auto * object : all)
    {
      EXPECT_TRUE (object->mute ()->muted ());
    }

  // Unmute via JSON wire dispatch.
  auto ids = nlohmann::json::array ();
  for (const auto * object : all)
    {
      ids.push_back (id_of (*object));
    }
  report = dispatch (
    {
      "arranger", "unmute"
  },
    { { "objects", ids } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.affected_objects.size (), all.size ());
  for (const auto * object : all)
    {
      EXPECT_FALSE (object->mute ()->muted ());
    }

  // Unmuting already-unmuted objects is a no-op.
  const int undo_after_unmute = undo_stack_->count ();
  report = dispatch (
    {
      "arranger", "unmute"
  },
    { { "objects", ids } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.affected_objects.empty ());
  EXPECT_EQ (undo_stack_->count (), undo_after_unmute);
}

TEST_F (ArrangerPropertyOperationsTest, ArrangerMuteSkipsUnchangedObjects)
{
  auto * midi_track = add_midi_track ();
  auto * clip_a = add_midi_clip (*midi_track, 0.0);
  auto * clip_b = add_midi_clip (*midi_track, 1920.0);
  clip_a->mute ()->setMuted (true);

  const int  undo_before = undo_stack_->count ();
  const auto report = dispatcher_->invoke (
    arranger_mute_operation (), std::vector<ArrangerObject *>{ clip_a, clip_b });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (report.affected_objects.size (), 1u);
  EXPECT_EQ (report.affected_objects.front ().uuid, id_of (*clip_b));
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  EXPECT_TRUE (clip_a->mute ()->muted ());
  EXPECT_TRUE (clip_b->mute ()->muted ());

  // Undo restores clip_b to unmuted while clip_a remains muted.
  undo_stack_->undo ();
  EXPECT_TRUE (clip_a->mute ()->muted ());
  EXPECT_FALSE (clip_b->mute ()->muted ());
}

TEST_F (
  ArrangerPropertyOperationsTest,
  ArrangerMuteRefusesDuplicatesUnownedAndNonMuteableKinds)
{
  auto * midi_track = add_midi_track ();
  auto * audio_track = add_audio_track ();
  auto * midi_clip = add_midi_clip (*midi_track, 0.0);

  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        marker_add_operation (), singleton_tracks_->markerTrack (),
        utils::Utf8String (u8"M1"), at (960.0))
      .applied ());
  auto * marker =
    singleton_tracks_->markerTrack ()
      ->ArrangerObjectOwner<Marker>::get_children_view ()
      .back ();

  auto * automation_track =
    audio_track->automationTracklist ()->automation_track_at (0);
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_add_automation_operation (), audio_track, automation_track,
        at (0.0), units::ticks (960.0), std::nullopt)
      .applied ());
  auto * automation_clip =
    automation_track->ArrangerObjectOwner<AutomationClip>::get_children_view ()
      .front ();
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        automation_add_point_operation (), automation_clip, inside (0.0), 0.5)
      .applied ());
  auto * point =
    automation_clip->ArrangerObjectOwner<AutomationPoint>::get_children_view ()
      .front ();

  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        midi_add_control_event_operation (), midi_clip, inside (0.0),
        MidiControlEvent::EventType::ControlChange, 0, 1, 64)
      .applied ());
  auto * control_event =
    midi_clip->ArrangerObjectOwner<MidiControlEvent>::get_children_view ()
      .front ();

  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        tempo_add_operation (), at (960.0), 130.0,
        dsp::TempoEventWrapper::CurveType::Constant)
      .applied ());
  auto * tempo =
    arranger_parts_->tempo_object_manager ()
      .ArrangerObjectOwner<TempoObject>::get_children_view ()
      .back ();

  ASSERT_TRUE (
    dispatcher_
      ->invoke (tempo_add_time_signature_operation (), at (3840.0), 3, 4)
      .applied ());
  auto * time_sig =
    arranger_parts_->tempo_object_manager ()
      .ArrangerObjectOwner<TimeSignatureObject>::get_children_view ()
      .back ();

  auto orphan_clip =
    utils::create_object<MidiClip> (registry_, *tempo_map_wrapper_, registry_);

  const int undo_before = undo_stack_->count ();

  // Duplicate object.
  auto report = dispatcher_->invoke (
    arranger_mute_operation (),
    std::vector<ArrangerObject *>{ midi_clip, midi_clip });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  // Unowned object.
  report = dispatcher_->invoke (
    arranger_mute_operation (),
    std::vector<ArrangerObject *>{ orphan_clip.get () });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);

  // Non-muteable object kinds fail atomically without mutating valid siblings.
  for (
    ArrangerObject * non_muteable : std::vector<ArrangerObject *>{
      marker, point, control_event, tempo, time_sig })
    {
      report = dispatcher_->invoke (
        arranger_mute_operation (),
        std::vector<ArrangerObject *>{ midi_clip, non_muteable });
      EXPECT_TRUE (report.refused ());
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
    }

  EXPECT_FALSE (midi_clip->mute ()->muted ());
  EXPECT_EQ (undo_stack_->count (), undo_before);
}

TEST_F (
  ArrangerPropertyOperationsTest,
  ArrangerMuteRefusesChildrenOfDetachedAndDeletedClips)
{
  auto * midi_track = add_midi_track ();
  auto * scene = add_scene ();
  auto * timeline_clip = add_midi_clip (*midi_track, 0.0);
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        note_add_operation (), timeline_clip, inside (0.0), 60,
        units::ticks (480.0), 100, 0)
      .applied ());
  auto * removed_clip_note =
    timeline_clip->ArrangerObjectOwner<MidiNote>::get_children_view ().front ();

  // Removing the parent clip leaves both clip and note registered via the
  // remove command, so muting the child note must be refused.
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        arranger_remove_operation (),
        std::vector<ArrangerObject *>{ timeline_clip })
      .applied ());

  const int undo_before = undo_stack_->count ();
  auto      report = dispatcher_->invoke (
    arranger_mute_operation (),
    std::vector<ArrangerObject *>{ removed_clip_note });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_FALSE (removed_clip_note->mute ()->muted ());

  // A note inside a clip never attached to any track or clip slot is refused.
  auto orphan_clip =
    utils::create_object<MidiClip> (registry_, *tempo_map_wrapper_, registry_);
  auto orphan_note =
    utils::create_object<MidiNote> (registry_, *tempo_map_wrapper_);
  orphan_clip.get_object_as<MidiClip> ()
    ->ArrangerObjectOwner<MidiNote>::add_object (orphan_note);
  report = dispatcher_->invoke (
    arranger_mute_operation (),
    std::vector<ArrangerObject *>{ orphan_note.get () });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_FALSE (orphan_note.get ()->mute ()->muted ());
  EXPECT_EQ (undo_stack_->count (), undo_before);

  // A note inside a clip held by a clip slot is accepted.
  auto * slot = scene->clipSlots ()->clipSlotForTrack (midi_track);
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_add_midi_operation (), slot, std::nullopt, std::nullopt,
        std::nullopt, std::nullopt)
      .applied ());
  auto * slot_clip = qobject_cast<MidiClip *> (slot->clip ());
  ASSERT_NE (slot_clip, nullptr);
  auto slot_note =
    utils::create_object<MidiNote> (registry_, *tempo_map_wrapper_);
  slot_clip->ArrangerObjectOwner<MidiNote>::add_object (slot_note);
  report = dispatcher_->invoke (
    arranger_mute_operation (),
    std::vector<ArrangerObject *>{ slot_note.get () });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (slot_note.get ()->mute ()->muted ());
}

// ============================================================================
// clip.set_color and clip.unset_color
// ============================================================================

TEST_F (
  ArrangerPropertyOperationsTest,
  ClipSetAndUnsetColorApplyUndoSkipNoOpAndSupportClipSlots)
{
  auto * midi_track = add_midi_track ();
  auto * audio_track = add_audio_track ();
  auto * scene = add_scene ();

  auto * midi_clip = add_midi_clip (*midi_track, 0.0);
  auto * audio_clip = add_audio_clip (*audio_track, 0.0);
  auto * slot = scene->clipSlots ()->clipSlotForTrack (midi_track);
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_add_midi_operation (), slot, std::nullopt, units::ticks (960.0),
        std::nullopt, std::nullopt)
      .applied ());
  auto * slot_clip = slot->clip ();
  ASSERT_NE (slot_clip, nullptr);

  const int undo_before = undo_stack_->count ();

  // Unsetting when no clip uses a custom color is a no-op.
  auto report = dispatcher_->invoke (
    clip_unset_color_operation (),
    std::vector<Clip *>{ midi_clip, audio_clip, slot_clip });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.affected_objects.empty ());
  EXPECT_EQ (undo_stack_->count (), undo_before);

  // Set color on timeline and clip-slot clips via JSON.
  report = dispatch (
    {
      "clip", "set_color"
  },
    {
      { "clips",
        nlohmann::json::array (
          { id_of (*midi_clip), id_of (*audio_clip), id_of (*slot_clip) }) },
      { "color", "#ff5588" },
    });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.affected_objects.size (), 3u);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  for (
    const Clip * clip : std::vector<Clip *>{ midi_clip, audio_clip, slot_clip })
    {
      EXPECT_TRUE (clip->color ()->useColor ());
      EXPECT_EQ (clip->color ()->color (), QColor ("#ff5588"));
    }

  // Setting the same color again is a no-op.
  report = dispatcher_->invoke (
    clip_set_color_operation (),
    std::vector<Clip *>{ midi_clip, audio_clip, slot_clip },
    utils::Color::from_hex ("#ff5588"));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.affected_objects.empty ());
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);

  // Unset color on one clip, then unset all three: only the remaining two
  // change.
  ASSERT_TRUE (
    dispatcher_
      ->invoke (clip_unset_color_operation (), std::vector<Clip *>{ midi_clip })
      .applied ());
  EXPECT_FALSE (midi_clip->color ()->useColor ());
  const int undo_before_partial = undo_stack_->count ();
  report = dispatcher_->invoke (
    clip_unset_color_operation (),
    std::vector<Clip *>{ midi_clip, audio_clip, slot_clip });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.affected_objects.size (), 2u);
  EXPECT_EQ (undo_stack_->count (), undo_before_partial + 1);
  EXPECT_FALSE (audio_clip->color ()->useColor ());
  EXPECT_FALSE (slot_clip->color ()->useColor ());

  // Undo restores audio_clip and slot_clip while midi_clip stays unset.
  undo_stack_->undo ();
  EXPECT_FALSE (midi_clip->color ()->useColor ());
  EXPECT_TRUE (audio_clip->color ()->useColor ());
  EXPECT_TRUE (slot_clip->color ()->useColor ());
}

TEST_F (
  ArrangerPropertyOperationsTest,
  ClipColorRefusesDuplicatesUnownedNonClipAndBadHex)
{
  auto * midi_track = add_midi_track ();
  auto * midi_clip = add_midi_clip (*midi_track, 0.0);
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        marker_add_operation (), singleton_tracks_->markerTrack (),
        utils::Utf8String (u8"M1"), at (0.0))
      .applied ());
  auto * marker =
    singleton_tracks_->markerTrack ()
      ->ArrangerObjectOwner<Marker>::get_children_view ()
      .back ();
  auto orphan_clip =
    utils::create_object<MidiClip> (registry_, *tempo_map_wrapper_, registry_);

  const int undo_before = undo_stack_->count ();

  auto report = dispatcher_->invoke (
    clip_set_color_operation (), std::vector<Clip *>{ midi_clip, midi_clip },
    utils::Color::from_hex ("#112233"));
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  report = dispatcher_->invoke (
    clip_set_color_operation (),
    std::vector<Clip *>{ orphan_clip.get_object_as<MidiClip> () },
    utils::Color::from_hex ("#112233"));
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);

  report = dispatch (
    {
      "clip", "set_color"
  },
    { { "clips", nlohmann::json::array ({ id_of (*marker) }) },
      { "color", "#112233" } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);

  report = dispatch (
    {
      "clip", "set_color"
  },
    { { "clips", nlohmann::json::array ({ id_of (*midi_clip) }) },
      { "color", "not-a-color" } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  EXPECT_FALSE (midi_clip->color ()->useColor ());
  EXPECT_EQ (undo_stack_->count (), undo_before);
}

// ============================================================================
// clip.set_timebase and clip.clear_timebase
// ============================================================================

TEST_F (
  ArrangerPropertyOperationsTest,
  ClipSetAndClearTimebaseApplyUndoSkipNoOpAndSupportClipSlots)
{
  auto * audio_track = add_audio_track ();
  auto * scene = add_scene ();
  auto * timeline_clip = add_audio_clip (*audio_track, 0.0);
  auto * slot = scene->clipSlots ()->clipSlotForTrack (audio_track);
  ASSERT_TRUE (
    dispatcher_
      ->invoke (clip_add_audio_operation (), slot, std::nullopt, std::nullopt)
      .applied ());
  auto * slot_clip = slot->clip ();
  ASSERT_NE (slot_clip, nullptr);

  const int undo_before = undo_stack_->count ();

  // Clearing when no clip has an override is a no-op.
  auto report = dispatcher_->invoke (
    clip_clear_timebase_operation (),
    std::vector<Clip *>{ timeline_clip, slot_clip });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.affected_objects.empty ());
  EXPECT_EQ (undo_stack_->count (), undo_before);

  // Set Absolute override over JSON on both clips.
  report = dispatch (
    {
      "clip", "set_timebase"
  },
    {
      { "clips",
        nlohmann::json::array ({ id_of (*timeline_clip), id_of (*slot_clip) }) },
      { "timebase", "Absolute" },
    });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.affected_objects.size (), 2u);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  EXPECT_EQ (
    timeline_clip->timebaseProvider ()->overrideValue (),
    dsp::Timebase::Absolute);
  EXPECT_EQ (
    slot_clip->timebaseProvider ()->overrideValue (), dsp::Timebase::Absolute);

  // Repeating the same override is a no-op.
  report = dispatcher_->invoke (
    clip_set_timebase_operation (),
    std::vector<Clip *>{ timeline_clip, slot_clip }, dsp::Timebase::Absolute);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.affected_objects.empty ());
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);

  // Clear overrides over JSON, then undo and redo.
  report = dispatch (
    {
      "clip", "clear_timebase"
  },
    { { "clips",
        nlohmann::json::array (
          { id_of (*timeline_clip), id_of (*slot_clip) }) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.affected_objects.size (), 2u);
  EXPECT_FALSE (timeline_clip->timebaseProvider ()->hasOverride ());
  EXPECT_FALSE (slot_clip->timebaseProvider ()->hasOverride ());

  undo_stack_->undo ();
  EXPECT_EQ (
    timeline_clip->timebaseProvider ()->overrideValue (),
    dsp::Timebase::Absolute);
  EXPECT_EQ (
    slot_clip->timebaseProvider ()->overrideValue (), dsp::Timebase::Absolute);
  undo_stack_->redo ();
  EXPECT_FALSE (timeline_clip->timebaseProvider ()->hasOverride ());
  EXPECT_FALSE (slot_clip->timebaseProvider ()->hasOverride ());
}

TEST_F (
  ArrangerPropertyOperationsTest,
  ClipTimebaseRefusesDuplicatesAndUnownedClips)
{
  auto * midi_track = add_midi_track ();
  auto * clip = add_midi_clip (*midi_track, 0.0);
  auto   orphan_clip =
    utils::create_object<MidiClip> (registry_, *tempo_map_wrapper_, registry_);

  const int undo_before = undo_stack_->count ();

  auto report = dispatcher_->invoke (
    clip_set_timebase_operation (), std::vector<Clip *>{ clip, clip },
    dsp::Timebase::Absolute);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  report = dispatcher_->invoke (
    clip_clear_timebase_operation (),
    std::vector<Clip *>{ orphan_clip.get_object_as<MidiClip> () });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);

  EXPECT_EQ (undo_stack_->count (), undo_before);
}

TEST_F (
  ArrangerPropertyOperationsTest,
  ClipTimebaseCommandKeepsClipSlotClipAliveAfterSlotClear)
{
  auto * audio_track = add_audio_track ();
  auto * scene = add_scene ();
  auto * slot = scene->clipSlots ()->clipSlotForTrack (audio_track);

  // Attach a clip directly to the slot so only the slot holds a reference,
  // matching a clip loaded from a saved project.
  {
    auto slot_clip_ref = utils::create_object<AudioClip> (
      registry_, *tempo_map_wrapper_, registry_);
    slot->setClip (slot_clip_ref.get_object_as<AudioClip> ());
  }
  QPointer<Clip> slot_clip (slot->clip ());
  ASSERT_NE (slot_clip, nullptr);

  const auto report = dispatcher_->invoke (
    clip_set_timebase_operation (), std::vector<Clip *>{ slot_clip.data () },
    dsp::Timebase::Absolute);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (
    slot_clip->timebaseProvider ()->overrideValue (), dsp::Timebase::Absolute);

  // Clearing the slot drops the slot's reference; the undo command pins the
  // clip alive so undoing still restores its TimebaseProvider safely.
  slot->clearClip ();
  ASSERT_NE (slot_clip, nullptr);

  undo_stack_->undo ();
  ASSERT_NE (slot_clip, nullptr);
  EXPECT_FALSE (slot_clip->timebaseProvider ()->hasOverride ());

  // Pushing a new command discards the undone timebase command and releases
  // the last reference to the cleared clip.
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        marker_add_operation (), singleton_tracks_->markerTrack (),
        utils::Utf8String (u8"DropRedo"), at (0.0))
      .applied ());
  EXPECT_EQ (slot_clip, nullptr);
}

// ============================================================================
// clip.set_timestretch_mode
// ============================================================================

TEST_F (
  ArrangerPropertyOperationsTest,
  ClipSetTimestretchModeAppliesUndoSkipsNoOpAndRefusesRepitch)
{
  auto * audio_track = add_audio_track ();
  auto * midi_track = add_midi_track ();
  auto * scene = add_scene ();
  auto * timeline_clip = add_audio_clip (*audio_track, 0.0);
  auto * midi_clip = add_midi_clip (*midi_track, 0.0);
  auto * slot = scene->clipSlots ()->clipSlotForTrack (audio_track);
  ASSERT_TRUE (
    dispatcher_
      ->invoke (clip_add_audio_operation (), slot, std::nullopt, std::nullopt)
      .applied ());
  auto * slot_clip = qobject_cast<AudioClip *> (slot->clip ());
  ASSERT_NE (slot_clip, nullptr);

  ASSERT_EQ (
    timeline_clip->stretchAlgorithm (),
    dsp::StretchOptions::Algorithm::Polyphonic);
  ASSERT_EQ (
    slot_clip->stretchAlgorithm (), dsp::StretchOptions::Algorithm::Polyphonic);

  QSignalSpy timeline_props_spy (
    timeline_clip, &ArrangerObject::propertiesChanged);
  QSignalSpy slot_props_spy (slot_clip, &ArrangerObject::propertiesChanged);

  const int undo_before = undo_stack_->count ();

  // Setting the default mode already held is a no-op.
  auto report = dispatcher_->invoke (
    clip_set_timestretch_mode_operation (),
    std::vector<AudioClip *>{ timeline_clip, slot_clip },
    dsp::StretchOptions::Algorithm::Polyphonic);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.affected_objects.empty ());
  EXPECT_EQ (undo_stack_->count (), undo_before);
  EXPECT_EQ (timeline_props_spy.count (), 0);
  EXPECT_EQ (slot_props_spy.count (), 0);

  // Set Beats via JSON on timeline and clip-slot clips.
  report = dispatch (
    {
      "clip", "set_timestretch_mode"
  },
    {
      { "clips",
        nlohmann::json::array ({ id_of (*timeline_clip), id_of (*slot_clip) }) },
      { "mode", "Beats" },
    });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.affected_objects.size (), 2u);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  EXPECT_EQ (
    timeline_clip->stretchAlgorithm (), dsp::StretchOptions::Algorithm::Beats);
  EXPECT_EQ (
    slot_clip->stretchAlgorithm (), dsp::StretchOptions::Algorithm::Beats);
  EXPECT_EQ (timeline_props_spy.count (), 1);
  EXPECT_EQ (slot_props_spy.count (), 1);

  undo_stack_->undo ();
  EXPECT_EQ (
    timeline_clip->stretchAlgorithm (),
    dsp::StretchOptions::Algorithm::Polyphonic);
  EXPECT_EQ (
    slot_clip->stretchAlgorithm (), dsp::StretchOptions::Algorithm::Polyphonic);
  EXPECT_EQ (timeline_props_spy.count (), 2);
  EXPECT_EQ (slot_props_spy.count (), 2);
  undo_stack_->redo ();
  EXPECT_EQ (
    timeline_clip->stretchAlgorithm (), dsp::StretchOptions::Algorithm::Beats);

  // Repitch is refused with Unsupported without pushing a command.
  const int undo_after_beats = undo_stack_->count ();
  report = dispatch (
    {
      "clip", "set_timestretch_mode"
  },
    { { "clips", nlohmann::json::array ({ id_of (*timeline_clip) }) },
      { "mode", "Repitch" } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_EQ (
    timeline_clip->stretchAlgorithm (), dsp::StretchOptions::Algorithm::Beats);
  EXPECT_EQ (undo_stack_->count (), undo_after_beats);

  // Non-audio clip, duplicate, and unowned audio clip are refused.
  report = dispatch (
    {
      "clip", "set_timestretch_mode"
  },
    { { "clips", nlohmann::json::array ({ id_of (*midi_clip) }) },
      { "mode", "Monophonic" } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);

  report = dispatcher_->invoke (
    clip_set_timestretch_mode_operation (),
    std::vector<AudioClip *>{ timeline_clip, timeline_clip },
    dsp::StretchOptions::Algorithm::Monophonic);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  auto orphan =
    utils::create_object<AudioClip> (registry_, *tempo_map_wrapper_, registry_);
  report = dispatcher_->invoke (
    clip_set_timestretch_mode_operation (),
    std::vector<AudioClip *>{ orphan.get_object_as<AudioClip> () },
    dsp::StretchOptions::Algorithm::Monophonic);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
}

// ============================================================================
// Query output (clip.get, scale.list) and compact track.get
// ============================================================================

TEST_F (
  ArrangerPropertyOperationsTest,
  QueriesExposeObjectAndClipPropertiesWhileKeepingTrackGetCompact)
{
  auto * midi_track = add_midi_track ();
  auto * audio_track = add_audio_track ();
  auto * midi_clip = add_midi_clip (*midi_track, 0.0);
  auto * audio_clip = add_audio_clip (*audio_track, 0.0);

  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        note_add_operation (), midi_clip, inside (0.0), 60,
        units::ticks (480.0), 90, 0)
      .applied ());
  auto * note =
    midi_clip->ArrangerObjectOwner<MidiNote>::get_children_view ().front ();

  auto * chord_track = singleton_tracks_->chordTrack ();
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_add_chord_operation (), chord_track, at (0.0),
        units::ticks (1920.0), std::nullopt)
      .applied ());
  auto * chord_clip =
    chord_track->ArrangerObjectOwner<ChordClip>::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        chord_add_operation (), chord_clip, inside (0.0), dsp::MusicalNote::C,
        dsp::ChordType::Major, dsp::ChordAccent::None, std::nullopt, 0)
      .applied ());
  auto * chord =
    chord_clip->ArrangerObjectOwner<ChordObject>::get_children_view ().front ();

  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        scale_add_operation (), chord_track, at (0.0), dsp::MusicalNote::C,
        dsp::MusicalScale::ScaleType::Major)
      .applied ());
  auto * scale =
    chord_track->ArrangerObjectOwner<ScaleObject>::get_children_view ().front ();

  auto * automation_track =
    audio_track->automationTracklist ()->automation_track_at (0);
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_add_automation_operation (), audio_track, automation_track,
        at (0.0), units::ticks (960.0), std::nullopt)
      .applied ());
  auto * automation_clip =
    automation_track->ArrangerObjectOwner<AutomationClip>::get_children_view ()
      .front ();
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        automation_add_point_operation (), automation_clip, inside (0.0), 0.5)
      .applied ());
  auto * point =
    automation_clip->ArrangerObjectOwner<AutomationPoint>::get_children_view ()
      .front ();
  point->curveOpts ()->setAlgorithm (dsp::CurveOptions::Algorithm::Vital);
  point->curveOpts ()->setCurviness (0.25);

  // Initial clip.get on midi_clip before edits.
  auto report = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*midi_clip) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &initial_midi = report.result.at ("clip");
  EXPECT_DOUBLE_EQ (
    initial_midi.at ("content_length_ticks").get<double> (), 960.0);
  EXPECT_DOUBLE_EQ (initial_midi.at ("clip_start_ticks").get<double> (), 0.0);
  EXPECT_DOUBLE_EQ (initial_midi.at ("loop_start_ticks").get<double> (), 0.0);
  EXPECT_DOUBLE_EQ (initial_midi.at ("loop_end_ticks").get<double> (), 960.0);
  EXPECT_FALSE (initial_midi.at ("looped").get<bool> ());
  EXPECT_FALSE (initial_midi.at ("muted").get<bool> ());
  EXPECT_TRUE (initial_midi.at ("color").is_null ());
  EXPECT_TRUE (initial_midi.at ("timebase_override").is_null ());
  EXPECT_EQ (
    initial_midi.at ("effective_timebase").get<std::string> (), "Musical");
  EXPECT_FALSE (initial_midi.contains ("timestretch_mode"));
  EXPECT_FALSE (report.result.at ("items").at (0).at ("muted").get<bool> ());

  // Apply property edits and verify clip.get / scale.list reflect them.
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        arranger_mute_operation (),
        std::vector<ArrangerObject *>{ midi_clip, note, chord, scale })
      .applied ());
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_set_color_operation (), std::vector<Clip *>{ midi_clip },
        utils::Color::from_hex ("#075588"))
      .applied ());
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_set_timebase_operation (), std::vector<Clip *>{ midi_clip },
        dsp::Timebase::Absolute)
      .applied ());
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_set_timestretch_mode_operation (),
        std::vector<AudioClip *>{ audio_clip },
        dsp::StretchOptions::Algorithm::Monophonic)
      .applied ());
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_set_loop_points_operation (), midi_clip,
        std::optional{ inside (120.0) }, std::optional{ inside (240.0) },
        std::optional{ inside (720.0) })
      .applied ());

  report = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*midi_clip) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &updated_midi = report.result.at ("clip");
  EXPECT_DOUBLE_EQ (
    updated_midi.at ("content_length_ticks").get<double> (), 960.0);
  EXPECT_DOUBLE_EQ (updated_midi.at ("clip_start_ticks").get<double> (), 120.0);
  EXPECT_DOUBLE_EQ (updated_midi.at ("loop_start_ticks").get<double> (), 240.0);
  EXPECT_DOUBLE_EQ (updated_midi.at ("loop_end_ticks").get<double> (), 720.0);
  EXPECT_TRUE (updated_midi.at ("looped").get<bool> ());
  EXPECT_TRUE (updated_midi.at ("muted").get<bool> ());
  EXPECT_EQ (updated_midi.at ("color").get<std::string> (), "#075588");
  EXPECT_EQ (
    updated_midi.at ("timebase_override").get<std::string> (), "Absolute");
  EXPECT_EQ (
    updated_midi.at ("effective_timebase").get<std::string> (), "Absolute");
  EXPECT_TRUE (report.result.at ("items").at (0).at ("muted").get<bool> ());

  report = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*audio_clip) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (
    report.result.at ("clip").at ("timestretch_mode").get<std::string> (),
    "Monophonic");

  report = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*chord_clip) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.result.at ("items").at (0).at ("muted").get<bool> ());

  report = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*automation_clip) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &described_point = report.result.at ("items").at (0);
  EXPECT_EQ (
    described_point.at ("curve_algorithm").get<std::string> (), "Vital");
  EXPECT_DOUBLE_EQ (described_point.at ("curve_curviness").get<double> (), 0.25);

  report = dispatch ({ "scale", "list" }, nlohmann::json::object ());
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (report.result.at ("items").size (), 1u);
  EXPECT_TRUE (report.result.at ("items").at (0).at ("muted").get<bool> ());

  // track.get keeps clip summaries compact.
  report = dispatch (
    {
      "track", "get"
  },
    { { "track", id_of (*audio_track) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &lane_clip = report.result.at ("lanes").at (0).at ("clips").at (0);
  EXPECT_EQ (lane_clip.at ("uuid").get<std::string> (), id_of (*audio_clip));
  EXPECT_FALSE (lane_clip.contains ("content_length_ticks"));
  EXPECT_FALSE (lane_clip.contains ("clip_start_ticks"));
  EXPECT_FALSE (lane_clip.contains ("loop_start_ticks"));
  EXPECT_FALSE (lane_clip.contains ("loop_end_ticks"));
  EXPECT_FALSE (lane_clip.contains ("looped"));
  EXPECT_FALSE (lane_clip.contains ("muted"));
  EXPECT_FALSE (lane_clip.contains ("color"));
  EXPECT_FALSE (lane_clip.contains ("timebase_override"));
  EXPECT_FALSE (lane_clip.contains ("timestretch_mode"));
}

// ============================================================================
// clip.set_loop_points and clip.reset_loop_points
// ============================================================================

TEST_F (
  ArrangerPropertyOperationsTest,
  ClipSetLoopPointsFullPartialAtomicAndUndoRedo)
{
  auto * midi_track = add_midi_track ();
  auto * clip = add_midi_clip (*midi_track, 0.0);
  clip->length ()->setTicks (3840.0);
  ASSERT_TRUE (clip->trackBounds ());
  ASSERT_DOUBLE_EQ (clip->loopEndPosition ()->ticks (), 3840.0);

  // Partial update: set only loop_end_ticks via JSON wire dispatch.
  const int undo_before = undo_stack_->count ();
  auto      report = dispatch (
    OperationId{
      .group = "clip", .function = "set_loop_points"
  },
    {
      { "clip", id_of (*clip) },
      { "loop_end_ticks", 960.0 },
    });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (report.affected_objects.size (), 1u);
  EXPECT_EQ (report.affected_objects.front ().uuid, id_of (*clip));
  EXPECT_EQ (report.affected_objects.front ().kind, "midi_clip");
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  ASSERT_EQ (report.command_texts.size (), 1u);
  EXPECT_EQ (report.command_texts.front (), "Change Clip Loop Points");
  EXPECT_DOUBLE_EQ (clip->clipStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (clip->loopStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (clip->loopEndPosition ()->ticks (), 960.0);
  EXPECT_FALSE (clip->trackBounds ());
  EXPECT_TRUE (clip->looped ());

  // Atomic non-overlapping shift: move loop from [0, 960] to [1920, 3840].
  report = dispatch (
    OperationId{
      .group = "clip", .function = "set_loop_points"
  },
    {
      { "clip", id_of (*clip) },
      { "clip_start_ticks", 480.0 },
      { "loop_start_ticks", 1920.0 },
      { "loop_end_ticks", 3840.0 },
    });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (undo_stack_->count (), undo_before + 2);
  EXPECT_DOUBLE_EQ (clip->clipStartPosition ()->ticks (), 480.0);
  EXPECT_DOUBLE_EQ (clip->loopStartPosition ()->ticks (), 1920.0);
  EXPECT_DOUBLE_EQ (clip->loopEndPosition ()->ticks (), 3840.0);
  EXPECT_FALSE (clip->trackBounds ());

  // No-op when values and track_bounds already match.
  const auto rev_before_noop = undo_stack_->revision ();
  report = dispatch (
    OperationId{
      .group = "clip", .function = "set_loop_points"
  },
    {
      { "clip", id_of (*clip) },
      { "clip_start_ticks", 480.0 },
    });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.affected_objects.empty ());
  EXPECT_TRUE (report.command_texts.empty ());
  EXPECT_EQ (undo_stack_->count (), undo_before + 2);
  EXPECT_EQ (undo_stack_->revision (), rev_before_noop);

  // Undo steps back through the atomic shift and the initial edit.
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (clip->clipStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (clip->loopStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (clip->loopEndPosition ()->ticks (), 960.0);
  EXPECT_FALSE (clip->trackBounds ());

  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (clip->clipStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (clip->loopStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (clip->loopEndPosition ()->ticks (), 3840.0);
  EXPECT_TRUE (clip->trackBounds ());

  undo_stack_->redo ();
  undo_stack_->redo ();
  EXPECT_DOUBLE_EQ (clip->clipStartPosition ()->ticks (), 480.0);
  EXPECT_DOUBLE_EQ (clip->loopStartPosition ()->ticks (), 1920.0);
  EXPECT_DOUBLE_EQ (clip->loopEndPosition ()->ticks (), 3840.0);

  // Setting the default range (0, 0, content length) re-engages trackBounds.
  report = dispatch (
    OperationId{
      .group = "clip", .function = "set_loop_points"
  },
    {
      { "clip", id_of (*clip) },
      { "clip_start_ticks", 0.0 },
      { "loop_start_ticks", 0.0 },
      { "loop_end_ticks", 3840.0 },
    });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (clip->trackBounds ());
  EXPECT_FALSE (clip->looped ());
}

TEST_F (ArrangerPropertyOperationsTest, ClipSetLoopPointsWorksOnClipSlotClips)
{
  auto * midi_track = add_midi_track ();
  auto * scene = add_scene ();
  auto * slot = scene->clipSlots ()->clipSlotForTrack (midi_track);
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_add_midi_operation (), slot, std::nullopt, units::ticks (1920.0),
        std::nullopt, std::nullopt)
      .applied ());
  auto * slot_clip = slot->clip ();
  ASSERT_NE (slot_clip, nullptr);

  const auto report = dispatcher_->invoke (
    clip_set_loop_points_operation (), slot_clip, std::optional{ inside (0.0) },
    std::optional{ inside (480.0) }, std::optional{ inside (1440.0) });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_DOUBLE_EQ (slot_clip->loopStartPosition ()->ticks (), 480.0);
  EXPECT_DOUBLE_EQ (slot_clip->loopEndPosition ()->ticks (), 1440.0);
  EXPECT_FALSE (slot_clip->trackBounds ());

  const auto reset_report =
    dispatcher_->invoke (clip_reset_loop_points_operation (), slot_clip);
  ASSERT_TRUE (reset_report.applied ()) << reset_report.message;
  EXPECT_DOUBLE_EQ (slot_clip->loopStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (slot_clip->loopEndPosition ()->ticks (), 1920.0);
  EXPECT_TRUE (slot_clip->trackBounds ());
}

TEST_F (
  ArrangerPropertyOperationsTest,
  ClipSetLoopPointsRefusesInvalidInputsAndDetachedClips)
{
  auto * midi_track = add_midi_track ();
  auto * clip = add_midi_clip (*midi_track, 0.0);
  clip->length ()->setTicks (1920.0);
  const int undo_before = undo_stack_->count ();

  // None of the three positions supplied -> InvalidParameter.
  auto report = dispatch (
    OperationId{
      .group = "clip", .function = "set_loop_points"
  },
    { { "clip", id_of (*clip) } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  // loop_end_ticks less than 1 tick after loop_start_ticks -> OutOfRange.
  report = dispatch (
    OperationId{
      .group = "clip", .function = "set_loop_points"
  },
    {
      { "clip", id_of (*clip) },
      { "loop_start_ticks", 960.0 },
      { "loop_end_ticks", 960.5 },
    });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  // loop_end_ticks less than 1 tick after clip_start_ticks -> OutOfRange.
  report = dispatch (
    OperationId{
      .group = "clip", .function = "set_loop_points"
  },
    {
      { "clip", id_of (*clip) },
      { "clip_start_ticks", 960.0 },
      { "loop_end_ticks", 960.0 },
    });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  // Partial update pushing clip_start_ticks past current loop_end_ticks.
  report = dispatch (
    OperationId{
      .group = "clip", .function = "set_loop_points"
  },
    {
      { "clip", id_of (*clip) },
      { "clip_start_ticks", 1920.0 },
    });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  // Negative tick -> OutOfRange from parameter validation.
  report = dispatch (
    OperationId{
      .group = "clip", .function = "set_loop_points"
  },
    {
      { "clip", id_of (*clip) },
      { "clip_start_ticks", -1.0 },
    });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  // Detached (unowned) clip -> InvalidState.
  auto orphan_ref =
    arranger_parts_->arranger_object_factory ()
      .get_builder<MidiClip> ()
      .build_in_registry ();
  auto * orphan = orphan_ref.get_object_as<MidiClip> ();
  orphan->length ()->setTicks (1920.0);
  report = dispatcher_->invoke (
    clip_set_loop_points_operation (), orphan, std::optional{ inside (100.0) },
    std::nullopt, std::nullopt);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);

  // Non-clip UUID -> NotFound.
  auto * marker_track = singleton_tracks_->markerTrack ();
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        marker_add_operation (), marker_track,
        utils::Utf8String::from_utf8_encoded_string ("M1"), at (0.0))
      .applied ());
  auto * marker =
    marker_track->ArrangerObjectOwner<Marker>::get_children_view ().back ();
  report = dispatch (
    OperationId{
      .group = "clip", .function = "set_loop_points"
  },
    {
      { "clip", id_of (*marker) },
      { "loop_end_ticks", 960.0 },
    });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);

  // None of the refused calls mutated the clip or pushed a command.
  EXPECT_DOUBLE_EQ (clip->clipStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (clip->loopStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (clip->loopEndPosition ()->ticks (), 1920.0);
  EXPECT_TRUE (clip->trackBounds ());
  EXPECT_EQ (undo_stack_->count (), undo_before + 1); // only marker_add pushed
}

TEST_F (
  ArrangerPropertyOperationsTest,
  ClipResetLoopPointsResetsToBoundsElidesNoOpAndRefusesDetached)
{
  auto * midi_track = add_midi_track ();
  auto * clip = add_midi_clip (*midi_track, 0.0);
  clip->length ()->setTicks (3840.0);

  // Already at default range with track_bounds on: no-op.
  const int  undo_before = undo_stack_->count ();
  const auto rev_before = undo_stack_->revision ();
  auto       report = dispatch (
    OperationId{
      .group = "clip", .function = "reset_loop_points"
  },
    { { "clip", id_of (*clip) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.affected_objects.empty ());
  EXPECT_TRUE (report.command_texts.empty ());
  EXPECT_EQ (undo_stack_->count (), undo_before);
  EXPECT_EQ (undo_stack_->revision (), rev_before);

  // Customize loop points, then reset via JSON wire dispatch.
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_set_loop_points_operation (), clip, std::optional{ inside (240.0) },
        std::optional{ inside (480.0) }, std::optional{ inside (1920.0) })
      .applied ());
  ASSERT_FALSE (clip->trackBounds ());

  report = dispatch (
    OperationId{
      .group = "clip", .function = "reset_loop_points"
  },
    { { "clip", id_of (*clip) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (report.affected_objects.size (), 1u);
  EXPECT_EQ (report.affected_objects.front ().uuid, id_of (*clip));
  EXPECT_EQ (report.affected_objects.front ().kind, "midi_clip");
  ASSERT_EQ (report.command_texts.size (), 1u);
  EXPECT_EQ (report.command_texts.front (), "Reset Clip Loop Points");
  EXPECT_DOUBLE_EQ (clip->clipStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (clip->loopStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (clip->loopEndPosition ()->ticks (), 3840.0);
  EXPECT_TRUE (clip->trackBounds ());
  EXPECT_FALSE (clip->looped ());

  // Undo restores the custom loop points and disabled trackBounds.
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (clip->clipStartPosition ()->ticks (), 240.0);
  EXPECT_DOUBLE_EQ (clip->loopStartPosition ()->ticks (), 480.0);
  EXPECT_DOUBLE_EQ (clip->loopEndPosition ()->ticks (), 1920.0);
  EXPECT_FALSE (clip->trackBounds ());

  // Default positions with trackBounds disabled still re-engage trackBounds.
  clip->set_loop_range (inside (0.0), inside (0.0), inside (3840.0));
  ASSERT_FALSE (clip->trackBounds ());
  report = dispatch (
    OperationId{
      .group = "clip", .function = "reset_loop_points"
  },
    { { "clip", id_of (*clip) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (report.affected_objects.size (), 1u);
  EXPECT_TRUE (clip->trackBounds ());

  // Detached clip is refused with InvalidState.
  auto orphan_ref =
    arranger_parts_->arranger_object_factory ()
      .get_builder<MidiClip> ()
      .build_in_registry ();
  auto * orphan = orphan_ref.get_object_as<MidiClip> ();
  report = dispatcher_->invoke (clip_reset_loop_points_operation (), orphan);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
}

} // namespace

} // namespace zrythm::operations
