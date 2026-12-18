// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

#include "actions/arranger_object_selection_operator.h"
#include "dsp/audio_pool.h"
#include "dsp/chord_descriptor.h"
#include "dsp/curve.h"
#include "dsp/file_audio_source.h"
#include "dsp/tick_types.h"
#include "dsp/timebase.h"
#include "dsp/timestretch_engine.h"
#include "services/clipboard.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_list_model.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/audio_source_object.h"
#include "structure/arrangement/automation_function.h"
#include "structure/arrangement/midi_function.h"
#include "structure/project/project.h"
#include "structure/tracks/chord_track.h"
#include "undo/undo_stack.h"
#include "utils/composite_object_registry.h"
#include "utils/enum_utils.h"
#include "utils/io_utils.h"
#include "utils/registry_utils.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QColor>
#include <QItemSelectionModel>
#include <QSignalSpy>
#include <QString>
#include <QUuid>
#include <QVariantMap>

#include "helpers/project_fixture.h"
#include "helpers/ramp_audio_source.h"

#include "operations/arranger_object_operations.h"
#include "operations/builtin_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include <gtest/gtest.h>

namespace zrythm::actions
{

using structure::arrangement::ArrangerObject;
using structure::arrangement::ArrangerObjectOwner;
using structure::arrangement::ArrangerObjectUuidReference;
using structure::arrangement::AudioClip;
using structure::arrangement::AutomationClip;
using structure::arrangement::AutomationPoint;
using structure::arrangement::ChordClip;
using structure::arrangement::ChordObject;
using structure::arrangement::Marker;
using structure::arrangement::MidiClip;
using structure::arrangement::MidiNote;
using structure::arrangement::ScaleObject;
using structure::tracks::Track;

using AutomationClips = ArrangerObjectOwner<AutomationClip>;
using AutomationPoints = ArrangerObjectOwner<AutomationPoint>;

/**
 * The removal, move and resize methods of the operator on a project.
 * Each one hands its objects to the operation that does the work.
 */
class ArrangerObjectSelectionOperatorShellTest
    : public test_helpers::ProjectTestFixture
{
protected:
  void SetUp () override
  {
    ProjectTestFixture::SetUp ();
    project_ = create_minimal_project ();
    // gives the project its chord track, marker track and master track
    project_->add_default_tracks ();
    undo_stack_ = std::make_unique<undo::UndoStack> ([] (auto action, bool) {
      action ();
    });
    operations::register_builtin_operations (operation_registry_);
    composite_registry_ = std::make_unique<utils::CompositeObjectRegistry> (
      project_->get_registry (), app_registry_);
    environment_ = std::make_unique<operations::OperationEnvironment> (
      *composite_registry_, project_->get_registry (), *undo_stack_,
      *project_->tracklist ()->collection (), *project_->track_factory_,
      *project_->tracklist ()->trackRouting (),
      *project_->tracklist ()->channelSendRouting (),
      *project_->tracklist ()->singletonTracks (),
      *project_->port_connections_manager_, *project_->arrangerObjectFactory (),
      *project_->tempoObjectManager (), *project_->getTempoMap (),
      *project_->clipLauncher ()->scenes (), project_->getTransport (),
      operations::SessionHooks{},
      operations::ClipboardSupport (
        clipboard_, project_->projectRegistry (), [this] () {
          return project_->project_id ().toString (QUuid::WithoutBraces);
        }));
    dispatcher_ = std::make_unique<operations::OperationDispatcher> (
      operation_registry_, *environment_);
    operator_ = std::make_unique<ArrangerObjectSelectionOperator> (
      *undo_stack_, *dispatcher_,
      [] (ArrangerObject *) -> Track * { return nullptr; }, clipboard_);
  }

  void TearDown () override
  {
    operator_.reset ();
    dispatcher_.reset ();
    environment_.reset ();
    undo_stack_.reset ();
    composite_registry_.reset ();
    // The references point into the registry of the project, and the
    // project references the hardware the base fixture owns
    object_refs_.clear ();
    track_refs_.clear ();
    project_.reset ();
  }

  /** A list model over the given objects, with a selection model. */
  struct ObjectSelection
  {
    explicit ObjectSelection (
      std::initializer_list<ArrangerObjectUuidReference> refs)
    {
      for (const auto &ref : refs)
        {
          objects.get<structure::arrangement::random_access_index> ()
            .push_back (ref);
        }
    }

    /** Selects the row of @p object. */
    void select (const ArrangerObject &object) const
    {
      const int rows = model.rowCount ();
      for (const auto row : std::views::iota (0, rows))
        {
          const auto variant = model.data (
            model.index (row, 0),
            structure::arrangement::ArrangerObjectListModel::
              ArrangerObjectUuidReferenceRole);
          const auto * ref = variant.value<
            structure::arrangement::ArrangerObjectUuidReference *> ();
          if (ref != nullptr && ref->id () == object.get_uuid ())
            {
              selection.select (
                model.index (row, 0), QItemSelectionModel::Select);
              return;
            }
        }
      FAIL () << "Object not found in the list model";
    }

    structure::arrangement::ArrangerObjectRefMultiIndexContainer objects;
    structure::arrangement::ArrangerObjectListModel model{ objects };
    mutable QItemSelectionModel                     selection{ &model };
  };

  /** Adds a custom marker to the marker track and returns it. */
  Marker * add_custom_marker ()
  {
    object_refs_.push_back (
      utils::create_object<Marker> (
        project_->get_registry (), *project_->getTempoMap (),
        Marker::MarkerType::Custom));
    marker_track ()->ArrangerObjectOwner<Marker>::add_object (
      object_refs_.back ());
    return object_refs_.back ().get_object_as<Marker> ();
  }

  /** The start marker of the song, which the project creates. */
  Marker * start_marker ()
  {
    for (
      auto * marker :
      marker_track ()->ArrangerObjectOwner<Marker>::get_children_view ())
      {
        if (marker->markerType () == Marker::MarkerType::Start)
          return marker;
      }
    return nullptr;
  }

  /**
   * Adds a MIDI track whose first lane holds a MIDI clip with one
   * note, and returns the clip and the note.
   */
  std::pair<MidiClip *, MidiNote *> add_track_with_clip_and_note ()
  {
    track_refs_.push_back (
      project_->track_factory_
        ->create_empty_track<structure::tracks::MidiTrack> ());
    project_->tracklist ()->collection ()->add_track (track_refs_.back ());
    auto * track =
      track_refs_.back ().get_object_as<structure::tracks::MidiTrack> ();
    track->lanes ()->create_missing_lanes (0);
    object_refs_.push_back (
      utils::create_object<MidiClip> (
        project_->get_registry (), *project_->getTempoMap (),
        project_->get_registry ()));
    auto * clip = object_refs_.back ().get_object_as<MidiClip> ();
    track->lanes ()->getFirstLane ()->ArrangerObjectOwner<MidiClip>::add_object (
      object_refs_.back ());
    object_refs_.push_back (
      utils::create_object<MidiNote> (
        project_->get_registry (), *project_->getTempoMap ()));
    auto * note = object_refs_.back ().get_object_as<MidiNote> ();
    clip->ArrangerObjectOwner<MidiNote>::add_object (object_refs_.back ());
    return { clip, note };
  }

  /**
   * Adds an automation clip that lasts 960 ticks to a new audio track
   * through the operations, with one point of value 0.5, and returns
   * the point.
   */
  AutomationPoint * add_automation_point ()
  {
    track_refs_.push_back (
      project_->track_factory_
        ->create_empty_track<structure::tracks::AudioTrack> ());
    auto * track =
      track_refs_.back ().get_object_as<structure::tracks::AudioTrack> ();
    project_->tracklist ()->collection ()->add_track (track_refs_.back ());
    auto * automation_track =
      track->automationTracklist ()->automation_track_at (0);
    EXPECT_TRUE (
      dispatcher_
        ->invoke (
          operations::clip_add_automation_operation (), track, automation_track,
          dsp::TimelineTick{ units::ticks (0.0) }, units::ticks (960.0),
          std::nullopt)
        .applied ());
    auto * clip =
      automation_track->AutomationClips::get_children_view ().front ();
    EXPECT_TRUE (
      dispatcher_
        ->invoke (
          operations::automation_add_point_operation (), clip,
          dsp::ContentTick{ units::ticks (0.0) }, 0.5)
        .applied ());
    return clip->AutomationPoints::get_children_view ().front ();
  }

  /**
   * Adds an audio track whose first lane holds an audio clip with no
   * audio, added through the operations, and returns the clip.
   */
  AudioClip * add_audio_clip ()
  {
    track_refs_.push_back (
      project_->track_factory_
        ->create_empty_track<structure::tracks::AudioTrack> ());
    auto * track =
      track_refs_.back ().get_object_as<structure::tracks::AudioTrack> ();
    project_->tracklist ()->collection ()->add_track (track_refs_.back ());
    track->lanes ()->create_missing_lanes (0);
    auto * lane = track->lanes ()->getFirstLane ();
    EXPECT_TRUE (
      dispatcher_
        ->invoke (
          operations::clip_add_audio_operation (), lane,
          dsp::TimelineTick{ units::ticks (0.0) }, std::nullopt)
        .applied ());
    return lane->ArrangerObjectOwner<AudioClip>::get_children_view ().front ();
  }

  /** Adds a scale object to the chord track and returns it. */
  ScaleObject * add_scale_object ()
  {
    object_refs_.push_back (
      utils::create_object<ScaleObject> (
        project_->get_registry (), *project_->getTempoMap ()));
    auto * scale_object = object_refs_.back ().get_object_as<ScaleObject> ();
    project_->tracklist ()
      ->singletonTracks ()
      ->chordTrack ()
      ->ArrangerObjectOwner<ScaleObject>::add_object (object_refs_.back ());
    return scale_object;
  }

  /** A reference that keeps @p object registered for the test. */
  ArrangerObjectUuidReference reference_of (const ArrangerObject &object) const
  {
    return ArrangerObjectUuidReference{
      object.get_uuid (), project_->get_registry ()
    };
  }

  structure::tracks::MarkerTrack * marker_track () const
  {
    return project_->tracklist ()->singletonTracks ()->markerTrack ();
  }

  std::unique_ptr<structure::project::Project>       project_;
  utils::ObjectRegistry                              app_registry_;
  std::unique_ptr<utils::CompositeObjectRegistry>    composite_registry_;
  std::unique_ptr<undo::UndoStack>                   undo_stack_;
  operations::OperationRegistry                      operation_registry_;
  std::unique_ptr<operations::OperationEnvironment>  environment_;
  std::unique_ptr<operations::OperationDispatcher>   dispatcher_;
  services::Clipboard                                clipboard_;
  std::unique_ptr<ArrangerObjectSelectionOperator>   operator_;
  std::vector<structure::tracks::TrackUuidReference> track_refs_;
  std::vector<ArrangerObjectUuidReference>           object_refs_;
};

TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  DeleteObjectsRemovesTheSelectedObjectsAsOneUndoStep)
{
  auto * marker = add_custom_marker ();
  auto [clip, note] = add_track_with_clip_and_note ();
  ObjectSelection selection{ reference_of (*note), reference_of (*marker) };
  selection.select (*note);
  selection.select (*marker);

  EXPECT_TRUE (operator_->deleteObjects (&selection.selection));

  EXPECT_FALSE (
    marker_track ()->ArrangerObjectOwner<Marker>::contains_object (
      marker->get_uuid ()));
  EXPECT_FALSE (
    clip->ArrangerObjectOwner<MidiNote>::contains_object (note->get_uuid ()));
  EXPECT_EQ (undo_stack_->count (), 1);

  undo_stack_->undo ();
  EXPECT_TRUE (
    marker_track ()->ArrangerObjectOwner<Marker>::contains_object (
      marker->get_uuid ()));
  EXPECT_TRUE (
    clip->ArrangerObjectOwner<MidiNote>::contains_object (note->get_uuid ()));
}

TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  DeleteObjectsRefusesTheStartMarkerAndSaysWhy)
{
  Marker * start = start_marker ();
  ASSERT_NE (start, nullptr);
  ObjectSelection selection{ reference_of (*start) };
  selection.select (*start);
  QSignalSpy refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  EXPECT_FALSE (operator_->deleteObjects (&selection.selection));

  EXPECT_EQ (refused.count (), 1);
  EXPECT_TRUE (
    marker_track ()->ArrangerObjectOwner<Marker>::contains_object (
      start->get_uuid ()));
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  DeleteObjectsWithoutASelectionReturnsFalse)
{
  EXPECT_FALSE (operator_->deleteObjects (nullptr));
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  DeleteObjectRemovesTheObjectItIsGiven)
{
  auto [clip, note] = add_track_with_clip_and_note ();

  EXPECT_TRUE (operator_->deleteObject (note));

  EXPECT_FALSE (
    clip->ArrangerObjectOwner<MidiNote>::contains_object (note->get_uuid ()));
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_FALSE (operator_->deleteObject (nullptr));
}

// The eraser tool opens one undo macro and calls deleteObject() for each
// object it erases
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  DeleteObjectCallsInsideOneMacroAreOneUndoStep)
{
  auto * marker = add_custom_marker ();
  auto [clip, note] = add_track_with_clip_and_note ();

  undo_stack_->beginMacro (QString ("Erase Objects"));
  EXPECT_TRUE (operator_->deleteObject (note));
  EXPECT_TRUE (operator_->deleteObject (marker));
  undo_stack_->endMacro ();

  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QString ("Erase Objects"));
  EXPECT_FALSE (
    clip->ArrangerObjectOwner<MidiNote>::contains_object (note->get_uuid ()));
  EXPECT_FALSE (
    marker_track ()->ArrangerObjectOwner<Marker>::contains_object (
      marker->get_uuid ()));

  undo_stack_->undo ();
  EXPECT_TRUE (
    clip->ArrangerObjectOwner<MidiNote>::contains_object (note->get_uuid ()));
  EXPECT_TRUE (
    marker_track ()->ArrangerObjectOwner<Marker>::contains_object (
      marker->get_uuid ()));
}

// A selection that holds the start marker is refused as a whole: the
// removable objects of the selection stay
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  DeleteObjectsRefusesASelectionThatHoldsTheStartMarker)
{
  auto * marker = add_custom_marker ();
  auto [clip, note] = add_track_with_clip_and_note ();
  Marker * start = start_marker ();
  ASSERT_NE (start, nullptr);
  ObjectSelection selection{
    reference_of (*marker), reference_of (*note), reference_of (*start)
  };
  selection.select (*marker);
  selection.select (*note);
  selection.select (*start);
  QSignalSpy refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  EXPECT_FALSE (operator_->deleteObjects (&selection.selection));

  EXPECT_EQ (refused.count (), 1);
  EXPECT_TRUE (
    marker_track ()->ArrangerObjectOwner<Marker>::contains_object (
      marker->get_uuid ()));
  EXPECT_TRUE (
    clip->ArrangerObjectOwner<MidiNote>::contains_object (note->get_uuid ()));
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Inside one open macro the refusal is emitted once, and each later
// macro reports its first refusal again
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  DeleteObjectEmitsOneRefusalPerOpenMacro)
{
  auto [clip, note] = add_track_with_clip_and_note ();
  Marker * start = start_marker ();
  ASSERT_NE (start, nullptr);
  QSignalSpy refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  // A macro that receives no command
  undo_stack_->beginMacro (QString ("Erase Objects"));
  EXPECT_FALSE (operator_->deleteObject (start));
  EXPECT_FALSE (operator_->deleteObject (start));
  undo_stack_->endMacro ();
  EXPECT_EQ (refused.count (), 1);

  // A macro that receives a command
  undo_stack_->beginMacro (QString ("Erase Objects"));
  EXPECT_TRUE (operator_->deleteObject (note));
  EXPECT_FALSE (operator_->deleteObject (start));
  EXPECT_FALSE (operator_->deleteObject (start));
  undo_stack_->endMacro ();
  EXPECT_EQ (refused.count (), 2);
  EXPECT_EQ (undo_stack_->count (), 1);

  EXPECT_EQ (
    refused.at (0).at (0).toString (),
    QString ("the start marker of the song cannot be removed"));
  EXPECT_TRUE (
    marker_track ()->ArrangerObjectOwner<Marker>::contains_object (
      start->get_uuid ()));
}

// Outside a macro every refused call is reported
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  DeleteObjectOutsideAMacroEmitsEachRefusal)
{
  Marker * start = start_marker ();
  ASSERT_NE (start, nullptr);
  QSignalSpy refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  EXPECT_FALSE (operator_->deleteObject (start));
  EXPECT_FALSE (operator_->deleteObject (start));

  EXPECT_EQ (refused.count (), 2);
  EXPECT_EQ (undo_stack_->count (), 0);
}

// The move methods hand the selection to arranger.move,
// note.transpose and automation.shift_values. A refusal returns false,
// pushes nothing and emits no refusal.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  MoveByTicksMovesTheSelectedObjectsAsOneUndoStep)
{
  auto * marker = add_custom_marker ();
  auto [clip, note] = add_track_with_clip_and_note ();
  marker->position ()->setTicks (480.0);
  note->position ()->setTicks (480.0);
  ObjectSelection selection{ reference_of (*note), reference_of (*marker) };
  selection.select (*note);
  selection.select (*marker);
  QSignalSpy refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  EXPECT_TRUE (operator_->moveByTicks (&selection.selection, 100.0));

  EXPECT_DOUBLE_EQ (marker->position ()->ticks (), 580.0);
  EXPECT_DOUBLE_EQ (note->position ()->ticks (), 580.0);
  EXPECT_EQ (undo_stack_->count (), 1);

  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (marker->position ()->ticks (), 480.0);
  EXPECT_DOUBLE_EQ (note->position ()->ticks (), 480.0);

  // A move before the start of the timeline is refused
  EXPECT_FALSE (operator_->moveByTicks (&selection.selection, -1000.0));
  EXPECT_EQ (refused.count (), 0);
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_DOUBLE_EQ (marker->position ()->ticks (), 480.0);
}

TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  MoveNotesByPitchTransposesTheSelectedNotes)
{
  auto [clip, note] = add_track_with_clip_and_note ();
  ObjectSelection selection{ reference_of (*note) };
  selection.select (*note);
  const int pitch = note->pitch ();

  EXPECT_TRUE (operator_->moveNotesByPitch (&selection.selection, 5));

  EXPECT_EQ (note->pitch (), pitch + 5);
  EXPECT_EQ (undo_stack_->count (), 1);

  undo_stack_->undo ();
  EXPECT_EQ (note->pitch (), pitch);
}

TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  MoveAutomationPointsByDeltaShiftsTheSelectedValues)
{
  auto *          point = add_automation_point ();
  ObjectSelection selection{ reference_of (*point) };
  selection.select (*point);
  const int count = undo_stack_->count ();

  EXPECT_TRUE (
    operator_->moveAutomationPointsByDelta (&selection.selection, 0.2));

  EXPECT_FLOAT_EQ (point->value (), 0.7f);
  EXPECT_EQ (undo_stack_->count (), count + 1);

  undo_stack_->undo ();
  EXPECT_FLOAT_EQ (point->value (), 0.5f);
}

// The two vertical methods refuse a selection that holds an object of
// another kind and push nothing
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  VerticalMovesRefuseASelectionOfAnotherObjectKind)
{
  auto [clip, note] = add_track_with_clip_and_note ();
  const int pitch = note->pitch ();
  const int count = undo_stack_->count ();

  ObjectSelection clips{ reference_of (*clip) };
  clips.select (*clip);
  EXPECT_FALSE (operator_->moveNotesByPitch (&clips.selection, 5));
  EXPECT_EQ (note->pitch (), pitch);

  ObjectSelection notes{ reference_of (*note) };
  notes.select (*note);
  EXPECT_FALSE (operator_->moveAutomationPointsByDelta (&notes.selection, 0.1));

  EXPECT_EQ (undo_stack_->count (), count);
}

// resizeObjects hands the selection to arranger.resize,
// clip.resize_loop and clip.resize_fade. The delta is the distance the
// edge moves; a fade gets longer when the delta is positive. Each
// resize is one undo step.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  ResizeObjectsResizesTheSelectedObjectsAsOneUndoStep)
{
  auto [clip, note] = add_track_with_clip_and_note ();
  clip->length ()->setTicks (1920.0);
  note->position ()->setTicks (960.0);
  note->length ()->setTicks (960.0);
  auto * audio_clip = add_audio_clip ();
  audio_clip->fadeRange ()->fadeOutLength ()->setTicks (300.0);
  const int count = undo_stack_->count ();

  // The bounds of the note, at the end edge and then at the start edge
  ObjectSelection notes{ reference_of (*note) };
  notes.select (*note);
  EXPECT_TRUE (operator_->resizeObjects (
    &notes.selection, commands::ResizeType::Bounds,
    commands::ResizeDirection::FromEnd, 500.0));
  EXPECT_DOUBLE_EQ (note->position ()->ticks (), 960.0);
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 1460.0);
  EXPECT_TRUE (operator_->resizeObjects (
    &notes.selection, commands::ResizeType::Bounds,
    commands::ResizeDirection::FromStart, -200.0));
  EXPECT_DOUBLE_EQ (note->position ()->ticks (), 760.0);
  // The second resize starts from the length the first one left
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 1660.0);

  // The bounds of the clip while its loop points stay
  ASSERT_FALSE (clip->looped ());
  ObjectSelection clips{ reference_of (*clip) };
  clips.select (*clip);
  EXPECT_TRUE (operator_->resizeObjects (
    &clips.selection, commands::ResizeType::LoopPoints,
    commands::ResizeDirection::FromEnd, 100.0));
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 2020.0);
  EXPECT_DOUBLE_EQ (clip->loopEndPosition ()->ticks (), 1920.0);
  EXPECT_TRUE (clip->looped ());

  // The fade-out of the audio clip
  ObjectSelection audio_clips{ reference_of (*audio_clip) };
  audio_clips.select (*audio_clip);
  EXPECT_TRUE (operator_->resizeObjects (
    &audio_clips.selection, commands::ResizeType::Fades,
    commands::ResizeDirection::FromEnd, 50.0));
  EXPECT_DOUBLE_EQ (audio_clip->fadeRange ()->fadeOutLength ()->ticks (), 350.0);

  // The four resizes are four undo steps
  EXPECT_EQ (undo_stack_->count (), count + 4);
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (audio_clip->fadeRange ()->fadeOutLength ()->ticks (), 300.0);
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 1920.0);
  EXPECT_FALSE (clip->looped ());
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (note->position ()->ticks (), 960.0);
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 1460.0);
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 960.0);
}

// A selection that holds an object the operation cannot take makes
// resizeObjects return false, push nothing and emit no refusal. So
// does a resize that the operation refuses.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  ResizeObjectsRefuseASelectionTheOperationCannotTake)
{
  auto [clip, note] = add_track_with_clip_and_note ();
  auto * marker = add_custom_marker ();
  note->length ()->setTicks (960.0);
  QSignalSpy refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  // A note has no loop points
  ObjectSelection notes{ reference_of (*note) };
  notes.select (*note);
  EXPECT_FALSE (operator_->resizeObjects (
    &notes.selection, commands::ResizeType::LoopPoints,
    commands::ResizeDirection::FromEnd, 100.0));
  // A MIDI clip has no fades
  ObjectSelection clips{ reference_of (*clip) };
  clips.select (*clip);
  EXPECT_FALSE (operator_->resizeObjects (
    &clips.selection, commands::ResizeType::Fades,
    commands::ResizeDirection::FromEnd, 50.0));
  // A marker has no length
  ObjectSelection markers{ reference_of (*marker) };
  markers.select (*marker);
  EXPECT_FALSE (operator_->resizeObjects (
    &markers.selection, commands::ResizeType::Bounds,
    commands::ResizeDirection::FromEnd, 100.0));
  // More ticks than the note lasts
  EXPECT_FALSE (operator_->resizeObjects (
    &notes.selection, commands::ResizeType::Bounds,
    commands::ResizeDirection::FromEnd, -2000.0));

  EXPECT_EQ (refused.count (), 0);
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 960.0);
}

// Without a selection resizeObjects returns false. A delta of zero
// needs no selection.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  ResizeObjectsWithoutASelectionReturnsFalse)
{
  EXPECT_FALSE (operator_->resizeObjects (
    nullptr, commands::ResizeType::Bounds, commands::ResizeDirection::FromEnd,
    100.0));
  EXPECT_EQ (undo_stack_->count (), 0);

  EXPECT_TRUE (operator_->resizeObjects (
    nullptr, commands::ResizeType::Bounds, commands::ResizeDirection::FromEnd,
    0.0));
  EXPECT_EQ (undo_stack_->count (), 0);
}

// cutObjectsAt filters the selection to objects that span the cut
// position and splits them through arranger.split.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  CutObjectsAtSplitsSpanningSelectionAndSkipsNonSpanning)
{
  auto [clip, note] = add_track_with_clip_and_note ();
  clip->position ()->setTicks (0.0);
  clip->length ()->setTicks (4000.0);
  auto * marker = add_custom_marker ();
  marker->position ()->setTicks (2000.0);
  auto * lane =
    project_->tracklist ()
      ->collection ()
      ->tracks ()
      .back ()
      .get ()
      ->lanes ()
      ->getFirstLane ();
  const int  count = undo_stack_->count ();
  QSignalSpy refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  ObjectSelection mixed{ reference_of (*clip), reference_of (*marker) };
  mixed.select (*clip);
  mixed.select (*marker);

  // Boundary, empty selection and negative ticks return false with no signal.
  EXPECT_FALSE (operator_->cutObjectsAt (nullptr, 2000.0));
  EXPECT_FALSE (operator_->cutObjectsAt (&mixed.selection, 0.0));
  EXPECT_FALSE (operator_->cutObjectsAt (&mixed.selection, 4000.0));
  EXPECT_FALSE (operator_->cutObjectsAt (&mixed.selection, -10.0));
  EXPECT_EQ (undo_stack_->count (), count);
  EXPECT_EQ (refused.size (), 0);

  // Inside the clip's span: splits the clip and skips the marker.
  EXPECT_TRUE (operator_->cutObjectsAt (&mixed.selection, 2000.0));
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (
    lane->ArrangerObjectOwner<MidiClip>::get_children_view ().size (), 2u);
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 2000.0);
  EXPECT_EQ (refused.size (), 0);

  // An unowned clip spans the position, so the operation refuses it and the
  // operator emits operationRefused.
  auto orphan_ref = utils::create_object<MidiClip> (
    project_->get_registry (), *project_->getTempoMap (),
    project_->get_registry ());
  auto * orphan = orphan_ref.get_object_as<MidiClip> ();
  orphan->position ()->setTicks (0.0);
  orphan->length ()->setTicks (4000.0);
  ObjectSelection orphan_selection{ orphan_ref };
  orphan_selection.select (*orphan);
  EXPECT_FALSE (operator_->cutObjectsAt (&orphan_selection.selection, 2000.0));
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (refused.size (), 1);
}

// cutAllObjectsAt splits timeline clips through arranger.split_timeline
// when clip is null, and splits clip children through clip.split_contents
// when clip is given.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  CutAllObjectsAtSplitsTimelineClipsAndClipContents)
{
  auto [midi_clip, note] = add_track_with_clip_and_note ();
  midi_clip->position ()->setTicks (1000.0);
  midi_clip->length ()->setTicks (4000.0);
  note->position ()->setTicks (500.0);
  note->length ()->setTicks (1000.0);
  auto * midi_lane =
    project_->tracklist ()
      ->collection ()
      ->tracks ()
      .back ()
      .get ()
      ->lanes ()
      ->getFirstLane ();
  auto * audio_clip = add_audio_clip ();
  audio_clip->position ()->setTicks (0.0);
  audio_clip->length ()->setTicks (4000.0);
  auto * audio_lane =
    project_->tracklist ()
      ->collection ()
      ->tracks ()
      .back ()
      .get ()
      ->lanes ()
      ->getFirstLane ();
  auto * chord_track = project_->tracklist ()->singletonTracks ()->chordTrack ();
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        operations::clip_add_chord_operation (), chord_track,
        dsp::TimelineTick{ units::ticks (1000.0) }, units::ticks (4000.0),
        std::nullopt)
      .applied ());
  auto * chord_clip =
    chord_track->ArrangerObjectOwner<ChordClip>::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        operations::chord_add_operation (), chord_clip,
        dsp::ContentTick{ units::ticks (500.0) }, dsp::MusicalNote::C,
        dsp::ChordType::Major, dsp::ChordAccent::None, std::nullopt, 0)
      .applied ());
  const int  count = undo_stack_->count ();
  QSignalSpy refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  // Audio clips have no splittable children.
  EXPECT_FALSE (operator_->cutAllObjectsAt (2000.0, audio_clip));
  // Timeline tick 500 is before midi_clip's start (1000).
  EXPECT_FALSE (operator_->cutAllObjectsAt (500.0, midi_clip));
  EXPECT_EQ (undo_stack_->count (), count);
  EXPECT_EQ (refused.size (), 0);

  // Editor context: timeline tick 2000 maps to content tick 1000 inside
  // midi_clip and chord_clip.
  EXPECT_TRUE (operator_->cutAllObjectsAt (2000.0, midi_clip));
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (
    midi_clip->ArrangerObjectOwner<MidiNote>::get_children_view ().size (), 2u);
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 500.0);

  EXPECT_TRUE (operator_->cutAllObjectsAt (2000.0, chord_clip));
  EXPECT_EQ (undo_stack_->count (), count + 2);
  EXPECT_EQ (
    chord_clip->ArrangerObjectOwner<ChordObject>::get_children_view ().size (),
    2u);

  // Timeline context: splits all three spanning clips in one undo step.
  EXPECT_TRUE (operator_->cutAllObjectsAt (3000.0, nullptr));
  EXPECT_EQ (undo_stack_->count (), count + 3);
  EXPECT_EQ (
    midi_lane->ArrangerObjectOwner<MidiClip>::get_children_view ().size (), 2u);
  EXPECT_EQ (
    audio_lane->ArrangerObjectOwner<AudioClip>::get_children_view ().size (),
    2u);
  EXPECT_EQ (
    chord_track->ArrangerObjectOwner<ChordClip>::get_children_view ().size (),
    2u);
  EXPECT_EQ (refused.size (), 0);
}

// duplicateObjects duplicates the selected objects with automatic placement
// and returns the new objects' UUIDs; refusals emit operationRefused.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  DuplicateObjectsReturnsNewObjectIds)
{
  auto [clip, note] = add_track_with_clip_and_note ();
  note->position ()->setTicks (1000.0);
  note->length ()->setTicks (4000.0);
  const int  count = undo_stack_->count ();
  QSignalSpy refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  ObjectSelection notes{ reference_of (*note) };
  // Empty and null selections return empty silently.
  EXPECT_TRUE (operator_->duplicateObjects (nullptr).isEmpty ());
  EXPECT_TRUE (operator_->duplicateObjects (&notes.selection).isEmpty ());
  EXPECT_EQ (undo_stack_->count (), count);
  EXPECT_EQ (refused.size (), 0);

  notes.select (*note);
  const auto new_ids = operator_->duplicateObjects (&notes.selection);
  ASSERT_EQ (new_ids.size (), 1);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (refused.size (), 0);
  const auto children =
    clip->ArrangerObjectOwner<MidiNote>::get_children_view ();
  ASSERT_EQ (children.size (), 2u);
  const auto dup_uuid = structure::arrangement::ArrangerObjectUuid (
    QUuid::fromString (new_ids.front ().toString ()));
  const auto * dup = [&] () -> const MidiNote * {
    for (const auto * candidate : children)
      {
        if (candidate->get_uuid () == dup_uuid)
          return candidate;
      }
    return nullptr;
  }();
  ASSERT_NE (dup, nullptr);
  EXPECT_DOUBLE_EQ (dup->position ()->ticks (), 5000.0);

  // Refusal on the song start marker emits operationRefused.
  auto * start = start_marker ();
  ASSERT_NE (start, nullptr);
  ObjectSelection start_sel{ reference_of (*start) };
  start_sel.select (*start);
  EXPECT_TRUE (operator_->duplicateObjects (&start_sel.selection).isEmpty ());
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (refused.size (), 1);
}

// cloneObjects clones the selected objects in place and nests inside an open
// undo macro; refusals emit operationRefused.
TEST_F (ArrangerObjectSelectionOperatorShellTest, CloneObjectsClonesInPlace)
{
  auto [clip, note] = add_track_with_clip_and_note ();
  auto * marker = add_custom_marker ();
  marker->position ()->setTicks (1200.0);
  note->position ()->setTicks (500.0);
  const auto markers_before =
    marker_track ()->ArrangerObjectOwner<Marker>::get_children_view ().size ();
  const int  count = undo_stack_->count ();
  QSignalSpy refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  ObjectSelection mixed{ reference_of (*marker), reference_of (*note) };
  EXPECT_FALSE (operator_->cloneObjects (nullptr));
  EXPECT_FALSE (operator_->cloneObjects (&mixed.selection));
  EXPECT_EQ (undo_stack_->count (), count);
  EXPECT_EQ (refused.size (), 0);

  mixed.select (*marker);
  mixed.select (*note);
  undo_stack_->beginMacro (QStringLiteral ("Copy Objects"));
  EXPECT_TRUE (operator_->cloneObjects (&mixed.selection));
  undo_stack_->endMacro ();
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (refused.size (), 0);
  EXPECT_EQ (
    clip->ArrangerObjectOwner<MidiNote>::get_children_view ().size (), 2u);
  EXPECT_EQ (
    marker_track ()->ArrangerObjectOwner<Marker>::get_children_view ().size (),
    markers_before + 1);

  // Refusal on the song start marker emits operationRefused.
  auto * start = start_marker ();
  ASSERT_NE (start, nullptr);
  ObjectSelection start_sel{ reference_of (*start) };
  start_sel.select (*start);
  EXPECT_FALSE (operator_->cloneObjects (&start_sel.selection));
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (refused.size (), 1);
}

// copyObjects skips non-copyable items in the selection, updates
// canPasteObjects, and emits operationRefused when copy is refused.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  CopyObjectsSkipsNonCopyableAndUpdatesCanPaste)
{
  auto [clip, note] = add_track_with_clip_and_note ();
  auto * marker = add_custom_marker ();
  auto * start = start_marker ();
  ASSERT_NE (start, nullptr);
  QSignalSpy refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);
  QSignalSpy can_paste_changed (
    operator_.get (), &ArrangerObjectSelectionOperator::canPasteObjectsChanged);

  EXPECT_FALSE (operator_->canPasteObjects ());
  EXPECT_FALSE (operator_->copyObjects (nullptr));
  EXPECT_EQ (refused.size (), 0);

  // Start marker is skipped; custom marker is copied.
  ObjectSelection markers{ reference_of (*start), reference_of (*marker) };
  markers.select (*start);
  markers.select (*marker);
  EXPECT_TRUE (operator_->copyObjects (&markers.selection));
  EXPECT_TRUE (operator_->canPasteObjects ());
  EXPECT_EQ (can_paste_changed.size (), 1);
  EXPECT_EQ (refused.size (), 0);
  ASSERT_TRUE (clipboard_.payload ().has_value ());
  ASSERT_EQ (clipboard_.payload ()->roots ().size (), 1u);
  EXPECT_EQ (
    clipboard_.payload ()->roots ().front (),
    type_safe::get (marker->get_uuid ()));

  // Mixed timeline and clip-content selection refuses with operationRefused.
  ObjectSelection mixed{ reference_of (*marker), reference_of (*note) };
  mixed.select (*marker);
  mixed.select (*note);
  EXPECT_FALSE (operator_->copyObjects (&mixed.selection));
  EXPECT_EQ (refused.size (), 1);
}

// cutObjects copies and deletes the selection in one undo step, and emits
// operationRefused without touching the clipboard when refused.
TEST_F (ArrangerObjectSelectionOperatorShellTest, CutObjectsCopiesAndDeletes)
{
  auto * marker = add_custom_marker ();
  auto * start = start_marker ();
  ASSERT_NE (start, nullptr);
  const int  count = undo_stack_->count ();
  QSignalSpy refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  ObjectSelection start_sel{ reference_of (*start) };
  start_sel.select (*start);
  EXPECT_FALSE (operator_->cutObjects (&start_sel.selection));
  EXPECT_FALSE (clipboard_.payload ().has_value ());
  EXPECT_EQ (undo_stack_->count (), count);
  EXPECT_EQ (refused.size (), 1);

  ObjectSelection marker_sel{ reference_of (*marker) };
  marker_sel.select (*marker);
  EXPECT_TRUE (operator_->cutObjects (&marker_sel.selection));
  EXPECT_TRUE (clipboard_.payload ().has_value ());
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_FALSE (
    marker_track ()->ArrangerObjectOwner<Marker>::contains_object (
      marker->get_uuid ()));
}

// pasteObjectsOnTimeline and pasteObjectsIntoClip attach pasted objects, treat
// an empty clipboard as a silent no-op, emit operationRefused on refusal, and
// emit pasteContentModified when cross-project audio is dropped.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  PasteObjectsOnTimelineAndIntoClipAttachAndReportModifications)
{
  auto [clip, note] = add_track_with_clip_and_note ();
  auto * marker = add_custom_marker ();
  marker->position ()->setTicks (0.0);
  note->position ()->setTicks (1000.0);
  note->length ()->setTicks (480.0);
  QSignalSpy refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);
  QSignalSpy modified (
    operator_.get (), &ArrangerObjectSelectionOperator::pasteContentModified);

  // Empty clipboard is a silent no-op for both paste entry points.
  EXPECT_TRUE (operator_->pasteObjectsOnTimeline (nullptr, 3840.0).isEmpty ());
  EXPECT_TRUE (operator_->pasteObjectsIntoClip (clip, 0.0).isEmpty ());
  EXPECT_EQ (refused.size (), 0);

  // Paste marker on the timeline.
  ObjectSelection marker_sel{ reference_of (*marker) };
  marker_sel.select (*marker);
  ASSERT_TRUE (operator_->copyObjects (&marker_sel.selection));
  const auto pasted_timeline =
    operator_->pasteObjectsOnTimeline (nullptr, 3840.0);
  ASSERT_EQ (pasted_timeline.size (), 1);
  EXPECT_EQ (refused.size (), 0);
  EXPECT_EQ (modified.size (), 0);

  // Paste MIDI note into the clip.
  ObjectSelection note_sel{ reference_of (*note) };
  note_sel.select (*note);
  ASSERT_TRUE (operator_->copyObjects (&note_sel.selection));
  const auto pasted_clip = operator_->pasteObjectsIntoClip (clip, 240.0);
  ASSERT_EQ (pasted_clip.size (), 1);
  EXPECT_EQ (
    clip->ArrangerObjectOwner<MidiNote>::get_children_view ().size (), 2u);

  // Pasting a MIDI note onto the timeline is refused and emits
  // operationRefused.
  EXPECT_TRUE (operator_->pasteObjectsOnTimeline (nullptr, 3840.0).isEmpty ());
  EXPECT_EQ (refused.size (), 1);

  // Cross-project paste with an unresolvable audio clip drops the audio item,
  // pastes the marker, and emits pasteContentModified.
  auto *          audio_clip = add_audio_clip ();
  ObjectSelection mixed_timeline{
    reference_of (*marker), reference_of (*audio_clip)
  };
  mixed_timeline.select (*marker);
  mixed_timeline.select (*audio_clip);
  ASSERT_TRUE (operator_->copyObjects (&mixed_timeline.selection));
  auto other_project = create_minimal_project ();
  other_project->add_default_tracks ();
  undo::UndoStack       other_undo ([] (auto action, bool) { action (); });
  utils::ObjectRegistry other_app_reg;
  utils::CompositeObjectRegistry other_comp (
    other_project->get_registry (), other_app_reg);
  operations::OperationEnvironment other_env (
    other_comp, other_project->get_registry (), other_undo,
    *other_project->tracklist ()->collection (), *other_project->track_factory_,
    *other_project->tracklist ()->trackRouting (),
    *other_project->tracklist ()->channelSendRouting (),
    *other_project->tracklist ()->singletonTracks (),
    *other_project->port_connections_manager_,
    *other_project->arrangerObjectFactory (),
    *other_project->tempoObjectManager (), *other_project->getTempoMap (),
    *other_project->clipLauncher ()->scenes (), other_project->getTransport (),
    operations::SessionHooks{},
    operations::ClipboardSupport (
      clipboard_, other_project->projectRegistry (), [&other_project] () {
        return other_project->project_id ().toString (QUuid::WithoutBraces);
      }));
  operations::OperationDispatcher other_dispatcher (
    operation_registry_, other_env);
  ArrangerObjectSelectionOperator other_op (
    other_undo, other_dispatcher,
    [] (ArrangerObject *) -> Track * { return nullptr; }, clipboard_);
  QSignalSpy other_modified (
    &other_op, &ArrangerObjectSelectionOperator::pasteContentModified);
  const auto cross_pasted = other_op.pasteObjectsOnTimeline (nullptr, 3840.0);
  ASSERT_EQ (cross_pasted.size (), 1);
  ASSERT_EQ (other_modified.size (), 1);
  EXPECT_TRUE (other_modified.takeFirst ().at (0).toString ().contains (
    QStringLiteral ("1 audio clip was skipped")));
}

// toggleMute delegates to arranger.mute / arranger.unmute, filters to
// muteable objects, and toggles to the opposite of the first muteable object.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  ToggleMuteTogglesMuteableSelectionAndSkipsNonMuteable)
{
  auto [clip, note] = add_track_with_clip_and_note ();
  auto *    marker = add_custom_marker ();
  const int undo_before = undo_stack_->count ();

  // Empty and marker-only selections are no-ops returning false.
  ObjectSelection marker_only{ reference_of (*marker) };
  EXPECT_FALSE (operator_->toggleMute (&marker_only.selection));
  marker_only.select (*marker);
  EXPECT_FALSE (operator_->toggleMute (&marker_only.selection));
  EXPECT_EQ (undo_stack_->count (), undo_before);

  // Mixed selection skips the marker and mutes the clip and note together.
  ObjectSelection mixed{
    reference_of (*marker), reference_of (*clip), reference_of (*note)
  };
  mixed.select (*marker);
  mixed.select (*clip);
  mixed.select (*note);
  EXPECT_TRUE (operator_->toggleMute (&mixed.selection));
  EXPECT_TRUE (clip->mute ()->muted ());
  EXPECT_TRUE (note->mute ()->muted ());
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);

  undo_stack_->undo ();
  EXPECT_FALSE (clip->mute ()->muted ());
  EXPECT_FALSE (note->mute ()->muted ());
  undo_stack_->redo ();
  EXPECT_TRUE (clip->mute ()->muted ());
  EXPECT_TRUE (note->mute ()->muted ());

  // Toggling again unmutes both.
  EXPECT_TRUE (operator_->toggleMute (&mixed.selection));
  EXPECT_FALSE (clip->mute ()->muted ());
  EXPECT_FALSE (note->mute ()->muted ());
}

// setColor and unsetColor delegate to clip.set_color / clip.unset_color,
// skip non-clips, reject invalid colors, and skip no-ops.
TEST_F (ArrangerObjectSelectionOperatorShellTest, SetAndUnsetColorOnSelectedClips)
{
  auto *    audio_clip = add_audio_clip ();
  auto *    marker = add_custom_marker ();
  const int undo_before = undo_stack_->count ();

  ObjectSelection marker_only{ reference_of (*marker) };
  marker_only.select (*marker);
  EXPECT_FALSE (
    operator_->setColor (&marker_only.selection, QColor ("#00FF00")));
  EXPECT_FALSE (operator_->unsetColor (&marker_only.selection));

  ObjectSelection mixed{ reference_of (*marker), reference_of (*audio_clip) };
  mixed.select (*marker);
  mixed.select (*audio_clip);
  EXPECT_FALSE (operator_->setColor (&mixed.selection, QColor ()));
  EXPECT_EQ (undo_stack_->count (), undo_before);

  EXPECT_TRUE (operator_->setColor (&mixed.selection, QColor ("#00FF00")));
  EXPECT_TRUE (audio_clip->color ()->useColor ());
  EXPECT_EQ (audio_clip->color ()->color (), QColor ("#00FF00"));
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);

  // Repeating the same color pushes no extra undo command.
  EXPECT_TRUE (operator_->setColor (&mixed.selection, QColor ("#00FF00")));
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);

  EXPECT_TRUE (operator_->unsetColor (&mixed.selection));
  EXPECT_FALSE (audio_clip->color ()->useColor ());
  EXPECT_EQ (undo_stack_->count (), undo_before + 2);

  // Unsetting when already unset pushes no extra undo command.
  EXPECT_TRUE (operator_->unsetColor (&mixed.selection));
  EXPECT_EQ (undo_stack_->count (), undo_before + 2);

  undo_stack_->undo ();
  EXPECT_TRUE (audio_clip->color ()->useColor ());
  EXPECT_EQ (audio_clip->color ()->color (), QColor ("#00FF00"));
}

// setTimebaseOverride and clearTimebaseOverride delegate to clip.set_timebase
// and clip.clear_timebase, skipping non-clips.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  SetAndClearTimebaseOverrideOnSelectedClips)
{
  auto *    audio_clip = add_audio_clip ();
  auto *    marker = add_custom_marker ();
  const int undo_before = undo_stack_->count ();

  ObjectSelection marker_only{ reference_of (*marker) };
  marker_only.select (*marker);
  EXPECT_FALSE (operator_->setTimebaseOverride (
    &marker_only.selection, dsp::Timebase::Absolute));
  EXPECT_FALSE (operator_->clearTimebaseOverride (&marker_only.selection));
  EXPECT_EQ (undo_stack_->count (), undo_before);

  ObjectSelection mixed{ reference_of (*marker), reference_of (*audio_clip) };
  mixed.select (*marker);
  mixed.select (*audio_clip);
  EXPECT_TRUE (
    operator_->setTimebaseOverride (&mixed.selection, dsp::Timebase::Absolute));
  EXPECT_EQ (
    audio_clip->timebaseProvider ()->overrideValue (), dsp::Timebase::Absolute);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);

  EXPECT_TRUE (operator_->clearTimebaseOverride (&mixed.selection));
  EXPECT_FALSE (audio_clip->timebaseProvider ()->hasOverride ());
  EXPECT_EQ (undo_stack_->count (), undo_before + 2);

  undo_stack_->undo ();
  EXPECT_EQ (
    audio_clip->timebaseProvider ()->overrideValue (), dsp::Timebase::Absolute);
  undo_stack_->redo ();
  EXPECT_FALSE (audio_clip->timebaseProvider ()->hasOverride ());
}

// setStretchAlgorithm delegates to clip.set_timestretch_mode, skips non-audio
// clips, and refuses Repitch.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  SetStretchAlgorithmOnSelectedAudioClips)
{
  auto *    audio_clip = add_audio_clip ();
  auto *    marker = add_custom_marker ();
  const int undo_before = undo_stack_->count ();

  ObjectSelection marker_only{ reference_of (*marker) };
  marker_only.select (*marker);
  EXPECT_FALSE (operator_->setStretchAlgorithm (
    &marker_only.selection, dsp::StretchOptions::Algorithm::Beats));
  EXPECT_EQ (undo_stack_->count (), undo_before);

  ObjectSelection mixed{ reference_of (*marker), reference_of (*audio_clip) };
  mixed.select (*marker);
  mixed.select (*audio_clip);
  EXPECT_TRUE (operator_->setStretchAlgorithm (
    &mixed.selection, dsp::StretchOptions::Algorithm::Beats));
  EXPECT_EQ (
    audio_clip->stretchAlgorithm (), dsp::StretchOptions::Algorithm::Beats);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);

  EXPECT_FALSE (operator_->setStretchAlgorithm (
    &mixed.selection, dsp::StretchOptions::Algorithm::Repitch));
  EXPECT_EQ (
    audio_clip->stretchAlgorithm (), dsp::StretchOptions::Algorithm::Beats);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);

  undo_stack_->undo ();
  EXPECT_EQ (
    audio_clip->stretchAlgorithm (), dsp::StretchOptions::Algorithm::Polyphonic);
  undo_stack_->redo ();
  EXPECT_EQ (
    audio_clip->stretchAlgorithm (), dsp::StretchOptions::Algorithm::Beats);
}

// changeVelocities delegates to note.shift_velocities, clamps large drag
// deltas and individual note velocities to [0, 127], and skips non-notes.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  ChangeVelocitiesShiftsSelectedNotesAndClamps)
{
  auto [clip, note1] = add_track_with_clip_and_note ();
  object_refs_.push_back (
    utils::create_object<MidiNote> (
      project_->get_registry (), *project_->getTempoMap ()));
  auto * note2 = object_refs_.back ().get_object_as<MidiNote> ();
  clip->ArrangerObjectOwner<MidiNote>::add_object (object_refs_.back ());
  auto * marker = add_custom_marker ();
  note1->setVelocity (120);
  note2->setVelocity (50);
  const int undo_before = undo_stack_->count ();

  EXPECT_FALSE (operator_->changeVelocities (nullptr, 10));
  EXPECT_TRUE (operator_->changeVelocities (nullptr, 0));

  ObjectSelection marker_only{ reference_of (*marker) };
  marker_only.select (*marker);
  EXPECT_FALSE (operator_->changeVelocities (&marker_only.selection, 10));
  EXPECT_EQ (undo_stack_->count (), undo_before);

  ObjectSelection mixed{
    reference_of (*marker), reference_of (*note1), reference_of (*note2)
  };
  mixed.select (*marker);
  mixed.select (*note1);
  mixed.select (*note2);
  EXPECT_TRUE (operator_->changeVelocities (&mixed.selection, 20));
  EXPECT_EQ (note1->velocity (), 127);
  EXPECT_EQ (note2->velocity (), 70);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);

  // Drag deltas outside [-127, 127] clamp to the bounds.
  EXPECT_TRUE (operator_->changeVelocities (&mixed.selection, -300));
  EXPECT_EQ (note1->velocity (), 0);
  EXPECT_EQ (note2->velocity (), 0);
  EXPECT_EQ (undo_stack_->count (), undo_before + 2);

  // Already at 0: pushing further down is a no-op with no undo step.
  EXPECT_TRUE (operator_->changeVelocities (&mixed.selection, -10));
  EXPECT_EQ (undo_stack_->count (), undo_before + 2);

  undo_stack_->undo ();
  EXPECT_EQ (note1->velocity (), 127);
  EXPECT_EQ (note2->velocity (), 70);
  undo_stack_->undo ();
  EXPECT_EQ (note1->velocity (), 120);
  EXPECT_EQ (note2->velocity (), 50);
}

// rampVelocities delegates to note.ramp_velocities, resolves the no-selection
// clip fallback, and rounds/clamps GUI endpoint values.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  RampVelocitiesSupportsSelectionAndClipFallback)
{
  auto [clip, n1] = add_track_with_clip_and_note ();
  clip->position ()->setTicks (2000.0);
  clip->length ()->setTicks (6000.0);
  n1->position ()->setTicks (0.0);
  n1->setVelocity (64);
  object_refs_.push_back (
    utils::create_object<MidiNote> (
      project_->get_registry (), *project_->getTempoMap ()));
  auto * n2 = object_refs_.back ().get_object_as<MidiNote> ();
  n2->position ()->setTicks (1000.0);
  n2->setVelocity (64);
  clip->ArrangerObjectOwner<MidiNote>::add_object (object_refs_.back ());
  object_refs_.push_back (
    utils::create_object<MidiNote> (
      project_->get_registry (), *project_->getTempoMap ()));
  auto * n3 = object_refs_.back ().get_object_as<MidiNote> ();
  n3->position ()->setTicks (5000.0);
  n3->setVelocity (64);
  clip->ArrangerObjectOwner<MidiNote>::add_object (object_refs_.back ());

  ObjectSelection notes{
    reference_of (*n1), reference_of (*n2), reference_of (*n3)
  };
  EXPECT_FALSE (
    operator_->rampVelocities (nullptr, clip, 2000.0, 10.0, 3000.0, 110.0));
  EXPECT_FALSE (operator_->rampVelocities (
    &notes.selection, nullptr, 2000.0, 10.0, 3000.0, 110.0));

  // Empty selection falls back to clip notes inside [2000, 3000]; n3 at 7000
  // stays untouched.
  const int undo_before = undo_stack_->count ();
  EXPECT_TRUE (operator_->rampVelocities (
    &notes.selection, clip, 2000.0, -5.0, 3000.0, 140.0));
  EXPECT_EQ (n1->velocity (), 0);
  EXPECT_EQ (n2->velocity (), 127);
  EXPECT_EQ (n3->velocity (), 64);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);

  // Selection takes precedence over clip fallback and clamps outside span.
  notes.select (*n1);
  EXPECT_TRUE (operator_->rampVelocities (
    &notes.selection, clip, 5000.0, 20.0, 7000.0, 80.0));
  EXPECT_EQ (n1->velocity (), 20);
  EXPECT_EQ (n3->velocity (), 64);
  EXPECT_EQ (undo_stack_->count (), undo_before + 2);

  undo_stack_->undo ();
  undo_stack_->undo ();
  EXPECT_EQ (n1->velocity (), 64);
  EXPECT_EQ (n2->velocity (), 64);
}

// applyMidiFunction parses QML dialog options and delegates to
// midi.apply_function, emitting operationRefused on invalid input.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  ApplyMidiFunctionDelegatesCrescendoFlamAndRefusals)
{
  using structure::arrangement::MidiFunction;
  const auto fn_id = [] (std::string_view id) {
    return utils::Utf8String::from_utf8_encoded_string (id).to_qstring ();
  };

  auto [clip, n1] = add_track_with_clip_and_note ();
  n1->position ()->setTicks (1000.0);
  n1->length ()->setTicks (960.0);
  n1->setVelocity (64);
  object_refs_.push_back (
    utils::create_object<MidiNote> (
      project_->get_registry (), *project_->getTempoMap ()));
  auto * n2 = object_refs_.back ().get_object_as<MidiNote> ();
  n2->position ()->setTicks (3000.0);
  n2->length ()->setTicks (960.0);
  n2->setVelocity (64);
  clip->ArrangerObjectOwner<MidiNote>::add_object (object_refs_.back ());

  ObjectSelection notes{ reference_of (*n1), reference_of (*n2) };
  QSignalSpy      refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  // Empty selection, unknown function, and invalid options emit operationRefused.
  EXPECT_FALSE (operator_->applyMidiFunction (
    &notes.selection, fn_id (MidiFunction::Crescendo::kId), {}));
  notes.select (*n1);
  notes.select (*n2);
  EXPECT_FALSE (
    operator_->applyMidiFunction (&notes.selection, "no-such-function", {}));
  EXPECT_FALSE (operator_->applyMidiFunction (
    &notes.selection, fn_id (MidiFunction::Crescendo::kId),
    QVariantMap{
      { "start_velocity", 999 }
  }));
  EXPECT_FALSE (operator_->applyMidiFunction (
    &notes.selection, fn_id (MidiFunction::Crescendo::kId),
    QVariantMap{
      { "curve_algorithm", 999 }
  }));
  EXPECT_EQ (refused.size (), 4);

  const int undo_before = undo_stack_->count ();
  EXPECT_TRUE (operator_->applyMidiFunction (
    &notes.selection, fn_id (MidiFunction::Crescendo::kId),
    QVariantMap{
      { "start_velocity",  40                                     },
      { "end_velocity",    100                                    },
      { "curve_algorithm",
       ENUM_VALUE_TO_INT (dsp::CurveOptions::Algorithm::Exponent) },
      { "curviness",       0.0                                    },
  }));
  EXPECT_EQ (n1->velocity (), 40);
  EXPECT_EQ (n2->velocity (), 100);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);

  // Flam adds grace notes to the owning clip in one undo step.
  EXPECT_TRUE (operator_->applyMidiFunction (
    &notes.selection, fn_id (MidiFunction::Flam::kId),
    QVariantMap{
      { "time_ms",  10.0 },
      { "velocity", 80   }
  }));
  EXPECT_EQ (
    clip->ArrangerObjectOwner<MidiNote>::get_children_view ().size (), 4u);
  EXPECT_EQ (undo_stack_->count (), undo_before + 2);

  undo_stack_->undo ();
  EXPECT_EQ (
    clip->ArrangerObjectOwner<MidiNote>::get_children_view ().size (), 2u);
}

// applyAutomationFunction delegates to automation.apply_function, skips
// no-ops, and emits operationRefused on unknown ids or empty selection.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  ApplyAutomationFunctionDelegatesAndReportsRefusals)
{
  using structure::arrangement::AutomationFunction;
  const auto fn_id = [] (std::string_view id) {
    return utils::Utf8String::from_utf8_encoded_string (id).to_qstring ();
  };

  auto * point = add_automation_point ();
  point->setValue (0.2f);
  point->curveOpts ()->setCurviness (0.4);
  ObjectSelection points{ reference_of (*point) };
  QSignalSpy      refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  EXPECT_FALSE (operator_->applyAutomationFunction (
    &points.selection, fn_id (AutomationFunction::Flatten::kId)));
  points.select (*point);
  EXPECT_FALSE (
    operator_->applyAutomationFunction (&points.selection, "no-such-function"));
  EXPECT_EQ (refused.size (), 2);

  const int undo_before = undo_stack_->count ();
  EXPECT_TRUE (operator_->applyAutomationFunction (
    &points.selection, fn_id (AutomationFunction::FlipVertical::kId)));
  EXPECT_FLOAT_EQ (point->value (), 0.8f);
  EXPECT_DOUBLE_EQ (point->curveOpts ()->curviness (), -0.4);
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);

  // Flipping a centered straight point is a no-op and pushes nothing.
  point->setValue (0.5f);
  point->curveOpts ()->setCurviness (0.0);
  EXPECT_TRUE (operator_->applyAutomationFunction (
    &points.selection, fn_id (AutomationFunction::FlipVertical::kId)));
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);

  undo_stack_->undo ();
  EXPECT_FLOAT_EQ (point->value (), 0.2f);
  EXPECT_DOUBLE_EQ (point->curveOpts ()->curviness (), 0.4);
}

// Audio transform methods delegate to clip.add_audio_transform,
// clip.move_audio_transform, clip.remove_audio_transform,
// clip.set_audio_transform_enabled and clip.bake_audio.
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  AudioTransformMethodsDelegateAndReportRefusals)
{
  namespace AudioFunction = structure::arrangement::AudioFunction;
  using structure::arrangement::AudioSourceObject;
  const auto fn_id = [] (std::string_view id) {
    return utils::Utf8String::from_utf8_encoded_string (id).to_qstring ();
  };

  auto       temp_dir = utils::io::make_tmp_dir ();
  const auto pool_dir =
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "pool";
  dsp::AudioPool pool (
    project_->get_registry (), [pool_dir] () { return pool_dir; },
    [] () { return units::sample_rate (44100); });

  auto [midi_clip, note] = add_track_with_clip_and_note ();
  auto *     audio_clip = add_audio_clip ();
  QSignalSpy refused (
    operator_.get (), &ArrangerObjectSelectionOperator::operationRefused);

  // Non-audio clip and audio clip without audio are refused with signal.
  EXPECT_FALSE (operator_->applyAudioFunction (
    midi_clip, -1.0, -1.0, fn_id (AudioFunction::Invert::kId), {}));
  EXPECT_FALSE (operator_->moveAudioTransformEntry (midi_clip, 0, 0));
  EXPECT_FALSE (operator_->removeAudioTransformEntry (midi_clip, 0));
  EXPECT_FALSE (operator_->setAudioTransformEntryEnabled (midi_clip, 0, false));
  EXPECT_FALSE (operator_->bakeAudioClip (midi_clip));
  EXPECT_FALSE (operator_->applyAudioFunction (
    audio_clip, -1.0, -1.0, fn_id (AudioFunction::Invert::kId), {}));
  EXPECT_EQ (refused.size (), 6);

  test_helpers::attach_ramp_source (
    project_->get_registry (), *project_->getTempoMap (), *audio_clip, 1000);
  audio_clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
    .front ()
    ->file_audio_source ()
    .set_store (pool.get_block_store ());

  // Unknown id and bad option are refused.
  EXPECT_FALSE (operator_->applyAudioFunction (
    audio_clip, -1.0, -1.0, "no-such-function", {}));
  EXPECT_FALSE (operator_->applyAudioFunction (
    audio_clip, 0.0, 5.0, fn_id (AudioFunction::FadeIn::kId),
    QVariantMap{
      { "curviness", 5.0 }
  }));
  EXPECT_EQ (refused.size (), 8);

  // Apply whole-clip invert and ranged fade-in, then reorder, toggle, remove,
  // and bake.
  EXPECT_TRUE (operator_->applyAudioFunction (
    audio_clip, -1.0, -1.0, fn_id (AudioFunction::Invert::kId), {}));
  EXPECT_TRUE (operator_->applyAudioFunction (
    audio_clip, 1.0, 5.0, fn_id (AudioFunction::FadeIn::kId),
    QVariantMap{
      { "curve_algorithm",
       static_cast<int> (dsp::CurveOptions::Algorithm::Logarithmic) },
      { "curviness",       0.25                                     },
  }));
  ASSERT_EQ (audio_clip->transform_entries ().size (), 2u);
  EXPECT_DOUBLE_EQ (
    audio_clip->transform_entries ().back ().start.asDouble (), 1.0);
  EXPECT_DOUBLE_EQ (
    audio_clip->transform_entries ().back ().end.asDouble (), 5.0);
  const auto * fade_in = std::get_if<AudioFunction::FadeIn> (
    &audio_clip->transform_entries ().back ().kind);
  ASSERT_NE (fade_in, nullptr);
  EXPECT_EQ (fade_in->curve.algo_, dsp::CurveOptions::Algorithm::Logarithmic);
  EXPECT_DOUBLE_EQ (fade_in->curve.curviness_, 0.25);

  EXPECT_TRUE (operator_->moveAudioTransformEntry (audio_clip, 0, 1));
  EXPECT_EQ (
    audio_clip->transform_entries ().front ().kindId (),
    QStringLiteral ("fade-in"));
  EXPECT_FALSE (operator_->moveAudioTransformEntry (audio_clip, 0, 5));
  EXPECT_EQ (refused.size (), 9);

  EXPECT_TRUE (operator_->setAudioTransformEntryEnabled (audio_clip, 0, false));
  EXPECT_FALSE (audio_clip->transform_entries ().front ().is_enabled ());
  EXPECT_TRUE (operator_->removeAudioTransformEntry (audio_clip, 0));
  ASSERT_EQ (audio_clip->transform_entries ().size (), 1u);
  EXPECT_EQ (
    audio_clip->transform_entries ().front ().kindId (),
    QStringLiteral ("invert-polarity"));

  const auto source_before =
    audio_clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
      .front ()
      ->audio_source_ref ()
      .id ();
  EXPECT_TRUE (operator_->bakeAudioClip (audio_clip));
  EXPECT_TRUE (audio_clip->transform_entries ().empty ());
  EXPECT_NE (
    audio_clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
      .front ()
      ->audio_source_ref ()
      .id (),
    source_before);

  // Baking with no entries left is refused.
  EXPECT_FALSE (operator_->bakeAudioClip (audio_clip));
  EXPECT_EQ (refused.size (), 10);

  undo_stack_->undo ();
  EXPECT_EQ (audio_clip->transform_entries ().size (), 1u);
  EXPECT_EQ (
    audio_clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
      .front ()
      ->audio_source_ref ()
      .id (),
    source_before);
}

// setScale changes the root key and the scale type as one undo step
TEST_F (
  ArrangerObjectSelectionOperatorShellTest,
  SetScaleChangesBothPartsAsOneUndoStep)
{
  auto * scale_object = add_scale_object ();
  ASSERT_EQ (scale_object->scale ()->rootKey (), dsp::MusicalNote::A);
  ASSERT_EQ (
    scale_object->scale ()->scaleType (), dsp::MusicalScale::ScaleType::Aeolian);
  const int count = undo_stack_->count ();

  ASSERT_TRUE (operator_->setScale (
    scale_object, dsp::MusicalNote::D, dsp::MusicalScale::ScaleType::Dorian));
  EXPECT_EQ (scale_object->scale ()->rootKey (), dsp::MusicalNote::D);
  EXPECT_EQ (
    scale_object->scale ()->scaleType (), dsp::MusicalScale::ScaleType::Dorian);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (
    undo_stack_->text (undo_stack_->count () - 1),
    QStringLiteral ("Edit Scale"));
  undo_stack_->undo ();
  EXPECT_EQ (scale_object->scale ()->rootKey (), dsp::MusicalNote::A);
  EXPECT_EQ (
    scale_object->scale ()->scaleType (), dsp::MusicalScale::ScaleType::Aeolian);
  undo_stack_->redo ();
  EXPECT_EQ (
    scale_object->scale ()->scaleType (), dsp::MusicalScale::ScaleType::Dorian);

  // One part that changes is one undo step; a part that stays keeps its value
  const int before_one = undo_stack_->count ();
  ASSERT_TRUE (operator_->setScale (
    scale_object, dsp::MusicalNote::D, dsp::MusicalScale::ScaleType::Major));
  EXPECT_EQ (
    scale_object->scale ()->scaleType (), dsp::MusicalScale::ScaleType::Major);
  EXPECT_EQ (scale_object->scale ()->rootKey (), dsp::MusicalNote::D);
  EXPECT_EQ (undo_stack_->count (), before_one + 1);
  undo_stack_->undo ();

  // A null scale object is refused and pushes nothing
  const int before_null = undo_stack_->count ();
  EXPECT_FALSE (operator_->setScale (
    nullptr, dsp::MusicalNote::D, dsp::MusicalScale::ScaleType::Major));
  EXPECT_EQ (undo_stack_->count (), before_null);
}

// setFadeCurve sets the curve of the fade at the chosen edge and
// resizeFade makes the fade longer or shorter
TEST_F (ArrangerObjectSelectionOperatorShellTest, FadeEditsChangeTheFadeOfTheClip)
{
  auto * clip = add_audio_clip ();
  ASSERT_NE (clip, nullptr);
  auto     &fade_in = *clip->fadeRange ()->fadeInCurveOpts ();
  auto     &fade_out = *clip->fadeRange ()->fadeOutCurveOpts ();
  const int count = undo_stack_->count ();

  ASSERT_TRUE (operator_->setFadeCurve (
    clip, commands::ResizeDirection::FromStart,
    dsp::CurveOptions::Algorithm::Vital, 0.25));
  EXPECT_EQ (fade_in.algorithm (), dsp::CurveOptions::Algorithm::Vital);
  EXPECT_DOUBLE_EQ (fade_in.curviness (), 0.25);
  EXPECT_EQ (fade_out.algorithm (), dsp::CurveOptions::Algorithm::Exponent);
  EXPECT_DOUBLE_EQ (fade_out.curviness (), 0.0);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (
    undo_stack_->text (undo_stack_->count () - 1),
    QStringLiteral ("Change Fade-in Curve"));
  undo_stack_->undo ();
  EXPECT_EQ (fade_in.algorithm (), dsp::CurveOptions::Algorithm::Exponent);
  undo_stack_->redo ();
  EXPECT_EQ (fade_in.algorithm (), dsp::CurveOptions::Algorithm::Vital);

  // The curve at the end edge is the fade-out
  const int before_out = undo_stack_->count ();
  ASSERT_TRUE (operator_->setFadeCurve (
    clip, commands::ResizeDirection::FromEnd,
    dsp::CurveOptions::Algorithm::Exponent, -0.5));
  EXPECT_DOUBLE_EQ (fade_out.curviness (), -0.5);
  EXPECT_DOUBLE_EQ (fade_in.curviness (), 0.25);
  EXPECT_EQ (undo_stack_->count (), before_out + 1);
  EXPECT_EQ (
    undo_stack_->text (undo_stack_->count () - 1),
    QStringLiteral ("Change Fade-out Curve"));
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (fade_out.curviness (), 0.0);

  // resizeFade adds ticks to the fade at the chosen edge
  clip->fadeRange ()->fadeInLength ()->setTicks (300.0);
  ASSERT_TRUE (
    operator_->resizeFade (clip, commands::ResizeDirection::FromStart, 100.0));
  EXPECT_DOUBLE_EQ (clip->fadeRange ()->fadeInLength ()->ticks (), 400.0);
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (clip->fadeRange ()->fadeInLength ()->ticks (), 300.0);
  undo_stack_->redo ();
  EXPECT_DOUBLE_EQ (clip->fadeRange ()->fadeInLength ()->ticks (), 400.0);
  undo_stack_->undo ();

  ASSERT_TRUE (
    operator_->resizeFade (clip, commands::ResizeDirection::FromEnd, 50.0));
  EXPECT_DOUBLE_EQ (clip->fadeRange ()->fadeOutLength ()->ticks (), 50.0);
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (clip->fadeRange ()->fadeOutLength ()->ticks (), 0.0);

  // A resize by zero ticks pushes no command
  const int before_zero = undo_stack_->count ();
  EXPECT_TRUE (
    operator_->resizeFade (clip, commands::ResizeDirection::FromStart, 0.0));
  EXPECT_EQ (undo_stack_->count (), before_zero);

  // A null clip is refused and pushes nothing
  EXPECT_FALSE (operator_->setFadeCurve (
    nullptr, commands::ResizeDirection::FromStart,
    dsp::CurveOptions::Algorithm::Vital, 0.25));
  EXPECT_FALSE (operator_->resizeFade (
    nullptr, commands::ResizeDirection::FromStart, 100.0));
  EXPECT_EQ (undo_stack_->count (), before_zero);
}

// setAutomationCurve sets the curve of the point and leaves the other
// points alone
TEST_F (ArrangerObjectSelectionOperatorShellTest, SetAutomationCurveEditsThePoint)
{
  auto * point = add_automation_point ();
  ASSERT_NE (point, nullptr);
  auto *     opts = point->curveOpts ();
  const auto initial_algorithm = opts->algorithm ();
  const auto target_algorithm =
    initial_algorithm == dsp::CurveOptions::Algorithm::Logarithmic
      ? dsp::CurveOptions::Algorithm::Vital
      : dsp::CurveOptions::Algorithm::Logarithmic;
  ASSERT_DOUBLE_EQ (opts->curviness (), 0.0);
  const int count = undo_stack_->count ();

  ASSERT_TRUE (operator_->setAutomationCurve (point, target_algorithm, 0.4));
  EXPECT_EQ (opts->algorithm (), target_algorithm);
  EXPECT_DOUBLE_EQ (opts->curviness (), 0.4);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (
    undo_stack_->text (undo_stack_->count () - 1),
    QStringLiteral ("Change Automation Curve"));
  undo_stack_->undo ();
  EXPECT_EQ (opts->algorithm (), initial_algorithm);
  EXPECT_DOUBLE_EQ (opts->curviness (), 0.0);
  undo_stack_->redo ();
  EXPECT_DOUBLE_EQ (opts->curviness (), 0.4);

  // A null point is refused and pushes nothing
  const int before_null = undo_stack_->count ();
  EXPECT_FALSE (operator_->setAutomationCurve (
    nullptr, dsp::CurveOptions::Algorithm::Vital, 0.5));
  EXPECT_EQ (undo_stack_->count (), before_null);
}

} // namespace zrythm::actions
