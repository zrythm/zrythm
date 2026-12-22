// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <memory>

#include "dsp/tick_types.h"
#include "frontends/gui/backend/clip_controller.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/project/project.h"
#include "structure/tracks/midi_track.h"
#include "structure/tracks/track_lane.h"
#include "structure/tracks/track_lane_list.h"
#include "undo/undo_stack.h"
#include "utils/composite_object_registry.h"
#include "utils/object_registry.h"
#include "utils/units.h"

#include "helpers/project_fixture.h"

#include "operations/builtin_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include "unit/frontends/gui/backend/operation_reporter_test.h"
#include <gtest/gtest.h>

namespace zrythm::frontends::gui
{

class ClipControllerTest : public test_helpers::ProjectTestFixture
{
protected:
  void SetUp () override
  {
    ProjectTestFixture::SetUp ();
    project_ = create_minimal_project ();
    project_->add_default_tracks ();
    undo_stack = std::make_unique<undo::UndoStack> ([] (auto action, auto) {
      action ();
    });
    operations::register_builtin_operations (operation_registry_);
    composite_registry_ = std::make_unique<utils::CompositeObjectRegistry> (
      project_->get_registry (), app_registry_);
    environment_ = std::make_unique<operations::OperationEnvironment> (
      *composite_registry_, project_->get_registry (), *undo_stack,
      *project_->tracklist ()->collection (), *project_->track_factory_,
      *project_->tracklist ()->trackRouting (),
      *project_->tracklist ()->channelSendRouting (),
      *project_->tracklist ()->singletonTracks (),
      *project_->port_connections_manager_, *project_->arrangerObjectFactory (),
      *project_->tempoObjectManager (), *project_->getTempoMap (),
      *project_->clipLauncher ()->scenes ());
    dispatcher_ = std::make_unique<operations::OperationDispatcher> (
      operation_registry_, *environment_);

    auto track_ref = project_->track_factory_->create_empty_track<
      structure::tracks::MidiTrack> ();
    auto * track = track_ref.get_object_as<structure::tracks::MidiTrack> ();
    project_->tracklist ()->collection ()->add_track (track_ref);
    track->lanes ()->create_missing_lanes (0);
    auto * lane = track->lanes ()->getFirstLane ();
    auto   clip_ref =
      project_->arrangerObjectFactory ()
        ->get_builder<structure::arrangement::MidiClip> ()
        .build_in_registry ();
    lane->structure::arrangement::ArrangerObjectOwner<
      structure::arrangement::MidiClip>::add_object (clip_ref);
    clip_ = clip_ref.get_object_as<structure::arrangement::MidiClip> ();

    reporter_harness = std::make_unique<OperationReporterHarness> (*undo_stack);
    clip_controller = std::make_unique<ClipController> (
      *dispatcher_, *reporter_harness->reporter ());
    clip_controller->setClip (clip ());
  }

  void TearDown () override
  {
    clip_controller.reset ();
    reporter_harness.reset ();
    dispatcher_.reset ();
    environment_.reset ();
    composite_registry_.reset ();
    undo_stack.reset ();
    project_.reset ();
    ProjectTestFixture::TearDown ();
  }

  structure::arrangement::MidiClip * clip () { return clip_; }

  std::unique_ptr<structure::project::Project>      project_;
  utils::ObjectRegistry                             app_registry_;
  std::unique_ptr<utils::CompositeObjectRegistry>   composite_registry_;
  std::unique_ptr<undo::UndoStack>                  undo_stack;
  operations::OperationRegistry                     operation_registry_;
  std::unique_ptr<operations::OperationEnvironment> environment_;
  std::unique_ptr<operations::OperationDispatcher>  dispatcher_;
  structure::arrangement::MidiClip *                clip_{};
  std::unique_ptr<OperationReporterHarness>         reporter_harness;
  std::unique_ptr<ClipController>                   clip_controller;
};

// A press-without-drag (begin, no update, end) pushes nothing.
TEST_F (ClipControllerTest, BeginWithoutUpdateEndPushesNothing)
{
  clip ()->length ()->setTicks (4000.0);
  ASSERT_EQ (undo_stack->count (), 0);

  clip_controller->beginClipLoopPointsDrag ();
  clip_controller->endClipLoopPointsDrag ();

  EXPECT_EQ (undo_stack->count (), 0);
}

// Live updates mutate the clip directly during the gesture (visual feedback),
// and a whole drag collapses to a single undo entry.
TEST_F (ClipControllerTest, LivePreviewAndSingleUndoEntry)
{
  auto * c = clip ();
  c->length ()->setTicks (4000.0);
  ASSERT_TRUE (c->trackBounds ()); // before: (0, 0, 4000), tracking on

  clip_controller->beginClipLoopPointsDrag ();

  clip_controller->updateClipLoopPointsDrag (100.0, 0.0, 4000.0);
  // Live preview: the clip already reflects the target before end().
  EXPECT_DOUBLE_EQ (c->clipStartPosition ()->ticks (), 100.0);

  clip_controller->updateClipLoopPointsDrag (200.0, 0.0, 4000.0);
  EXPECT_DOUBLE_EQ (c->clipStartPosition ()->ticks (), 200.0);

  EXPECT_EQ (undo_stack->count (), 0);
  clip_controller->endClipLoopPointsDrag ();

  EXPECT_EQ (undo_stack->count (), 1);
  EXPECT_DOUBLE_EQ (c->clipStartPosition ()->ticks (), 200.0);

  // Undo through the stack restores the pre-drag state.
  undo_stack->undo ();
  EXPECT_DOUBLE_EQ (c->clipStartPosition ()->ticks (), 0.0);
  EXPECT_TRUE (c->trackBounds ());
}

// A drag that nets no change pushes nothing (no empty undo entry).
TEST_F (ClipControllerTest, NoOpGesturePushesNothing)
{
  auto * c = clip ();
  c->length ()->setTicks (4000.0);

  clip_controller->beginClipLoopPointsDrag ();
  // Echo the current (default) values — no net change.
  clip_controller->updateClipLoopPointsDrag (0.0, 0.0, 4000.0);
  clip_controller->endClipLoopPointsDrag ();

  EXPECT_EQ (undo_stack->count (), 0);
}

// Aborting reverts the live preview to the pre-drag state without pushing.
TEST_F (ClipControllerTest, AbortRevertsLivePreviewWithoutPushing)
{
  auto * c = clip ();
  c->length ()->setTicks (4000.0);

  clip_controller->beginClipLoopPointsDrag ();
  clip_controller->updateClipLoopPointsDrag (300.0, 0.0, 4000.0);
  ASSERT_DOUBLE_EQ (c->clipStartPosition ()->ticks (), 300.0);

  clip_controller->abortClipLoopPointsDrag ();

  EXPECT_EQ (undo_stack->count (), 0);
  EXPECT_DOUBLE_EQ (c->clipStartPosition ()->ticks (), 0.0);
  EXPECT_TRUE (c->trackBounds ());
}

// A drag ending on the default range re-engages trackBounds.
TEST_F (ClipControllerTest, DefaultRangeReEngagesTrackBounds)
{
  auto * c = clip ();
  c->length ()->setTicks (4000.0);
  // Start from a custom (non-default) state.
  c->set_loop_range (
    dsp::ContentTick{ units::ticks (100.0) },
    dsp::ContentTick{ units::ticks (0.0) },
    dsp::ContentTick{ units::ticks (4000.0) });
  ASSERT_FALSE (c->trackBounds ());

  clip_controller->beginClipLoopPointsDrag ();
  clip_controller->updateClipLoopPointsDrag (0.0, 0.0, 4000.0);
  clip_controller->endClipLoopPointsDrag ();

  EXPECT_TRUE (c->trackBounds ());
}

// Setting a new clip mid-drag finalizes the old clip's gesture before
// switching (the old clip is still valid at that point).
TEST_F (ClipControllerTest, SetClipMidDragFinalizesOldGesture)
{
  auto * c = clip ();
  c->length ()->setTicks (4000.0);

  clip_controller->beginClipLoopPointsDrag ();
  clip_controller->updateClipLoopPointsDrag (250.0, 0.0, 4000.0);
  ASSERT_EQ (undo_stack->count (), 0);

  // Switch away mid-drag.
  clip_controller->setClip (nullptr);

  EXPECT_EQ (undo_stack->count (), 1);
  EXPECT_DOUBLE_EQ (c->clipStartPosition ()->ticks (), 250.0);
  EXPECT_EQ (clip_controller->clip (), nullptr);
}

// Committing a drag against a clip with no live owner refuses cleanly and
// leaves the clip at its pre-drag state.
TEST_F (ClipControllerTest, RefusedCommitRevertsToPreDragState)
{
  auto orphan_ref =
    project_->arrangerObjectFactory ()
      ->get_builder<structure::arrangement::MidiClip> ()
      .build_in_registry ();
  auto * orphan = orphan_ref.get_object_as<structure::arrangement::MidiClip> ();
  orphan->length ()->setTicks (4000.0);

  clip_controller->setClip (orphan);
  const auto rev_before = undo_stack->revision ();

  clip_controller->beginClipLoopPointsDrag ();
  clip_controller->updateClipLoopPointsDrag (300.0, 0.0, 4000.0);
  ASSERT_DOUBLE_EQ (orphan->clipStartPosition ()->ticks (), 300.0);
  clip_controller->endClipLoopPointsDrag ();

  EXPECT_EQ (undo_stack->count (), 0);
  EXPECT_EQ (undo_stack->revision (), rev_before);
  EXPECT_DOUBLE_EQ (orphan->clipStartPosition ()->ticks (), 0.0);
  EXPECT_TRUE (orphan->trackBounds ());
}

} // namespace zrythm::frontends::gui
