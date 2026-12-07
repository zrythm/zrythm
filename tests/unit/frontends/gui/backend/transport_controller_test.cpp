// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "bootstrap/session.h"
#include "dsp/tick_types.h"
#include "dsp/transport.h"
#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/project_session.h"
#include "frontends/gui/backend/transport_controller.h"
#include "services/clipboard.h"
#include "structure/project/project.h"
#include "utils/qt.h"
#include "utils/units.h"

#include "helpers/project_fixture.h"

#include "operations/operation_environment.h"
#include <gtest/gtest.h>

namespace zrythm::frontends::gui
{

/**
 * A session over a new project. The timeline snap grid of the session
 * snaps to quarter notes, which are 960 ticks.
 */
class TransportControllerTest : public test_helpers::ProjectTestFixture
{
protected:
  void SetUp () override
  {
    ProjectTestFixture::SetUp ();
    clipboard_ = utils::make_qobject_unique<services::Clipboard> ();
    center_ = utils::make_qobject_unique<NotificationCenter> ();
    auto project = create_minimal_project_without_recording_callback ();
    utils::QObjectUniquePtr<structure::project::Project> project_ptr (
      project.release ());
    session_ = utils::make_qobject_unique<ProjectSession> (
      *app_settings_, *clipboard_, app_registry_, std::move (project_ptr),
      *center_, operations::QuitRequest{},
      bootstrap::Session::ProjectLoadRequest{});
  }

  /** The transport of the session's project. */
  dsp::Transport * transport () const
  {
    return session_->project ()->getTransport ();
  }

  // declared before the session so that they outlive it
  utils::ObjectRegistry                        app_registry_;
  utils::QObjectUniquePtr<services::Clipboard> clipboard_;
  utils::QObjectUniquePtr<NotificationCenter>  center_;
  utils::QObjectUniquePtr<ProjectSession>      session_;
};

// Test backward/forward movement
TEST_F (TransportControllerTest, BackwardForwardMovement)
{
  // Move to a position first
  const double start_ticks = 3840.0; // 4 beats
  transport ()->move_playhead (
    dsp::TimelineTick{ units::ticks (start_ticks) }, true);

  // Test backward movement
  const double current_pos = transport ()->playhead ()->ticks ();
  session_->transportController ()->moveBackward ();
  EXPECT_LT (transport ()->playhead ()->ticks (), current_pos);

  // Test forward movement
  session_->transportController ()->moveForward ();
  EXPECT_GE (transport ()->playhead ()->ticks (), current_pos);
}

// Test backward movement from beginning
TEST_F (TransportControllerTest, BackwardFromBeginning)
{
  // Start at position 0
  transport ()->move_playhead (dsp::TimelineTick{ units::ticks (0.0) }, true);

  // Should not go negative
  session_->transportController ()->moveBackward ();
  EXPECT_GE (transport ()->playhead ()->ticks (), 0.0);
}

// Test forward movement snaps to grid
TEST_F (TransportControllerTest, ForwardSnapsToGrid)
{
  // Move to a position that's not on the snap grid
  const double off_grid_ticks = 100.0; // Not on quarter note boundary
  transport ()->move_playhead (
    dsp::TimelineTick{ units::ticks (off_grid_ticks) }, true);

  // Forward movement should snap to next grid point
  session_->transportController ()->moveForward ();
  EXPECT_GT (transport ()->playhead ()->ticks (), off_grid_ticks);
}

// Test backward movement snaps to grid
TEST_F (TransportControllerTest, BackwardSnapsToGrid)
{
  // Move to a position that's not on the snap grid
  const double off_grid_ticks = 3850.0; // Not on quarter note boundary
  transport ()->move_playhead (
    dsp::TimelineTick{ units::ticks (off_grid_ticks) }, true);

  // Backward movement should snap to previous grid point
  session_->transportController ()->moveBackward ();
  EXPECT_LT (transport ()->playhead ()->ticks (), off_grid_ticks);
}

// Test repeated forward movement
TEST_F (TransportControllerTest, RepeatedForwardMovement)
{
  transport ()->move_playhead (dsp::TimelineTick{ units::ticks (0.0) }, true);

  double prev_pos = transport ()->playhead ()->ticks ();
  for (int i = 0; i < 5; ++i)
    {
      session_->transportController ()->moveForward ();
      EXPECT_GT (transport ()->playhead ()->ticks (), prev_pos);
      prev_pos = transport ()->playhead ()->ticks ();
    }
}

// Test repeated backward movement
TEST_F (TransportControllerTest, RepeatedBackwardMovement)
{
  // Start at a higher position
  const double start_ticks = 9600.0; // 10 beats
  transport ()->move_playhead (
    dsp::TimelineTick{ units::ticks (start_ticks) }, true);

  double prev_pos = transport ()->playhead ()->ticks ();
  for (int i = 0; i < 5; ++i)
    {
      session_->transportController ()->moveBackward ();
      EXPECT_LT (transport ()->playhead ()->ticks (), prev_pos);
      prev_pos = transport ()->playhead ()->ticks ();
    }
}

// Each seek also sets the cue point to the position the playhead moves
// to
TEST_F (TransportControllerTest, SeeksSetTheCuePointToTheNewPosition)
{
  transport ()->move_playhead (
    dsp::TimelineTick{ units::ticks (3840.0) }, false);
  ASSERT_DOUBLE_EQ (transport ()->cuePosition ()->ticks (), 0.0);

  // the playhead is on a snap point, so it moves to the point before
  // that one
  session_->transportController ()->moveBackward ();

  // the playhead position is stored in samples, so it carries a sub-tick
  // error
  EXPECT_NEAR (transport ()->playhead ()->ticks (), 2880.0, 0.5);
  EXPECT_DOUBLE_EQ (transport ()->cuePosition ()->ticks (), 2880.0);
}

// A seek while the transport records leaves the playhead and the cue
// point where they are
TEST_F (TransportControllerTest, SeeksWhileRecordingLeaveThePlayheadWhereItIs)
{
  transport ()->move_playhead (dsp::TimelineTick{ units::ticks (3840.0) }, true);
  transport ()->setRecordEnabled (true);
  transport ()->set_play_state (dsp::Transport::PlayState::Rolling);
  ASSERT_TRUE (transport ()->isRecordingActive ());

  session_->transportController ()->moveBackward ();
  session_->transportController ()->moveForward ();

  // the playhead position is stored in samples, so it carries a
  // sub-tick error
  EXPECT_NEAR (transport ()->playhead ()->ticks (), 3840.0, 0.5);
  EXPECT_DOUBLE_EQ (transport ()->cuePosition ()->ticks (), 3840.0);
}

// moveTo moves the playhead to the given position and leaves the cue
// point where it is
TEST_F (TransportControllerTest, MoveToMovesThePlayheadAndLeavesTheCuePoint)
{
  session_->transportController ()->moveTo (3840.0, false);

  // the playhead position is stored in samples, so it carries a
  // sub-tick error
  EXPECT_NEAR (transport ()->playhead ()->ticks (), 3840.0, 0.5);
  EXPECT_DOUBLE_EQ (transport ()->cuePosition ()->ticks (), 0.0);
}

// moveTo also moves the cue point when asked to
TEST_F (TransportControllerTest, MoveToMovesTheCuePointWhenAsked)
{
  session_->transportController ()->moveTo (3840.0, true);

  EXPECT_NEAR (transport ()->playhead ()->ticks (), 3840.0, 0.5);
  EXPECT_DOUBLE_EQ (transport ()->cuePosition ()->ticks (), 3840.0);
}

// A position before the start of the timeline is refused, and the
// playhead and the cue point stay where they are
TEST_F (TransportControllerTest, MoveToRefusesAPositionBeforeTheTimeline)
{
  transport ()->move_playhead (
    dsp::TimelineTick{ units::ticks (1920.0) }, false);

  session_->transportController ()->moveTo (-1.0, true);

  EXPECT_NEAR (transport ()->playhead ()->ticks (), 1920.0, 0.5);
  EXPECT_DOUBLE_EQ (transport ()->cuePosition ()->ticks (), 0.0);
}

// A move while the transport records leaves the playhead and the cue
// point where they are
TEST_F (TransportControllerTest, MoveToWhileRecordingLeavesThePlayheadWhereItIs)
{
  transport ()->move_playhead (dsp::TimelineTick{ units::ticks (3840.0) }, true);
  transport ()->setRecordEnabled (true);
  transport ()->set_play_state (dsp::Transport::PlayState::Rolling);
  ASSERT_TRUE (transport ()->isRecordingActive ());

  session_->transportController ()->moveTo (1920.0, true);

  // the playhead position is stored in samples, so it carries a
  // sub-tick error
  EXPECT_NEAR (transport ()->playhead ()->ticks (), 3840.0, 0.5);
  EXPECT_DOUBLE_EQ (transport ()->cuePosition ()->ticks (), 3840.0);
}

// play requests a roll
TEST_F (TransportControllerTest, PlayRequestsRoll)
{
  session_->transportController ()->play ();

  EXPECT_EQ (
    transport ()->playState (), dsp::Transport::PlayState::RollRequested);
}

// pause requests a pause
TEST_F (TransportControllerTest, PauseRequestsPause)
{
  session_->transportController ()->pause ();

  EXPECT_EQ (
    transport ()->playState (), dsp::Transport::PlayState::PauseRequested);
}

} // namespace zrythm::frontends::gui
