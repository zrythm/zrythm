// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/tempo_map_qml_adapter.h"
#include "frontends/gui/backend/arranger_object_creator.h"
#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/project_session.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/tracks/track_all.h"
#include "utils/qt.h"

#include <QSignalSpy>
#include <QString>
#include <QVariant>

#include "unit/frontends/gui/backend/project_session_test.h"
#include <gtest/gtest.h>

namespace zrythm::frontends::gui
{

/**
 * @brief The object creator of a session over a project with the
 * default tracks.
 */
class ArrangerObjectCreatorTest : public ProjectSessionTestFixture
{
protected:
  void SetUp () override
  {
    ProjectSessionTestFixture::SetUp ();
    session_ = make_session ();
    project ()->add_default_tracks ();
    creator_ = session_->arrangerObjectCreator ();
  }

  structure::project::Project * project () const
  {
    return session_->project ();
  }

  /** The marker track of the project. */
  structure::tracks::MarkerTrack * marker_track () const
  {
    return project ()->tracklist ()->singletonTracks ()->markerTrack ();
  }

  /** The chord track of the project. */
  structure::tracks::ChordTrack * chord_track () const
  {
    return project ()->tracklist ()->singletonTracks ()->chordTrack ();
  }

  /** The number of entries in the undo history of the session. */
  int undo_count () const { return session_->undoStack ()->count (); }

  /** An empty chord clip at the start of the chord track. */
  structure::arrangement::ChordClip * add_chord_clip () const
  {
    return creator_->addEmptyChordClip (chord_track (), 0.0);
  }

  utils::QObjectUniquePtr<ProjectSession> session_;
  ArrangerObjectCreator *                 creator_{};
};

TEST_F (ArrangerObjectCreatorTest, AddMarkerReturnsTheMarkerOnTheMarkerTrack)
{
  const int    undo_entries = undo_count ();
  const size_t markers = marker_track ()->get_children_view ().size ();

  auto * marker =
    creator_->addMarker (marker_track (), QStringLiteral ("Intro"), 1920.0);

  ASSERT_NE (marker, nullptr);
  EXPECT_EQ (
    marker->markerType (), structure::arrangement::Marker::MarkerType::Custom);
  EXPECT_EQ (marker->name ()->name (), QStringLiteral ("Intro"));
  EXPECT_DOUBLE_EQ (marker->position ()->ticks (), 1920.0);
  EXPECT_EQ (marker_track ()->get_children_view ().size (), markers + 1);
  EXPECT_EQ (undo_count (), undo_entries + 1);

  session_->undoStack ()->undo ();
  EXPECT_EQ (marker_track ()->get_children_view ().size (), markers);
}

// A request the project refuses returns null and is reported
TEST_F (
  ArrangerObjectCreatorTest,
  AddMarkerReturnsNullAndEmitsRefusedWhenTheOperationRefuses)
{
  const int  count = undo_count ();
  QSignalSpy refused (creator_, &ArrangerObjectCreator::refused);

  auto * marker = creator_->addMarker (nullptr, QStringLiteral ("Intro"), 0.0);

  EXPECT_EQ (marker, nullptr);
  EXPECT_EQ (undo_count (), count);
  ASSERT_EQ (refused.size (), 1);
  const auto message = refused.front ().front ().toString ();
  EXPECT_TRUE (message.contains (QStringLiteral ("Adding the marker")));
  EXPECT_TRUE (message.contains (QStringLiteral ("the track is required")));
}

// The session shows a refused request as a warning
TEST_F (ArrangerObjectCreatorTest, ARefusedRequestIsShownAsAWarning)
{
  QSignalSpy posted (center_.get (), &NotificationCenter::notificationPosted);

  creator_->addMarker (nullptr, QStringLiteral ("Intro"), 0.0);

  ASSERT_EQ (posted.size (), 1);
  ASSERT_EQ (center_->history ()->rowCount (), 1);
  const auto * notification = center_->history ()->entries ().front ();
  EXPECT_EQ (notification->severity (), Notification::Warning);
  EXPECT_TRUE (
    notification->title ().contains (QStringLiteral ("the track is required")));
}

TEST_F (ArrangerObjectCreatorTest, AddTempoObjectTakesTheTempoAndTheCurve)
{
  auto * tempo = creator_->addTempoObject (
    150.0, dsp::TempoEventWrapper::CurveType::Linear, 0.0);

  ASSERT_NE (tempo, nullptr);
  EXPECT_DOUBLE_EQ (tempo->tempo (), 150.0);
  EXPECT_EQ (tempo->curve (), dsp::TempoEventWrapper::CurveType::Linear);
}

TEST_F (ArrangerObjectCreatorTest, AddTimeSignatureObjectReturnsTheEvent)
{
  const int count = undo_count ();

  auto * event = creator_->addTimeSignatureObject (6, 8, 1920.0);

  ASSERT_NE (event, nullptr);
  EXPECT_EQ (event->numerator (), 6);
  EXPECT_EQ (event->denominator (), 8);
  EXPECT_DOUBLE_EQ (event->position ()->ticks (), 1920.0);
  EXPECT_EQ (undo_count (), count + 1);

  const auto events = [&] {
    return project ()
      ->tempoObjectManager ()
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::TimeSignatureObject>::get_children_view ()
      .size ();
  };
  session_->undoStack ()->undo ();
  EXPECT_EQ (events (), 0u);
  session_->undoStack ()->redo ();
  EXPECT_EQ (events (), 1u);
}

TEST_F (ArrangerObjectCreatorTest, AddMidiNoteReturnsTheNoteInTheClip)
{
  auto track_ref =
    project ()
      ->track_factory_->create_empty_track<structure::tracks::MidiTrack> ();
  auto * track = track_ref.get_object_as<structure::tracks::MidiTrack> ();
  project ()->tracklist ()->collection ()->add_track (track_ref);
  track->lanes ()->create_missing_lanes (0);

  auto * clip = creator_->addEmptyMidiClip (track->lanes ()->at (0), 0.0);
  ASSERT_NE (clip, nullptr);
  EXPECT_EQ (clip->name ()->name (), track->name ());

  auto * note = creator_->addMidiNote (clip, 240.0, 60);

  ASSERT_NE (note, nullptr);
  EXPECT_EQ (note->pitch (), 60);
  EXPECT_DOUBLE_EQ (note->position ()->ticks (), 240.0);
  EXPECT_EQ (
    clip
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::MidiNote>::get_children_view ()
      .size (),
    1u);
}

TEST_F (
  ArrangerObjectCreatorTest,
  AddEmptyMidiClipToClipPutsAClipOnTheSlotAndIsUndoable)
{
  auto track_ref =
    project ()
      ->track_factory_->create_empty_track<structure::tracks::MidiTrack> ();
  auto * track = track_ref.get_object_as<structure::tracks::MidiTrack> ();
  project ()->tracklist ()->collection ()->add_track (track_ref);
  auto *    scene = project ()->clipLauncher ()->addScene ();
  auto *    slot = scene->clipSlots ()->clipSlotForTrack (track);
  const int count = undo_count ();

  auto * clip = creator_->addEmptyMidiClipToClip (slot);

  ASSERT_NE (clip, nullptr);
  EXPECT_EQ (slot->clip (), clip);
  EXPECT_DOUBLE_EQ (clip->position ()->ticks (), 0.0);
  EXPECT_EQ (undo_count (), count + 1);

  session_->undoStack ()->undo ();
  EXPECT_EQ (slot->clip (), nullptr);
  session_->undoStack ()->redo ();
  EXPECT_EQ (slot->clip (), clip);
}

TEST_F (ArrangerObjectCreatorTest, AddChordObjectFromDescriptorTakesTheDescriptor)
{
  auto * clip = add_chord_clip ();
  ASSERT_NE (clip, nullptr);
  // D minor 7 with the bass note A, first inversion
  dsp::ChordDescriptor descriptor (
    dsp::MusicalNote::D, dsp::ChordType::Minor, dsp::ChordAccent::Seventh, 1,
    dsp::MusicalNote::A);

  auto * chord =
    creator_->addChordObjectFromDescriptor (clip, 480.0, &descriptor);

  ASSERT_NE (chord, nullptr);
  const auto &added = *chord->chordDescriptor ();
  EXPECT_EQ (added.rootNote (), dsp::MusicalNote::D);
  EXPECT_EQ (added.chordType (), dsp::ChordType::Minor);
  EXPECT_EQ (added.chordAccent (), dsp::ChordAccent::Seventh);
  EXPECT_TRUE (added.hasBass ());
  EXPECT_EQ (added.bassNote (), dsp::MusicalNote::A);
  EXPECT_EQ (added.inversion (), 1);
  EXPECT_DOUBLE_EQ (chord->position ()->ticks (), 480.0);
}

TEST_F (
  ArrangerObjectCreatorTest,
  AddChordObjectFromDescriptorReturnsNullForANullDescriptor)
{
  auto * clip = add_chord_clip ();
  ASSERT_NE (clip, nullptr);
  const int count = undo_count ();

  EXPECT_EQ (
    creator_->addChordObjectFromDescriptor (clip, 480.0, nullptr), nullptr);
  EXPECT_EQ (undo_count (), count);
}

// Entries that are not chord objects, and null entries, are skipped
TEST_F (ArrangerObjectCreatorTest, EditChordObjectsDescriptorSetsTheChord)
{
  auto * clip = add_chord_clip ();
  ASSERT_NE (clip, nullptr);
  auto * chord = creator_->addChordObjectFromFields (
    clip, 0.0, dsp::MusicalNote::C, dsp::ChordType::Major,
    dsp::ChordAccent::None, false, dsp::MusicalNote::C, 0);
  ASSERT_NE (chord, nullptr);
  const int count = undo_count ();

  creator_->editChordObjectsDescriptor (
    QVariantList{
      QVariant (), QVariant::fromValue (QStringLiteral ("not a chord object")),
      QVariant::fromValue (chord) },
    dsp::MusicalNote::A, dsp::ChordType::Minor, dsp::ChordAccent::None, false,
    dsp::MusicalNote::C, 0);

  EXPECT_EQ (chord->chordDescriptor ()->rootNote (), dsp::MusicalNote::A);
  EXPECT_EQ (chord->chordDescriptor ()->chordType (), dsp::ChordType::Minor);
  EXPECT_EQ (undo_count (), count + 1);
}

TEST_F (
  ArrangerObjectCreatorTest,
  EditChordObjectsDescriptorOfSeveralObjectsIsOneUndoStep)
{
  auto * clip = add_chord_clip ();
  ASSERT_NE (clip, nullptr);
  auto * first = creator_->addChordObjectFromFields (
    clip, 0.0, dsp::MusicalNote::C, dsp::ChordType::Major,
    dsp::ChordAccent::None, false, dsp::MusicalNote::C, 0);
  auto * second = creator_->addChordObjectFromFields (
    clip, 480.0, dsp::MusicalNote::G, dsp::ChordType::Major,
    dsp::ChordAccent::None, false, dsp::MusicalNote::C, 0);
  ASSERT_NE (first, nullptr);
  ASSERT_NE (second, nullptr);
  const int count = undo_count ();

  // both become A minor
  creator_->editChordObjectsDescriptor (
    QVariantList{ QVariant::fromValue (first), QVariant::fromValue (second) },
    dsp::MusicalNote::A, dsp::ChordType::Minor, dsp::ChordAccent::None, false,
    dsp::MusicalNote::C, 0);

  EXPECT_EQ (first->chordDescriptor ()->rootNote (), dsp::MusicalNote::A);
  EXPECT_EQ (second->chordDescriptor ()->rootNote (), dsp::MusicalNote::A);
  EXPECT_EQ (undo_count (), count + 1);

  session_->undoStack ()->undo ();
  EXPECT_EQ (first->chordDescriptor ()->rootNote (), dsp::MusicalNote::C);
  EXPECT_EQ (second->chordDescriptor ()->rootNote (), dsp::MusicalNote::G);
  session_->undoStack ()->redo ();
  EXPECT_EQ (first->chordDescriptor ()->rootNote (), dsp::MusicalNote::A);
  EXPECT_EQ (second->chordDescriptor ()->rootNote (), dsp::MusicalNote::A);
}

} // namespace zrythm::frontends::gui
