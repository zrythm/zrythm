// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <filesystem>

#include "actions/arranger_object_selection_operator.h"
#include "commands/move_arranger_objects_command.h"
#include "commands/remove_arranger_object_command.h"
#include "dsp/audio_pool.h"
#include "dsp/content_time_warp.h"
#include "dsp/file_audio_source.h"
#include "services/clipboard.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_list_model.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/arrangement/audio_function.h"
#include "structure/project/port_connections_manager.h"
#include "structure/project/project_registry.h"
#include "structure/tracks/channel_send_routing.h"
#include "structure/tracks/singleton_tracks.h"
#include "structure/tracks/track_all.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/track_routing.h"
#include "utils/app_settings.h"
#include "utils/audio.h"
#include "utils/composite_object_registry.h"
#include "utils/io_utils.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/utf8_string.h"

#include <QSignalSpy>

#include "helpers/arranger_object_parts.h"
#include "helpers/in_memory_settings_backend.h"
#include "helpers/ramp_audio_source.h"
#include "helpers/scoped_qcoreapplication.h"

#include "operations/builtin_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include "unit/actions/arranger_object_selection_operator_test.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace zrythm::actions
{

using test_helpers::attach_ramp_source;

namespace AudioFunction = structure::arrangement::AudioFunction;

/// The function id as the operator receives it from QML.
QString
function_id (std::string_view id)
{
  return utils::Utf8String::from_utf8_encoded_string (id).to_qstring ();
}

/**
 * The operations of one registry: what an operator needs to call its
 * operations.
 */
struct OperationParts
{
  OperationParts (
    utils::IObjectRegistry          &registry,
    dsp::TempoMapWrapper            &tempo_map_wrapper,
    structure::tracks::TrackFactory &track_factory,
    undo::UndoStack                 &undo_stack)
      : composite_registry (registry, app_registry), track_collection (registry),
        track_routing (registry), channel_send_routing (track_collection),
        arranger_parts (tempo_map_wrapper, registry, track_collection)
  {
    operations::register_builtin_operations (operation_registry);
    environment = std::make_unique<operations::OperationEnvironment> (
      composite_registry, registry, undo_stack, track_collection, track_factory,
      track_routing, channel_send_routing, singleton_tracks,
      port_connections_manager, arranger_parts.arranger_object_factory (),
      arranger_parts.tempo_object_manager (), tempo_map_wrapper,
      arranger_parts.scenes ());
    dispatcher = std::make_unique<operations::OperationDispatcher> (
      operation_registry, *environment);
  }

  utils::ObjectRegistry                             app_registry;
  utils::CompositeObjectRegistry                    composite_registry;
  structure::tracks::TrackCollection                track_collection;
  structure::tracks::TrackRouting                   track_routing;
  structure::tracks::ChannelSendRouting             channel_send_routing;
  structure::tracks::SingletonTracks                singleton_tracks;
  structure::project::PortConnectionsManager        port_connections_manager;
  test_helpers::ArrangerObjectParts                 arranger_parts;
  operations::OperationRegistry                     operation_registry;
  std::unique_ptr<operations::OperationEnvironment> environment;
  std::unique_ptr<operations::OperationDispatcher>  dispatcher;
};

class ArrangerObjectSelectionOperatorTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    app_ = std::make_unique<test_helpers::ScopedQCoreApplication> ();
    tempo_map = std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
    tempo_map_wrapper = std::make_unique<dsp::TempoMapWrapper> (*tempo_map);

    app_settings = std::make_unique<utils::AppSettings> (
      std::make_unique<test_helpers::InMemorySettingsBackend> (),
      utils::UserDirectories{});

    // Factory needed for OperationParts and audio track helpers
    const structure::tracks::FinalTrackDependencies track_deps{
      *tempo_map_wrapper,
      registry_,
      structure::tracks::SoloedTracksExistGetter{ [] () { return false; } },
      {}
    };
    track_factory_ = std::make_unique<structure::tracks::TrackFactory> (
      [track_deps] () { return track_deps; });

    marker_ref = utils::create_object<structure::arrangement::Marker> (
      registry_, *tempo_map_wrapper,
      structure::arrangement::Marker::MarkerType::Custom);
    note_ref = utils::create_object<structure::arrangement::MidiNote> (
      registry_, *tempo_map_wrapper);
    midi_clip_ref = utils::create_object<structure::arrangement::MidiClip> (
      registry_, *tempo_map_wrapper, registry_);
    audio_clip_ref = utils::create_object<structure::arrangement::AudioClip> (
      registry_, *tempo_map_wrapper, registry_);
    // Not added to test_objects_ (kept out of the selection list model);
    // only used for direct (selection-independent) operations
    automation_clip_ref =
      utils::create_object<structure::arrangement::AutomationClip> (
        registry_, *tempo_map_wrapper, registry_);
    tempo_ref = utils::create_object<structure::arrangement::TempoObject> (
      registry_, *tempo_map_wrapper);
    time_signature_ref =
      utils::create_object<structure::arrangement::TimeSignatureObject> (
        registry_, *tempo_map_wrapper);

    test_objects_.get<structure::arrangement::random_access_index> ()
      .push_back (marker_ref);
    test_objects_.get<structure::arrangement::random_access_index> ()
      .push_back (note_ref);
    test_objects_.get<structure::arrangement::random_access_index> ()
      .push_back (midi_clip_ref);
    test_objects_.get<structure::arrangement::random_access_index> ()
      .push_back (audio_clip_ref);
    test_objects_.get<structure::arrangement::random_access_index> ()
      .push_back (tempo_ref);
    test_objects_.get<structure::arrangement::random_access_index> ()
      .push_back (time_signature_ref);

    // Store original positions and set initial values for testing
    marker_ref.get ()->position ()->setTicks (0.0);
    note_ref.get ()->position ()->setTicks (1000.0);
    midi_clip_ref.get ()->position ()->setTicks (2000.0);
    audio_clip_ref.get ()->position ()->setTicks (3000.0);
    tempo_ref.get ()->position ()->setTicks (4000.0);
    time_signature_ref.get ()->position ()->setTicks (5000.0);

    // Set initial length for resize tests
    note_ref.get_object_as<structure::arrangement::MidiNote> ()
      ->length ()
      ->setTicks (4000.0);
    midi_clip_ref.get_object_as<structure::arrangement::MidiClip> ()
      ->length ()
      ->setTicks (4000.0);
    midi_clip_ref.get_object_as<structure::arrangement::MidiClip> ()
      ->clipStartPosition ()
      ->setTicks (500.0);
    midi_clip_ref.get_object_as<structure::arrangement::MidiClip> ()
      ->loopStartPosition ()
      ->setTicks (1000.0);
    midi_clip_ref.get_object_as<structure::arrangement::MidiClip> ()
      ->loopEndPosition ()
      ->setTicks (3000.0);
    audio_clip_ref.get_object_as<structure::arrangement::AudioClip> ()
      ->fadeRange ()
      ->fadeOutLength ()
      ->setTicks (300.0);

    // Create undo stack with a recording callback so tests can assert whether
    // an engine pause was requested for a pushed command.
    engine_pause_requested_ = false;
    undo_stack_ = std::make_unique<undo::UndoStack> ([this] (auto action, bool) {
      engine_pause_requested_ = true;
      action ();
    });

    // Create selection model and set up with test objects
    selection_model_ = std::make_unique<QItemSelectionModel> (&list_model_);

    // Create mock owner for testing
    mock_owner_ = std::make_unique<MockArrangerObjectOwner> (registry_);

    // Add the objects to the mock owner
    mock_owner_->structure::arrangement::ArrangerObjectOwner<
      structure::arrangement::Marker>::add_object (marker_ref);
    mock_owner_->structure::arrangement::ArrangerObjectOwner<
      structure::arrangement::MidiNote>::add_object (note_ref);
    mock_owner_->structure::arrangement::ArrangerObjectOwner<
      structure::arrangement::MidiClip>::add_object (midi_clip_ref);
    mock_owner_->structure::arrangement::ArrangerObjectOwner<
      structure::arrangement::AudioClip>::add_object (audio_clip_ref);
    mock_owner_->structure::arrangement::ArrangerObjectOwner<
      structure::arrangement::AutomationClip>::add_object (automation_clip_ref);
    mock_owner_->structure::arrangement::ArrangerObjectOwner<
      structure::arrangement::TempoObject>::add_object (tempo_ref);
    mock_owner_->structure::arrangement::ArrangerObjectOwner<
      structure::arrangement::TimeSignatureObject>::
      add_object (time_signature_ref);

    // Create operator
    operation_parts_ = std::make_unique<OperationParts> (
      registry_, *tempo_map_wrapper, *track_factory_, *undo_stack_);
    operator_ = std::make_unique<ArrangerObjectSelectionOperator> (
      *undo_stack_, *operation_parts_->dispatcher,
      [] (structure::arrangement::ArrangerObject *)
        -> structure::tracks::Track * { return nullptr; },
      registry_, clipboard_);
  }

  // An audio track normalized to a single lane, with the keep-alive
  // reference that owns the track
  struct SingleLaneAudioTrack
  {
    structure::tracks::TrackUuidReference track_ref;
    structure::tracks::AudioTrack *       track;
    structure::tracks::TrackLaneList *    lanes;
  };
  SingleLaneAudioTrack make_single_lane_audio_track () const
  {
    auto track_ref =
      track_factory_->create_empty_track<structure::tracks::AudioTrack> ();
    auto * track = track_ref.get_object_as<structure::tracks::AudioTrack> ();
    auto * lanes = track->lanes ();
    for (
      const auto idx :
      std::views::iota (size_t{ 1 }, lanes->size ()) | std::views::reverse)
      lanes->removeLane (idx);
    return { std::move (track_ref), track, lanes };
  }

  // An operator whose track provider reports the track owning @p lane
  std::unique_ptr<ArrangerObjectSelectionOperator>
  make_lane_operator (structure::tracks::TrackLane * lane)
  {
    return std::make_unique<ArrangerObjectSelectionOperator> (
      *undo_stack_, *operation_parts_->dispatcher,
      [lane] (structure::arrangement::ArrangerObject *)
        -> structure::tracks::Track * { return lane->owner_list ()->track (); },
      registry_, clipboard_);
  }

  // Selects the row of the given object in the list model.
  void select_object (
    const structure::arrangement::ArrangerObjectUuidReference &ref,
    QItemSelectionModel::SelectionFlags flags = QItemSelectionModel::Select)
  {
    const int rows = list_model_.rowCount ();
    for (int i = 0; i < rows; ++i)
      {
        const auto variant = list_model_.data (
          list_model_.index (i, 0),
          structure::arrangement::ArrangerObjectListModel::
            ArrangerObjectUuidReferenceRole);
        if (
          auto * obj_ref =
            variant
              .value<structure::arrangement::ArrangerObjectUuidReference *> ();
          obj_ref != nullptr && obj_ref->id () == ref.id ())
          {
            selection_model_->select (list_model_.index (i, 0), flags);
            return;
          }
      }
    FAIL () << "Object not found in list model";
  }

  std::unique_ptr<dsp::TempoMap>        tempo_map;
  std::unique_ptr<dsp::TempoMapWrapper> tempo_map_wrapper;
  structure::project::ProjectRegistry   registry_;
  structure::arrangement::ArrangerObjectRefMultiIndexContainer test_objects_;
  std::unique_ptr<undo::UndoStack>                             undo_stack_;
  bool engine_pause_requested_{ false };
  // Declared before operator_ so destruction (reverse order) destroys
  // the operator while the clipboard it references still exists
  services::Clipboard                              clipboard_;
  std::unique_ptr<OperationParts>                  operation_parts_;
  std::unique_ptr<ArrangerObjectSelectionOperator> operator_;
  structure::arrangement::ArrangerObjectListModel  list_model_{ test_objects_ };
  std::unique_ptr<QItemSelectionModel>             selection_model_;
  std::unique_ptr<MockArrangerObjectOwner>         mock_owner_;
  std::unique_ptr<test_helpers::ScopedQCoreApplication> app_;
  std::unique_ptr<utils::AppSettings>                   app_settings;

  // For OperationParts and audio track helpers
  std::unique_ptr<structure::tracks::TrackFactory>    track_factory_;
  structure::arrangement::ArrangerObjectUuidReference note_ref{ registry_ };
  structure::arrangement::ArrangerObjectUuidReference marker_ref{ registry_ };
  structure::arrangement::ArrangerObjectUuidReference audio_clip_ref{
    registry_
  };
  structure::arrangement::ArrangerObjectUuidReference automation_clip_ref{
    registry_
  };
  structure::arrangement::ArrangerObjectUuidReference midi_clip_ref{ registry_ };
  structure::arrangement::ArrangerObjectUuidReference tempo_ref{ registry_ };
  structure::arrangement::ArrangerObjectUuidReference time_signature_ref{
    registry_
  };
};

// Test initial state after construction
TEST_F (ArrangerObjectSelectionOperatorTest, InitialState)
{
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (ArrangerObjectSelectionOperatorTest, DeleteObjectNullReturnsFalse)
{
  const int initial_count = undo_stack_->count ();

  EXPECT_FALSE (operator_->deleteObject (nullptr));
  EXPECT_EQ (undo_stack_->count (), initial_count);
}

TEST_F (ArrangerObjectSelectionOperatorTest, DeleteObjectUndeletableReturnsFalse)
{
  // Start markers are not deletable
  auto start_marker_ref = utils::create_object<structure::arrangement::Marker> (
    registry_, *tempo_map_wrapper,
    structure::arrangement::Marker::MarkerType::Start);

  const int  initial_count = undo_stack_->count ();
  QSignalSpy refused_spy (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  EXPECT_FALSE (operator_->deleteObject (start_marker_ref.get ()));
  EXPECT_EQ (undo_stack_->count (), initial_count);
  // No macro is open, so the refusal is reported
  EXPECT_EQ (refused_spy.count (), 1);
}

TEST_F (ArrangerObjectSelectionOperatorTest, DeleteObjectNotInOwnerReturnsFalse)
{
  // An object that no owner contains
  auto orphan_note_ref = utils::create_object<structure::arrangement::MidiNote> (
    registry_, *tempo_map_wrapper);

  const int  initial_count = undo_stack_->count ();
  QSignalSpy refused_spy (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  EXPECT_FALSE (operator_->deleteObject (orphan_note_ref.get ()));
  EXPECT_EQ (undo_stack_->count (), initial_count);
  // No macro is open, so the refusal is reported
  EXPECT_EQ (refused_spy.count (), 1);
}

// The undo stack must recognize tempo/time-signature object removals as
// requiring the audio engine to be paused (so the tempo map can be rebuilt
// without the RT thread reading torn data).
TEST_F (ArrangerObjectSelectionOperatorTest, RemoveTempoObjectRequestsEnginePause)
{
  bool            engine_pause_requested = false;
  undo::UndoStack stack ([&engine_pause_requested] (auto action, bool) {
    engine_pause_requested = true;
    action ();
  });

  stack.push (
    std::make_unique<commands::RemoveArrangerObjectCommand<
      structure::arrangement::TempoObject>> (*mock_owner_, tempo_ref));

  EXPECT_TRUE (engine_pause_requested)
    << "Removing a tempo object must request an engine pause";
}

// Non-tempo-map-affecting removals must NOT pause the engine.
TEST_F (
  ArrangerObjectSelectionOperatorTest,
  RemoveNonTempoObjectDoesNotRequestEnginePause)
{
  bool            engine_pause_requested = false;
  undo::UndoStack stack ([&engine_pause_requested] (auto action, bool) {
    engine_pause_requested = true;
    action ();
  });

  stack.push (
    std::make_unique<commands::RemoveArrangerObjectCommand<
      structure::arrangement::Marker>> (*mock_owner_, marker_ref));

  EXPECT_FALSE (engine_pause_requested);
}

// Test deleteObjects with no selection
TEST_F (ArrangerObjectSelectionOperatorTest, DeleteObjectsNoSelection)
{
  // Clear selection
  selection_model_->clear ();

  // Store initial undo stack count
  const int initial_count = undo_stack_->count ();

  // Attempt to delete with no selection
  bool result = operator_->deleteObjects (selection_model_.get ());
  EXPECT_FALSE (result);

  // No commands should be pushed
  EXPECT_EQ (undo_stack_->index (), initial_count);
}

// Test deleteObjects with undeletable objects
TEST_F (ArrangerObjectSelectionOperatorTest, DeleteObjectsUndeletableObject)
{ // Create a non-deletable marker (start marker)
  auto start_marker_ref = utils::create_object<structure::arrangement::Marker> (
    registry_, *tempo_map_wrapper,
    structure::arrangement::Marker::MarkerType::Start);

  // Clear existing objects and add only non-deletable marker
  test_objects_.get<structure::arrangement::random_access_index> ().clear ();
  test_objects_.get<structure::arrangement::random_access_index> ().push_back (
    start_marker_ref);

  // Update selection to only include non-deletable marker
  selection_model_->clear ();
  select_object (start_marker_ref);

  // Store initial undo stack count
  const int  initial_count = undo_stack_->count ();
  QSignalSpy refused_spy (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  // Attempt to delete non-deletable object
  bool result = operator_->deleteObjects (selection_model_.get ());
  EXPECT_FALSE (result);

  // No commands should be pushed for undeletable objects
  EXPECT_EQ (undo_stack_->index (), initial_count);
  // The call is refused once
  EXPECT_EQ (refused_spy.count (), 1);
}

// Test selectionHasTimebaseProviders
TEST_F (ArrangerObjectSelectionOperatorTest, SelectionHasTimebaseProviders)
{
  selection_model_->clear ();
  EXPECT_FALSE (
    operator_->selectionHasTimebaseProviders (selection_model_.get ()));

  // Audio clip (index 3) has a timebase provider
  select_object (audio_clip_ref);
  EXPECT_TRUE (
    operator_->selectionHasTimebaseProviders (selection_model_.get ()));
}

// A null selection model (e.g. a pane without a usable selection model)
// must make every selection-based operation a safe no-op
TEST_F (ArrangerObjectSelectionOperatorTest, NullSelectionModelIsNoOp)
{
  EXPECT_FALSE (operator_->copyObjects (nullptr));
  EXPECT_FALSE (operator_->cutObjects (nullptr));
  EXPECT_FALSE (operator_->cloneObjects (nullptr));
  EXPECT_TRUE (operator_->duplicateObjects (nullptr).empty ());
  EXPECT_FALSE (operator_->moveByTicks (nullptr, 100.0));
  EXPECT_FALSE (operator_->changeVelocities (nullptr, 10));
  EXPECT_FALSE (
    operator_->rampVelocities (nullptr, nullptr, 0.0, 0.0, 1000.0, 127.0));
  EXPECT_FALSE (operator_->deleteObjects (nullptr));
  EXPECT_FALSE (operator_->cutObjectsAt (nullptr, 4500.0));
  EXPECT_FALSE (operator_->toggleMute (nullptr));
  EXPECT_FALSE (operator_->selectionHasTimebaseProviders (nullptr));
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_FALSE (clipboard_.payload ().has_value ());
}

TEST_F (
  ArrangerObjectSelectionOperatorTest,
  ApplyAudioFunctionAppendsWholeClipInvertEntry)
{
  attach_ramp_source (
    registry_, *tempo_map_wrapper,
    *audio_clip_ref.get_object_as<structure::arrangement::AudioClip> (), 8);
  const auto audio_clip =
    audio_clip_ref.get_object_as<structure::arrangement::AudioClip> ();
  QSignalSpy rendered_spy (
    audio_clip, &structure::arrangement::AudioClip::renderedAudioChanged);

  const bool result = operator_->applyAudioFunction (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), -1.0,
    -1.0, function_id (AudioFunction::Invert::kId), {});
  EXPECT_TRUE (result);
  EXPECT_EQ (undo_stack_->index (), 1);
  EXPECT_EQ (rendered_spy.count (), 1);

  // The function appended one entry covering the clip's audible span
  const auto &entries = audio_clip->transform_entries ();
  ASSERT_EQ (entries.size (), 1u);
  const auto &entry = entries.front ();
  ASSERT_NE (std::get_if<AudioFunction::Invert> (&entry.kind), nullptr);
  EXPECT_DOUBLE_EQ (
    entry.start.asDouble (),
    audio_clip->clipStartPosition ()->asTick ().asDouble ());
  EXPECT_DOUBLE_EQ (
    entry.end.asDouble (),
    (audio_clip->clipStartPosition ()->asTick ()
     + audio_clip->length ()->asTick ())
      .asDouble ());

  // The rendered audio is inverted, while the pooled samples stay intact
  const auto window = AudioFunction::audio_clip_content_window (*audio_clip);
  EXPECT_FLOAT_EQ (window.getSample (0, 3), -3.f);
  EXPECT_FLOAT_EQ (window.getSample (1, 7), -7.f);
  {
    auto view = audio_clip->structure::arrangement::ArrangerObjectOwner<
      structure::arrangement::AudioSourceObject>::get_children_view ();
    auto                     &source = view.front ()->file_audio_source ();
    utils::audio::AudioBuffer samples (source.get_num_channels (), 8);
    source.read_span (units::samples (0), units::samples (8), samples);
    EXPECT_FLOAT_EQ (samples.getSample (0, 3), 3.f);
  }

  undo_stack_->undo ();
  EXPECT_TRUE (audio_clip->transform_entries ().empty ());
  undo_stack_->redo ();
  EXPECT_EQ (audio_clip->transform_entries ().size (), 1u);
}

TEST_F (
  ArrangerObjectSelectionOperatorTest,
  ApplyAudioFunctionFadeUsesSelectedRangeAndOptions)
{
  attach_ramp_source (
    registry_, *tempo_map_wrapper,
    *audio_clip_ref.get_object_as<structure::arrangement::AudioClip> (), 88200);
  const auto audio_clip =
    audio_clip_ref.get_object_as<structure::arrangement::AudioClip> ();

  const bool result = operator_->applyAudioFunction (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), 10.0,
    20.0, function_id (AudioFunction::FadeIn::kId),
    {
      { "curviness", 0.25 }
  });
  EXPECT_TRUE (result);

  const auto &entries = audio_clip->transform_entries ();
  ASSERT_EQ (entries.size (), 1u);
  const auto  &entry = entries.front ();
  const auto * fade = std::get_if<AudioFunction::FadeIn> (&entry.kind);
  ASSERT_NE (fade, nullptr);
  EXPECT_DOUBLE_EQ (entry.start.asDouble (), 10.0);
  EXPECT_DOUBLE_EQ (entry.end.asDouble (), 20.0);
  EXPECT_DOUBLE_EQ (fade->curve.curviness_, 0.25);
}

TEST_F (
  ArrangerObjectSelectionOperatorTest,
  ApplyAudioFunctionNormalizeFreezesGainOverRange)
{
  attach_ramp_source (
    registry_, *tempo_map_wrapper,
    *audio_clip_ref.get_object_as<structure::arrangement::AudioClip> (), 8);
  const auto audio_clip =
    audio_clip_ref.get_object_as<structure::arrangement::AudioClip> ();

  // The ramp's peak sample is 7, so normalizing to unity peak freezes a
  // gain of 1/7 into the entry
  const bool result = operator_->applyAudioFunction (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), -1.0,
    -1.0, function_id (AudioFunction::NormalizePeak::kId), {});
  EXPECT_TRUE (result);

  const auto  &entry = audio_clip->transform_entries ().front ();
  const auto * normalize =
    std::get_if<AudioFunction::NormalizePeak> (&entry.kind);
  ASSERT_NE (normalize, nullptr);
  EXPECT_NEAR (normalize->gain, 1.0 / 7.0, 1e-6);
}

TEST_F (
  ArrangerObjectSelectionOperatorTest,
  ApplyAudioFunctionNormalizeDefaultRangeClampsToLoopEndOnLoopedClips)
{
  attach_ramp_source (
    registry_, *tempo_map_wrapper,
    *audio_clip_ref.get_object_as<structure::arrangement::AudioClip> (), 2000);
  const auto audio_clip =
    audio_clip_ref.get_object_as<structure::arrangement::AudioClip> ();
  // Loop positions after the length, or the length change overrides them
  audio_clip->position ()->setTicks (0.);
  audio_clip->length ()->setTicks (
    tempo_map->samples_to_tick (units::samples (2000)).asDouble ());
  audio_clip->clipStartPosition ()->setTicks (0.);
  audio_clip->loopStartPosition ()->setTicks (
    tempo_map->samples_to_tick (units::samples (250)).asDouble ());
  audio_clip->loopEndPosition ()->setTicks (
    tempo_map->samples_to_tick (units::samples (750)).asDouble ());
  ASSERT_TRUE (audio_clip->looped ());

  // Without a selection, the entry covers the audible span up to the loop
  // end, not the full linear clip length
  EXPECT_TRUE (operator_->applyAudioFunction (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), -1.0,
    -1.0, function_id (AudioFunction::NormalizePeak::kId), {}));

  const auto  &entry = audio_clip->transform_entries ().front ();
  const auto * normalize =
    std::get_if<AudioFunction::NormalizePeak> (&entry.kind);
  ASSERT_NE (normalize, nullptr);
  EXPECT_DOUBLE_EQ (
    entry.start.asDouble (),
    audio_clip->clipStartPosition ()->asTick ().asDouble ());
  EXPECT_DOUBLE_EQ (
    entry.end.asDouble (),
    audio_clip->loopEndPosition ()->asTick ().asDouble ());
}

TEST_F (
  ArrangerObjectSelectionOperatorTest,
  MoveAudioTransformEntryReordersTheList)
{
  attach_ramp_source (
    registry_, *tempo_map_wrapper,
    *audio_clip_ref.get_object_as<structure::arrangement::AudioClip> (), 8);
  const auto audio_clip =
    audio_clip_ref.get_object_as<structure::arrangement::AudioClip> ();
  EXPECT_TRUE (operator_->applyAudioFunction (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), -1.0,
    -1.0, function_id (AudioFunction::Invert::kId), {}));
  EXPECT_TRUE (operator_->applyAudioFunction (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), -1.0,
    -1.0, function_id (AudioFunction::Reverse::kId), {}));
  ASSERT_EQ (audio_clip->transform_entries ().size (), 2u);
  EXPECT_EQ (
    audio_clip->transform_entries ().front ().kindId (),
    QStringLiteral ("invert-polarity"));

  EXPECT_TRUE (operator_->moveAudioTransformEntry (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), 0, 1));
  EXPECT_EQ (
    audio_clip->transform_entries ().front ().kindId (),
    QStringLiteral ("reverse"));
  EXPECT_EQ (undo_stack_->index (), 3);

  undo_stack_->undo ();
  EXPECT_EQ (
    audio_clip->transform_entries ().front ().kindId (),
    QStringLiteral ("invert-polarity"));

  // Out-of-range indices are refused
  QSignalSpy refused_spy (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);
  EXPECT_FALSE (operator_->moveAudioTransformEntry (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), 0, 2));
  EXPECT_EQ (refused_spy.count (), 1);
}

TEST_F (
  ArrangerObjectSelectionOperatorTest,
  RemoveAudioTransformEntryDeletesFromTheList)
{
  attach_ramp_source (
    registry_, *tempo_map_wrapper,
    *audio_clip_ref.get_object_as<structure::arrangement::AudioClip> (), 8);
  const auto audio_clip =
    audio_clip_ref.get_object_as<structure::arrangement::AudioClip> ();
  EXPECT_TRUE (operator_->applyAudioFunction (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), -1.0,
    -1.0, function_id (AudioFunction::Invert::kId), {}));
  EXPECT_TRUE (operator_->applyAudioFunction (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), -1.0,
    -1.0, function_id (AudioFunction::Reverse::kId), {}));

  EXPECT_TRUE (operator_->removeAudioTransformEntry (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), 0));
  ASSERT_EQ (audio_clip->transform_entries ().size (), 1u);
  EXPECT_EQ (
    audio_clip->transform_entries ().front ().kindId (),
    QStringLiteral ("reverse"));

  undo_stack_->undo ();
  EXPECT_EQ (audio_clip->transform_entries ().size (), 2u);
}

TEST_F (
  ArrangerObjectSelectionOperatorTest,
  SetAudioTransformEntryEnabledTogglesTheEntry)
{
  attach_ramp_source (
    registry_, *tempo_map_wrapper,
    *audio_clip_ref.get_object_as<structure::arrangement::AudioClip> (), 8);
  const auto audio_clip =
    audio_clip_ref.get_object_as<structure::arrangement::AudioClip> ();
  EXPECT_TRUE (operator_->applyAudioFunction (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), -1.0,
    -1.0, function_id (AudioFunction::Invert::kId), {}));

  EXPECT_TRUE (operator_->setAudioTransformEntryEnabled (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), 0,
    false));
  EXPECT_FALSE (audio_clip->transform_entries ().front ().is_enabled ());
  EXPECT_EQ (undo_stack_->index (), 2);

  // Setting the state the entry already has pushes nothing
  EXPECT_TRUE (operator_->setAudioTransformEntryEnabled (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), 0,
    false));
  EXPECT_EQ (undo_stack_->index (), 2);

  undo_stack_->undo ();
  EXPECT_TRUE (audio_clip->transform_entries ().front ().is_enabled ());
}

TEST_F (
  ArrangerObjectSelectionOperatorTest,
  BakeAudioClipRepointsClipAtBakedSourceAndClearsEntries)
{
  auto       temp_dir_obj = zrythm::utils::io::make_tmp_dir ();
  const auto pool_dir =
    utils::Utf8String::from_qstring (temp_dir_obj->path ()).to_path () / "pool";
  dsp::AudioPool pool (
    registry_, [pool_dir] () { return pool_dir; },
    [] () { return units::sample_rate (44100); });

  attach_ramp_source (
    registry_, *tempo_map_wrapper,
    *audio_clip_ref.get_object_as<structure::arrangement::AudioClip> (), 8);
  auto * audio_clip =
    audio_clip_ref.get_object_as<structure::arrangement::AudioClip> ();
  audio_clip->get_children_view ().front ()->file_audio_source ().set_store (
    pool.get_block_store ());
  const auto source_id =
    audio_clip->get_children_view ().front ()->audio_source_ref ().id ();

  // Baking without entries is refused
  QSignalSpy refused_spy (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);
  EXPECT_FALSE (operator_->bakeAudioClip (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ())));
  EXPECT_EQ (refused_spy.count (), 1);

  EXPECT_TRUE (operator_->applyAudioFunction (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), -1.0,
    -1.0, function_id (AudioFunction::Invert::kId), {}));
  EXPECT_TRUE (operator_->bakeAudioClip (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ())));

  EXPECT_TRUE (audio_clip->transform_entries ().empty ());
  EXPECT_NE (
    audio_clip->get_children_view ().front ()->audio_source_ref ().id (),
    source_id);
  auto &new_source =
    audio_clip->get_children_view ().front ()->file_audio_source ();
  utils::audio::AudioBuffer baked (2, 8);
  new_source.read_span (units::samples (0), units::samples (8), baked);
  EXPECT_FLOAT_EQ (baked.getSample (0, 3), -3.f);

  undo_stack_->undo ();
  EXPECT_EQ (
    audio_clip->get_children_view ().front ()->audio_source_ref ().id (),
    source_id);
  ASSERT_EQ (audio_clip->transform_entries ().size (), 1u);
}

TEST_F (
  ArrangerObjectSelectionOperatorTest,
  BakeAudioClipRefusedWhenNoEntriesAreEnabled)
{
  auto       temp_dir_obj = zrythm::utils::io::make_tmp_dir ();
  const auto pool_dir =
    utils::Utf8String::from_qstring (temp_dir_obj->path ()).to_path () / "pool";
  dsp::AudioPool pool (
    registry_, [pool_dir] () { return pool_dir; },
    [] () { return units::sample_rate (44100); });

  attach_ramp_source (
    registry_, *tempo_map_wrapper,
    *audio_clip_ref.get_object_as<structure::arrangement::AudioClip> (), 8);
  auto * audio_clip =
    audio_clip_ref.get_object_as<structure::arrangement::AudioClip> ();
  audio_clip->get_children_view ().front ()->file_audio_source ().set_store (
    pool.get_block_store ());

  EXPECT_TRUE (operator_->applyAudioFunction (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), -1.0,
    -1.0, function_id (AudioFunction::Invert::kId), {}));
  EXPECT_TRUE (operator_->setAudioTransformEntryEnabled (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), 0,
    false));

  QSignalSpy refused_spy (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);
  const auto undo_index = undo_stack_->index ();
  EXPECT_FALSE (operator_->bakeAudioClip (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ())));
  EXPECT_EQ (refused_spy.count (), 1);
  EXPECT_EQ (undo_stack_->index (), undo_index);
  EXPECT_EQ (audio_clip->transform_entries ().size (), 1u);
}

TEST_F (
  ArrangerObjectSelectionOperatorTest,
  ApplyAudioFunctionFadeWithoutSelectionIsRefused)
{
  attach_ramp_source (
    registry_, *tempo_map_wrapper,
    *audio_clip_ref.get_object_as<structure::arrangement::AudioClip> (), 8);
  QSignalSpy refused_spy (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  EXPECT_FALSE (operator_->applyAudioFunction (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), -1.0,
    -1.0, function_id (AudioFunction::FadeIn::kId), {}));
  EXPECT_EQ (refused_spy.count (), 1);
  EXPECT_EQ (undo_stack_->index (), 0);
}

TEST_F (
  ArrangerObjectSelectionOperatorTest,
  ApplyAudioFunctionUnknownFunctionIdIsRefused)
{
  attach_ramp_source (
    registry_, *tempo_map_wrapper,
    *audio_clip_ref.get_object_as<structure::arrangement::AudioClip> (), 8);
  QSignalSpy refused_spy (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  EXPECT_FALSE (operator_->applyAudioFunction (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), -1.0,
    -1.0, "no-such-function", {}));
  EXPECT_EQ (refused_spy.count (), 1);
  EXPECT_EQ (undo_stack_->index (), 0);
}

TEST_F (
  ArrangerObjectSelectionOperatorTest,
  ApplyAudioFunctionWithoutSourceIsRefused)
{
  QSignalSpy refused_spy (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  // The fixture's audio clip carries no audio source
  EXPECT_FALSE (operator_->applyAudioFunction (
    qobject_cast<structure::arrangement::Clip *> (audio_clip_ref.get ()), -1.0,
    -1.0, function_id (AudioFunction::Invert::kId), {}));
  EXPECT_EQ (refused_spy.count (), 1);
  EXPECT_EQ (undo_stack_->index (), 0);
}

// Selecting only objects without a color feature refuses color operations
TEST_F (ArrangerObjectSelectionOperatorTest, SetColorWithMarkerOnlySelection)
{
  select_object (marker_ref);

  EXPECT_FALSE (
    operator_->selectionHasColorableObjects (selection_model_.get ()));
  EXPECT_EQ (
    operator_->firstSelectedColorableObject (selection_model_.get ()), nullptr);

  EXPECT_FALSE (
    operator_->setColor (selection_model_.get (), QColor ("#FF0000")));
  EXPECT_FALSE (operator_->unsetColor (selection_model_.get ()));
}

// The color picker resolves the owning track of lane-owned clips
TEST_F (
  ArrangerObjectSelectionOperatorTest,
  FirstSelectedColorableObjectTrackOfLaneClip)
{
  const auto lane_track = make_single_lane_audio_track ();
  const auto lane_operator = make_lane_operator (lane_track.lanes->at (0));
  select_object (audio_clip_ref);

  EXPECT_EQ (
    lane_operator->firstSelectedColorableObjectTrack (selection_model_.get ()),
    lane_track.track);
}

} // namespace zrythm::actions
