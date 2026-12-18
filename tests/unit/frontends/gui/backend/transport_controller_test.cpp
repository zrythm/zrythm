// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/tick_types.h"
#include "dsp/transport.h"
#include "frontends/gui/backend/project_session.h"
#include "frontends/gui/backend/transport_controller.h"
#include "structure/arrangement/tempo_object.h"
#include "structure/arrangement/tempo_object_manager.h"
#include "structure/arrangement/time_signature_object.h"
#include "structure/project/project.h"
#include "utils/qt.h"
#include "utils/units.h"

#include "operations/arranger_object_operations.h"
#include "operations/operation_dispatcher.h"
#include "unit/frontends/gui/backend/project_session_test.h"
#include <gtest/gtest.h>

namespace zrythm::frontends::gui
{

/**
 * The timeline snap grid of the session snaps to quarter notes, which are
 * 960 ticks.
 */
class TransportControllerTest : public ProjectSessionTestFixture
{
protected:
  void SetUp () override
  {
    ProjectSessionTestFixture::SetUp ();
    session_ = make_session ();
  }

  /** The transport of the session's project. */
  dsp::Transport * transport () const
  {
    return session_->project ()->getTransport ();
  }

  utils::QObjectUniquePtr<ProjectSession> session_;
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

// The base tempo and the base time signature of the tempo map are set
// through the tempo operations and undo with the history
TEST_F (TransportControllerTest, SetBaseTempoAndTimeSignatureEditTheTempoMap)
{
  auto *       tempo_map = session_->project ()->getTempoMap ();
  auto *       undo_stack = session_->undoStack ();
  const double before_bpm = tempo_map->baseBpm ();
  const int    count = undo_stack->count ();

  session_->transportController ()->setBaseBpm (140.0);
  EXPECT_DOUBLE_EQ (tempo_map->baseBpm (), 140.0);
  EXPECT_EQ (undo_stack->count (), count + 1);
  undo_stack->undo ();
  EXPECT_DOUBLE_EQ (tempo_map->baseBpm (), before_bpm);

  session_->transportController ()->setBaseTimeSignature (6, 8);
  EXPECT_EQ (tempo_map->baseTimeSignatureNumerator (), 6);
  EXPECT_EQ (tempo_map->baseTimeSignatureDenominator (), 8);
  EXPECT_EQ (undo_stack->count (), count + 1);
  undo_stack->undo ();
  EXPECT_EQ (tempo_map->baseTimeSignatureNumerator (), 4);
  EXPECT_EQ (tempo_map->baseTimeSignatureDenominator (), 4);

  // A denominator that is not a power of two changes nothing and pushes
  // no command
  const int before_invalid = undo_stack->count ();
  session_->transportController ()->setBaseTimeSignature (6, 5);
  EXPECT_EQ (tempo_map->baseTimeSignatureNumerator (), 4);
  EXPECT_EQ (tempo_map->baseTimeSignatureDenominator (), 4);
  EXPECT_EQ (undo_stack->count (), before_invalid);
}

// The tempo events of the tempo map are edited through the tempo
// operations and undo with the history
TEST_F (TransportControllerTest, SetTempoAndTimeSignatureEditTheTempoEvents)
{
  auto * undo_stack = session_->undoStack ();
  ASSERT_TRUE (
    session_->operationDispatcher ()
      ->invoke (
        operations::tempo_add_operation (),
        dsp::TimelineTick{ units::ticks (1920.0) }, 140.0,
        dsp::TempoEventWrapper::CurveType::Linear)
      .applied ());
  auto * tempo_event =
    session_->project ()
      ->tempoObjectManager ()
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::TempoObject>::get_children_view ()
      .front ();
  ASSERT_DOUBLE_EQ (tempo_event->tempo (), 140.0);
  ASSERT_EQ (tempo_event->curve (), dsp::TempoEventWrapper::CurveType::Linear);
  ASSERT_TRUE (
    session_->operationDispatcher ()
      ->invoke (
        operations::tempo_add_time_signature_operation (),
        dsp::TimelineTick{ units::ticks (3840.0) }, 4, 4)
      .applied ());
  auto * time_signature_event =
    session_->project ()
      ->tempoObjectManager ()
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::TimeSignatureObject>::get_children_view ()
      .front ();

  const int count = undo_stack->count ();
  session_->transportController ()->setTempo (tempo_event, 120.0);
  EXPECT_DOUBLE_EQ (tempo_event->tempo (), 120.0);
  EXPECT_EQ (undo_stack->count (), count + 1);
  undo_stack->undo ();
  EXPECT_DOUBLE_EQ (tempo_event->tempo (), 140.0);

  session_->transportController ()->setTempoCurve (
    tempo_event, dsp::TempoEventWrapper::CurveType::Constant);
  EXPECT_EQ (tempo_event->curve (), dsp::TempoEventWrapper::CurveType::Constant);
  undo_stack->undo ();
  EXPECT_EQ (tempo_event->curve (), dsp::TempoEventWrapper::CurveType::Linear);

  session_->transportController ()->setTimeSignature (
    time_signature_event, 6, 8);
  EXPECT_EQ (time_signature_event->numerator (), 6);
  EXPECT_EQ (time_signature_event->denominator (), 8);
  undo_stack->undo ();
  EXPECT_EQ (time_signature_event->numerator (), 4);
  EXPECT_EQ (time_signature_event->denominator (), 4);

  // A null event changes nothing and pushes no command
  const int before_null = undo_stack->count ();
  session_->transportController ()->setTempo (nullptr, 100.0);
  session_->transportController ()->setTempoCurve (
    nullptr, dsp::TempoEventWrapper::CurveType::Constant);
  session_->transportController ()->setTimeSignature (nullptr, 3, 4);
  EXPECT_EQ (undo_stack->count (), before_null);
}

} // namespace zrythm::frontends::gui
