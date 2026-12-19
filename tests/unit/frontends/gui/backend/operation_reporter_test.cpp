// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <memory>
#include <string>

#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/operation_reporter.h"
#include "undo/undo_stack.h"
#include "utils/qt.h"

#include "helpers/scoped_qcoreapplication.h"

#include "unit/frontends/gui/backend/operation_reporter_test.h"
#include <gtest/gtest.h>

namespace zrythm::frontends::gui
{

class OperationReporterTest
    : public test_helpers::ScopedQCoreApplication,
      public ::testing::Test
{
protected:
  void SetUp () override
  {
    undo_stack_ = std::make_unique<undo::UndoStack> ([] (auto action, bool) {
      action ();
    });
    harness_ = std::make_unique<OperationReporterHarness> (*undo_stack_);
    reporter_ = harness_->reporter ();
  }

  void TearDown () override
  {
    harness_.reset ();
    undo_stack_.reset ();
  }

  /** A refused report whose message is @p message. */
  static operations::OperationReport refused (std::string message)
  {
    operations::OperationReport report;
    report.status = operations::OperationStatus::Refused;
    report.message = std::move (message);
    return report;
  }

  /** A report of a call that failed, with the message @p message. */
  static operations::OperationReport failed (std::string message)
  {
    operations::OperationReport report;
    report.message = std::move (message);
    return report;
  }

  /** A report of a call that applied. */
  static operations::OperationReport applied ()
  {
    operations::OperationReport report;
    report.status = operations::OperationStatus::Applied;
    return report;
  }

  std::unique_ptr<undo::UndoStack>          undo_stack_;
  std::unique_ptr<OperationReporterHarness> harness_;
  OperationReporter *                       reporter_{};
};

// A refused command is posted as an error that carries the reason
TEST_F (OperationReporterTest, ReportPostsARefusedCommandAsAnError)
{
  reporter_->report ("Removing objects", refused ("the object is required"));

  const auto posted = harness_->posted ();
  ASSERT_EQ (posted.size (), 1u);
  EXPECT_EQ (posted.front ()->severity (), Notification::Error);
  EXPECT_EQ (
    posted.front ()->title (), QStringLiteral ("Cannot Perform Operation"));
  EXPECT_EQ (
    posted.front ()->detail (), QStringLiteral ("the object is required"));
}

// A failed command is posted like a refused one
TEST_F (OperationReporterTest, ReportPostsAFailedCommand)
{
  reporter_->report ("Removing objects", failed ("the engine is busy"));

  const auto posted = harness_->posted ();
  ASSERT_EQ (posted.size (), 1u);
  EXPECT_EQ (posted.front ()->severity (), Notification::Error);
  EXPECT_EQ (posted.front ()->detail (), QStringLiteral ("the engine is busy"));
}

// A command the shell refused before an operation ran is posted with
// its reason
TEST_F (OperationReporterTest, ReportPostsACommandRefusedBeforeTheOperation)
{
  reporter_->report ("Applying the MIDI function", QStringLiteral ("No notes"));

  const auto posted = harness_->posted ();
  ASSERT_EQ (posted.size (), 1u);
  EXPECT_EQ (posted.front ()->severity (), Notification::Error);
  EXPECT_EQ (posted.front ()->detail (), QStringLiteral ("No notes"));
}

// Each refused command outside a macro is posted
TEST_F (OperationReporterTest, ReportPostsEachCommandOutsideAMacro)
{
  reporter_->report ("Removing objects", refused ("first"));
  reporter_->report ("Cutting objects", refused ("second"));

  const auto posted = harness_->posted ();
  ASSERT_EQ (posted.size (), 2u);
  EXPECT_EQ (posted.front ()->detail (), QStringLiteral ("first"));
  EXPECT_EQ (posted.back ()->detail (), QStringLiteral ("second"));
}

// The calls of one gesture post one message: inside an open undo macro
// only the first refused command is posted
TEST_F (OperationReporterTest, ReportPostsOneCommandInsideAnOpenMacro)
{
  undo_stack_->beginMacro (QStringLiteral ("Erase"));

  reporter_->report ("Removing objects", refused ("first"));
  reporter_->report ("Removing objects", refused ("second"));

  EXPECT_EQ (harness_->posted ().size (), 1u);

  undo_stack_->endMacro ();

  reporter_->report ("Removing objects", refused ("third"));
  EXPECT_EQ (harness_->posted ().size (), 2u);
}

// A macro that received no command also ends the group
TEST_F (OperationReporterTest, ReportPostsAgainAfterAnEmptyMacroEnded)
{
  undo_stack_->beginMacro (QStringLiteral ("Erase"));
  reporter_->report ("Removing objects", refused ("first"));
  undo_stack_->endMacro ();

  reporter_->report ("Removing objects", refused ("second"));

  EXPECT_EQ (harness_->posted ().size (), 2u);
}

// An edit that did not apply is not posted
TEST_F (OperationReporterTest, LogDoesNotPost)
{
  reporter_->log ("Moving objects", refused ("the position is out of range"));
  reporter_->log ("Resizing objects", failed ("the engine is busy"));

  EXPECT_TRUE (harness_->posted ().empty ());
}

// A call that applied posts nothing
TEST_F (OperationReporterTest, ReportIgnoresACallThatApplied)
{
  reporter_->report ("Removing objects", applied ());

  EXPECT_TRUE (harness_->posted ().empty ());
}

// An edit that applied posts nothing
TEST_F (OperationReporterTest, LogIgnoresAnEditThatApplied)
{
  reporter_->log ("Moving objects", applied ());

  EXPECT_TRUE (harness_->posted ().empty ());
}

// A paste that changed content is posted as a warning
TEST_F (OperationReporterTest, ModifiedPasteIsPostedAsAWarning)
{
  reporter_->report_modified_paste (QStringLiteral ("2 audio items dropped"));

  const auto posted = harness_->posted ();
  ASSERT_EQ (posted.size (), 1u);
  EXPECT_EQ (posted.front ()->severity (), Notification::Warning);
  EXPECT_EQ (
    posted.front ()->title (), QStringLiteral ("Pasted Content Modified"));
  EXPECT_EQ (
    posted.front ()->detail (), QStringLiteral ("2 audio items dropped"));
}

// A plugin that was not added is posted with its name and the reason
TEST_F (OperationReporterTest, PluginNotAddedIsPostedWithItsName)
{
  reporter_->report_plugin_not_added (
    QStringLiteral ("Test Effect"), QStringLiteral ("not installed"));

  const auto posted = harness_->posted ();
  ASSERT_EQ (posted.size (), 1u);
  EXPECT_EQ (posted.front ()->severity (), Notification::Error);
  EXPECT_EQ (posted.front ()->title (), QStringLiteral ("Plugin Not Added"));
  EXPECT_TRUE (
    posted.front ()->detail ().contains (QStringLiteral ("Test Effect")));
  EXPECT_TRUE (
    posted.front ()->detail ().contains (QStringLiteral ("not installed")));
}

// A file that was not imported is posted with its path and the reason
TEST_F (OperationReporterTest, FailedImportIsPostedWithTheFilePath)
{
  reporter_->report_failed_import (
    QStringLiteral ("/tmp/a.wav"), QStringLiteral ("unsupported format"));

  const auto posted = harness_->posted ();
  ASSERT_EQ (posted.size (), 1u);
  EXPECT_EQ (posted.front ()->severity (), Notification::Error);
  EXPECT_EQ (posted.front ()->title (), QStringLiteral ("Cannot Import File"));
  EXPECT_EQ (
    posted.front ()->detail (),
    QStringLiteral ("/tmp/a.wav\nunsupported format"));
}

// A report after the notification center is gone is dropped
TEST_F (OperationReporterTest, AReportAfterTheCenterIsGoneIsDropped)
{
  auto center = utils::make_qobject_unique<NotificationCenter> ();
  auto reporter =
    utils::make_qobject_unique<OperationReporter> (*undo_stack_, *center);
  const auto undo_count = undo_stack_->count ();
  center.reset ();

  reporter->report ("Removing objects", refused ("first"));
  reporter->report ("Removing objects", QStringLiteral ("second"));
  reporter->report_modified_paste (QStringLiteral ("2 audio items dropped"));
  reporter->report_plugin_not_added (
    QStringLiteral ("Test Effect"), QStringLiteral ("not installed"));
  reporter->report_failed_import (
    QStringLiteral ("/tmp/a.wav"), QStringLiteral ("unsupported format"));

  EXPECT_EQ (undo_stack_->count (), undo_count);
}

} // namespace zrythm::frontends::gui
