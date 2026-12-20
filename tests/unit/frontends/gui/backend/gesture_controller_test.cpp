// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <memory>
#include <string>
#include <string_view>

#include "frontends/gui/backend/gesture_controller.h"
#include "structure/project/project.h"
#include "structure/tracks/audio_track.h"
#include "undo/undo_stack.h"
#include "utils/composite_object_registry.h"
#include "utils/object_registry.h"
#include "utils/refusal.h"
#include "utils/utf8_string.h"

#include <QPromise>
#include <QSignalSpy>
#include <QString>

#include "helpers/job_helpers.h"
#include "helpers/mock_undo_stack.h"
#include "helpers/project_fixture.h"

#include "operations/builtin_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include "operations/track_operations.h"
#include "operations/transaction_operations.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::frontends::gui
{

class GestureControllerTest : public test_helpers::ProjectTestFixture
{
protected:
  void SetUp () override
  {
    ProjectTestFixture::SetUp ();
    project_ = create_minimal_project ();
    undo_stack_ = test_helpers::create_mock_undo_stack ();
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
      *project_->clipLauncher ()->scenes ());
    dispatcher_ = std::make_unique<operations::OperationDispatcher> (
      operation_registry_, *environment_);
    // The dispatcher of the GUI names the GUI
    dispatcher_->set_caller (operations::make_caller ("the GUI of the test"));
    gestures_ = std::make_unique<GestureController> (*dispatcher_);

    auto track_ref = project_->track_factory_->create_empty_track<
      structure::tracks::AudioTrack> ();
    track_ = track_ref.get_object_as<structure::tracks::AudioTrack> ();
    project_->tracklist ()->collection ()->add_track (track_ref);
    track_->setName ("Original");
  }

  void TearDown () override
  {
    gestures_.reset ();
    dispatcher_.reset ();
    environment_.reset ();
    composite_registry_.reset ();
    undo_stack_.reset ();
    project_.reset ();
    ProjectTestFixture::TearDown ();
  }

  /** Renames the track of the fixture to @p name through the
   * dispatcher. */
  operations::OperationReport rename (std::string_view name)
  {
    return dispatcher_->invoke (
      operations::track_set_name_operation (), track_,
      utils::Utf8String::from_utf8_encoded_string (name));
  }

  /** Begins a transaction as @p caller through dispatch() and returns
   * its id, or an empty id when the begin was refused. */
  std::string begin_transaction_as (const operations::CallerId &caller)
  {
    const auto report = dispatcher_->dispatch (
      operations::kTransactionBeginId, nlohmann::json::object (),
      operations::DispatchOptions{
        .expected_revision = std::nullopt, .caller = caller });
    EXPECT_TRUE (report.applied ()) << report.message;
    return report.applied () ? report.result.at ("id").get<std::string> () : "";
  }

  /** Commits the transaction with the id @p id as @p caller. */
  void
  commit_transaction (std::string_view id, const operations::CallerId &caller)
  {
    const auto report = dispatcher_->dispatch (
      operations::kTransactionCommitId,
      {
        { "id", std::string (id) }
    },
      operations::DispatchOptions{
        .expected_revision = std::nullopt, .caller = caller });
    EXPECT_TRUE (report.applied ()) << report.message;
  }

  structure::tracks::AudioTrack * track () const { return track_; }

  std::unique_ptr<structure::project::Project>      project_;
  utils::ObjectRegistry                             app_registry_;
  std::unique_ptr<utils::CompositeObjectRegistry>   composite_registry_;
  std::unique_ptr<undo::UndoStack>                  undo_stack_;
  operations::OperationRegistry                     operation_registry_;
  std::unique_ptr<operations::OperationEnvironment> environment_;
  std::unique_ptr<operations::OperationDispatcher>  dispatcher_;
  std::unique_ptr<GestureController>                gestures_;
  structure::tracks::AudioTrack *                   track_{};
};

// A gesture is a transaction of the caller of the dispatcher: its edits
// pass, and the commit makes them one undo step named after the gesture
TEST_F (GestureControllerTest, BeginAndEndGroupTheEditsAsOneUndoStep)
{
  QSignalSpy changed (gestures_.get (), &GestureController::openGestureChanged);
  const auto id = gestures_->beginGesture (QStringLiteral ("Move Objects"));
  ASSERT_FALSE (id.isEmpty ());
  EXPECT_EQ (gestures_->openGesture (), id);
  EXPECT_EQ (changed.size (), 1);
  ASSERT_TRUE (environment_->transactions ().open ().has_value ());
  EXPECT_EQ (
    environment_->transactions ().open ()->owner.name, "the GUI of the test");

  ASSERT_TRUE (rename ("First").applied ());
  ASSERT_TRUE (rename ("Second").applied ());
  EXPECT_FALSE (undo_stack_->canUndo ());

  EXPECT_TRUE (gestures_->commitGesture (id));
  EXPECT_TRUE (gestures_->openGesture ().isEmpty ());
  EXPECT_EQ (changed.size (), 2);
  EXPECT_FALSE (undo_stack_->macroActive ());
  ASSERT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QStringLiteral ("Move Objects"));
  EXPECT_TRUE (undo_stack_->undo ());
  EXPECT_EQ (track ()->name (), QString ("Original"));
}

// The abort of a gesture reverts its edits and leaves no undo step
TEST_F (GestureControllerTest, AbortRevertsTheEditsOfTheGesture)
{
  const auto id = gestures_->beginGesture (QStringLiteral ("Erase Objects"));
  ASSERT_FALSE (id.isEmpty ());
  ASSERT_TRUE (rename ("Changed").applied ());

  EXPECT_TRUE (gestures_->abortGesture (id));

  EXPECT_TRUE (gestures_->openGesture ().isEmpty ());
  EXPECT_EQ (track ()->name (), QString ("Original"));
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_FALSE (undo_stack_->canUndo ());
}

// commitGesture() and abortGesture() end nothing for an empty id and
// for the id of a gesture that is not open
TEST_F (GestureControllerTest, EndIgnoresAGestureThatIsNotOpen)
{
  EXPECT_FALSE (gestures_->commitGesture (QString ()));
  EXPECT_FALSE (gestures_->abortGesture (QStringLiteral ("no-such-gesture")));

  const auto id = gestures_->beginGesture (QStringLiteral ("Paint Objects"));
  ASSERT_FALSE (id.isEmpty ());
  EXPECT_TRUE (gestures_->commitGesture (id));
  EXPECT_FALSE (gestures_->commitGesture (id));
  EXPECT_FALSE (gestures_->abortGesture (id));
  // A gesture that got no command adds no undo entry
  EXPECT_EQ (undo_stack_->count (), 0);
}

// A gesture that is still open when the next one begins is committed
TEST_F (GestureControllerTest, BeginCommitsTheGestureStillOpen)
{
  const auto first = gestures_->beginGesture (QStringLiteral ("Create Marker"));
  ASSERT_FALSE (first.isEmpty ());
  ASSERT_TRUE (rename ("In the first gesture").applied ());

  const auto second = gestures_->beginGesture (QStringLiteral ("Move Objects"));

  ASSERT_FALSE (second.isEmpty ());
  EXPECT_NE (second, first);
  EXPECT_EQ (gestures_->openGesture (), second);
  ASSERT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QStringLiteral ("Create Marker"));
  EXPECT_FALSE (gestures_->commitGesture (first));
  EXPECT_TRUE (gestures_->commitGesture (second));
  EXPECT_EQ (undo_stack_->count (), 1);
}

// The commit of the stack refuses while work of the gesture runs. A
// gesture that could not be committed when the next one begins stays
// open, and the next one gets no transaction.
TEST_F (GestureControllerTest, BeginKeepsAGestureWhoseCommitIsRefused)
{
  const auto first = gestures_->beginGesture (QStringLiteral ("Erase Objects"));
  ASSERT_FALSE (first.isEmpty ());
  ASSERT_TRUE (rename ("In the first gesture").applied ());
  QPromise<QString> promise;
  promise.start ();
  const auto job = environment_->jobs ().start (
    operations::OperationId{ "plugin", "add" }, operations::OperationReport{},
    promise.future (), [] (operations::OperationReport &) { },
    environment_->transactions ().open_id ());
  ASSERT_TRUE (environment_->jobs ().is_running_an_edit ());

  EXPECT_TRUE (
    gestures_->beginGesture (QStringLiteral ("Move Objects")).isEmpty ());

  EXPECT_EQ (gestures_->openGesture (), first);
  EXPECT_FALSE (undo_stack_->canUndo ());

  promise.addResult (QStringLiteral ("done"));
  promise.finish ();
  ASSERT_TRUE (test_helpers::wait_for_job_end (environment_->jobs (), job.id));
  EXPECT_TRUE (gestures_->commitGesture (first));
  ASSERT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QStringLiteral ("Erase Objects"));
}

// The undo stack opens no transaction inside a plain macro. A gesture
// that begins during a recording gets none, and its edits join the
// macro of the recording.
TEST_F (GestureControllerTest, BeginGetsNoTransactionInsideAPlainMacro)
{
  undo_stack_->beginMacro (QStringLiteral ("Record"));

  EXPECT_TRUE (
    gestures_->beginGesture (QStringLiteral ("Erase Objects")).isEmpty ());

  EXPECT_TRUE (gestures_->openGesture ().isEmpty ());
  EXPECT_FALSE (environment_->transactions ().open ().has_value ());
  ASSERT_TRUE (rename ("Inside the macro").applied ());
  EXPECT_FALSE (gestures_->commitGesture (QString ()));
  undo_stack_->endMacro ();
  ASSERT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QStringLiteral ("Record"));
}

// While a group of another caller is open, a gesture gets no
// transaction, and the edits of the GUI are refused
TEST_F (GestureControllerTest, BeginGetsNoTransactionInsideAGroupOfAnotherCaller)
{
  const auto client = operations::make_caller ("the MCP client 'test'");
  const auto transaction = begin_transaction_as (client);
  ASSERT_FALSE (transaction.empty ());

  EXPECT_TRUE (
    gestures_->beginGesture (QStringLiteral ("Move Objects")).isEmpty ());
  const auto report = rename ("Refused");

  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_EQ (track ()->name (), QString ("Original"));
  EXPECT_TRUE (gestures_->openGesture ().isEmpty ());
  commit_transaction (transaction, client);
}

// The completion of work that ends with an edit would push its commands
// inside a gesture. The gesture gets no transaction until the work
// ended.
TEST_F (
  GestureControllerTest,
  BeginGetsNoTransactionWhileWorkThatEndsWithAnEditRuns)
{
  QPromise<QString> promise;
  promise.start ();
  const auto job = environment_->jobs ().start (
    operations::OperationId{ "plugin", "add" }, operations::OperationReport{},
    promise.future (), [] (operations::OperationReport &) { });
  ASSERT_TRUE (environment_->jobs ().is_running_an_edit ());

  EXPECT_TRUE (
    gestures_->beginGesture (QStringLiteral ("Paint Objects")).isEmpty ());
  // The edits pass with no group open
  ASSERT_TRUE (rename ("Its own undo step").applied ());
  EXPECT_EQ (undo_stack_->count (), 1);

  promise.addResult (QStringLiteral ("done"));
  promise.finish ();
  ASSERT_TRUE (test_helpers::wait_for_job_end (environment_->jobs (), job.id));
  EXPECT_FALSE (
    gestures_->beginGesture (QStringLiteral ("Paint Objects")).isEmpty ());
}

// The tracker can end a gesture without commitGesture() or
// abortGesture(): a recording, the end of the session or the idle
// lease. The controller forgets the gesture, so ending it does
// nothing.
TEST_F (GestureControllerTest, ForgetsAGestureThatTheTrackerEnded)
{
  QSignalSpy changed (gestures_.get (), &GestureController::openGestureChanged);
  const auto id = gestures_->beginGesture (QStringLiteral ("Create Clip"));
  ASSERT_FALSE (id.isEmpty ());
  ASSERT_TRUE (rename ("Before the take").applied ());

  environment_->transactions ().commit_all ();

  EXPECT_TRUE (gestures_->openGesture ().isEmpty ());
  EXPECT_EQ (changed.size (), 2);
  EXPECT_FALSE (gestures_->commitGesture (id));
  ASSERT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QStringLiteral ("Create Clip"));
}

// A dispatcher whose host set no caller opens no gesture: a
// transaction belongs to the caller that begins it
TEST_F (GestureControllerTest, BeginNeedsACallerOfTheDispatcher)
{
  operations::OperationDispatcher nameless (operation_registry_, *environment_);
  GestureController               gestures_of_a_nameless_dispatcher (nameless);

  EXPECT_TRUE (
    gestures_of_a_nameless_dispatcher
      .beginGesture (QStringLiteral ("Move Objects"))
      .isEmpty ());
  EXPECT_FALSE (environment_->transactions ().open ().has_value ());
}

} // namespace zrythm::frontends::gui
