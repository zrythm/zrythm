// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <memory>

#include "frontends/gui/backend/track_creator.h"
#include "structure/project/project.h"
#include "structure/tracks/tracklist.h"
#include "undo/undo_stack.h"

#include "helpers/project_fixture.h"
#include "helpers/test_project_operations.h"

#include "unit/frontends/gui/backend/operation_reporter_test.h"
#include <gtest/gtest.h>

namespace zrythm::frontends::gui
{

/** A track creator over a project with the builtin operations. */
class TrackCreatorTest : public test_helpers::ProjectTestFixture
{
protected:
  void SetUp () override { set_up_project (true); }

  void TearDown () override
  {
    track_creator_.reset ();
    operations_.reset ();
    reporter_harness_.reset ();
    undo_stack_.reset ();
    project_.reset ();
    test_helpers::ProjectTestFixture::TearDown ();
  }

  structure::tracks::TrackCollection &track_collection () const
  {
    return *project_->tracklist ()->collection ();
  }

  /** The track @p track routes its output to, or null. */
  structure::tracks::Track *
  output_track_of (const structure::tracks::Track &track) const
  {
    const auto route = project_->tracklist ()->trackRouting ()->get_output_track (
      track.get_uuid ());
    return route.has_value () ? route->get () : nullptr;
  }

  structure::tracks::Track * master_track () const
  {
    return project_->tracklist ()->singletonTracks ()->masterTrack ();
  }

  void set_up_project (bool with_default_tracks)
  {
    test_helpers::ProjectTestFixture::SetUp ();
    project_ = create_minimal_project ();
    if (with_default_tracks)
      {
        project_->add_default_tracks ();
      }
    undo_stack_ = std::make_unique<undo::UndoStack> ([] (auto action, bool) {
      action ();
    });
    operations_ = std::make_unique<test_helpers::TestProjectOperations> (
      *project_, *undo_stack_, *plugin_catalog_);
    reporter_harness_ =
      std::make_unique<OperationReporterHarness> (*undo_stack_);
    track_creator_ = std::make_unique<TrackCreator> (
      operations_->dispatcher (), *reporter_harness_->reporter ());
  }

  std::unique_ptr<structure::project::Project>         project_;
  std::unique_ptr<undo::UndoStack>                     undo_stack_;
  std::unique_ptr<test_helpers::TestProjectOperations> operations_;
  std::unique_ptr<OperationReporterHarness>            reporter_harness_;
  std::unique_ptr<TrackCreator>                        track_creator_;
};

/** The same over a project without the default tracks. */
class TrackCreatorWithoutDefaultTracksTest : public TrackCreatorTest
{
protected:
  void SetUp () override { set_up_project (false); }
};

TEST_F (TrackCreatorTest, AddAudioTrackReturnsItRoutedToTheMaster)
{
  auto * track = track_creator_->addEmptyTrackFromType (
    structure::tracks::Track::Type::Audio);

  ASSERT_NE (track, nullptr);
  EXPECT_EQ (track->type (), structure::tracks::Track::Type::Audio);
  EXPECT_TRUE (track_collection ().contains (track->get_uuid ()));
  EXPECT_EQ (output_track_of (*track), master_track ());
}

TEST_F (TrackCreatorTest, AddMidiTrackReturnsItWithoutAnOutputRoute)
{
  auto * track = track_creator_->addEmptyTrackFromType (
    structure::tracks::Track::Type::Midi);

  ASSERT_NE (track, nullptr);
  EXPECT_TRUE (track_collection ().contains (track->get_uuid ()));
  EXPECT_EQ (output_track_of (*track), nullptr);
}

TEST_F (TrackCreatorTest, AddInstrumentTrackReturnsItRoutedToTheMaster)
{
  auto * track = track_creator_->addEmptyTrackFromType (
    structure::tracks::Track::Type::Instrument);

  ASSERT_NE (track, nullptr);
  EXPECT_TRUE (track_collection ().contains (track->get_uuid ()));
  EXPECT_EQ (output_track_of (*track), master_track ());
}

TEST_F (TrackCreatorTest, AddTrackIsOneUndoStep)
{
  const auto count_before = track_collection ().track_count ();
  auto *     track = track_creator_->addEmptyTrackFromType (
    structure::tracks::Track::Type::Audio);
  ASSERT_NE (track, nullptr);
  const auto track_id = track->get_uuid ();
  EXPECT_EQ (track_collection ().track_count (), count_before + 1);

  undo_stack_->undo ();
  EXPECT_FALSE (track_collection ().contains (track_id));
  EXPECT_EQ (track_collection ().track_count (), count_before);

  undo_stack_->redo ();
  EXPECT_TRUE (track_collection ().contains (track_id));
  EXPECT_EQ (track_collection ().track_count (), count_before + 1);
}

TEST_F (TrackCreatorTest, AddTracksOfTheSameTypeGetDifferentNames)
{
  auto * first = track_creator_->addEmptyTrackFromType (
    structure::tracks::Track::Type::Audio);
  auto * second = track_creator_->addEmptyTrackFromType (
    structure::tracks::Track::Type::Audio);

  ASSERT_NE (first, nullptr);
  ASSERT_NE (second, nullptr);
  EXPECT_NE (first->get_name (), second->get_name ());
}

TEST_F (TrackCreatorTest, AddASingletonTrackTypeReturnsNoTrack)
{
  const auto count_before = track_collection ().track_count ();

  EXPECT_EQ (
    track_creator_->addEmptyTrackFromType (
      structure::tracks::Track::Type::Master),
    nullptr);
  EXPECT_EQ (
    track_creator_->addEmptyTrackFromType (structure::tracks::Track::Type::Chord),
    nullptr);
  EXPECT_EQ (
    track_creator_->addEmptyTrackFromType (
      structure::tracks::Track::Type::Marker),
    nullptr);
  EXPECT_EQ (track_collection ().track_count (), count_before);
  EXPECT_FALSE (undo_stack_->canUndo ());
}

TEST_F (
  TrackCreatorWithoutDefaultTracksTest,
  AddAnAudioTrackWithoutAMasterTrackReturnsNoTrack)
{
  EXPECT_EQ (
    track_creator_->addEmptyTrackFromType (structure::tracks::Track::Type::Audio),
    nullptr);
  EXPECT_EQ (track_collection ().track_count (), 0);
  EXPECT_FALSE (undo_stack_->canUndo ());
}

TEST_F (TrackCreatorWithoutDefaultTracksTest, AddAMidiTrackNeedsNoMasterTrack)
{
  auto * track = track_creator_->addEmptyTrackFromType (
    structure::tracks::Track::Type::Midi);

  ASSERT_NE (track, nullptr);
  EXPECT_EQ (track_collection ().track_count (), 1);
}

} // namespace zrythm::frontends::gui
