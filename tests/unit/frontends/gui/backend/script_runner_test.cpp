// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <ranges>
#include <string>
#include <string_view>

#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/project_session.h"
#include "frontends/gui/backend/script_runner.h"
#include "frontends/scripting/script_service.h"
#include "services/clipboard.h"
#include "utils/io_utils.h"
#include "utils/logger.h"
#include "utils/object_registry.h"
#include "utils/qt.h"
#include "utils/utf8_string.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>

#include "helpers/project_fixture.h"

#include <gtest/gtest.h>

namespace zrythm::frontends::gui
{

class ScriptRunnerTest : public test_helpers::ProjectTestFixture
{
protected:
  void SetUp () override
  {
    ProjectTestFixture::SetUp ();
    script_dir_ = utils::io::make_tmp_dir ();
    center_ = utils::make_qobject_unique<NotificationCenter> ();
    service_ = std::make_unique<frontends::scripting::ScriptService> ();
    clipboard_ = utils::make_qobject_unique<services::Clipboard> ();
    auto project = create_minimal_project_without_recording_callback ();
    utils::QObjectUniquePtr<structure::project::Project> project_ptr (
      project.release ());
    runner_ = utils::make_qobject_unique<ScriptRunner> (*service_, *center_);
    session_ = utils::make_qobject_unique<ProjectSession> (
      *app_settings_, *clipboard_, app_registry_, std::move (project_ptr),
      *center_, operations::QuitRequest{},
      bootstrap::Session::ProjectLoadRequest{});
  }

  /**
   * Writes @p source to the file @p name in the script directory and
   * returns the path of the file.
   */
  std::filesystem::path
  script_file (std::string_view name, std::string_view source) const
  {
    const auto file =
      utils::Utf8String::from_qstring (script_dir_->path ()).to_path ()
      / utils::Utf8String::from_utf8_encoded_string (name).to_path ();
    utils::io::set_file_contents (
      file, utils::Utf8String::from_utf8_encoded_string (source));
    return file;
  }

  /** Writes the script and returns the URL of its file. */
  QUrl write_script (std::string_view name, std::string_view source) const
  {
    return QUrl::fromLocalFile (
      utils::Utf8String::from_path (script_file (name, source)).to_qstring ());
  }

  /** The notification at @p row of the history, which lists the newest
   * notification first. */
  const Notification * posted_at (std::size_t row) const
  {
    return center_->history ()->entries ()[row];
  }

  /** The title of the notification at @p row of the history. */
  std::string posted_title (std::size_t row) const
  {
    return std::string (
      utils::Utf8String::from_qstring (posted_at (row)->title ()).view ());
  }

  /** The detail of the notification at @p row of the history. */
  std::string posted_detail (std::size_t row) const
  {
    return std::string (
      utils::Utf8String::from_qstring (posted_at (row)->detail ()).view ());
  }

  std::unique_ptr<QTemporaryDir>                       script_dir_;
  utils::QObjectUniquePtr<NotificationCenter>          center_;
  std::unique_ptr<frontends::scripting::ScriptService> service_;
  utils::QObjectUniquePtr<services::Clipboard>         clipboard_;
  // declared before the session so that it outlives it
  utils::ObjectRegistry                   app_registry_;
  utils::QObjectUniquePtr<ScriptRunner>   runner_;
  utils::QObjectUniquePtr<ProjectSession> session_;
};

// Each run posts one notification that says how the script ended, and
// the script becomes the last script
TEST_F (ScriptRunnerTest, RunFileShowsTheOutcomeAndRemembersTheScript)
{
  QSignalSpy posted (center_.get (), &NotificationCenter::notificationPosted);
  QSignalSpy remembered (runner_.get (), &ScriptRunner::lastScriptChanged);
  EXPECT_TRUE (runner_->lastScript ().isEmpty ());
  EXPECT_FALSE (runner_->hasLastScript ());
  EXPECT_TRUE (remembered.empty ());

  // a script that calls an operation of the session
  const auto notify_url = write_script (
    "notify.js", "zrythm.app.notify ({ message: \"from the script\" });");
  runner_->runFile (session_->operationDispatcher (), notify_url);
  EXPECT_EQ (runner_->lastScript (), notify_url);
  EXPECT_TRUE (runner_->hasLastScript ());
  EXPECT_EQ (remembered.size (), 1);
  // the message of the script reached the center through the session,
  // and the newest notification reports the run
  ASSERT_EQ (posted.size (), 2);
  EXPECT_EQ (posted_title (0), "Script Finished");
  EXPECT_EQ (posted_at (0)->severity (), Notification::Info);
  EXPECT_NE (posted_detail (0).find ("ran to its end"), std::string::npos);
  EXPECT_NE (posted_detail (0).find ("notify.js"), std::string::npos);
  EXPECT_EQ (posted_title (1), "from the script");

  // a script that throws
  const auto throws_url =
    write_script ("throws.js", "throw new Error (\"boom\");");
  runner_->runFile (session_->operationDispatcher (), throws_url);
  EXPECT_EQ (runner_->lastScript (), throws_url);
  EXPECT_EQ (remembered.size (), 2);
  ASSERT_EQ (posted.size (), 3);
  EXPECT_EQ (posted_at (0)->severity (), Notification::Error);
  EXPECT_EQ (posted_title (0), "Script Failed");
  EXPECT_NE (posted_detail (0).find ("line 1"), std::string::npos);
  EXPECT_NE (posted_detail (0).find ("boom"), std::string::npos);

  // a file that does not exist
  const auto missing_url = QUrl::fromLocalFile (
    utils::Utf8String::from_qstring (script_dir_->path ()).to_qstring ()
    + "/missing.js");
  runner_->runFile (session_->operationDispatcher (), missing_url);
  EXPECT_EQ (runner_->lastScript (), missing_url);
  EXPECT_EQ (remembered.size (), 3);
  ASSERT_EQ (posted.size (), 4);
  EXPECT_EQ (posted_at (0)->severity (), Notification::Error);
  EXPECT_EQ (posted_title (0), "Script File Not Read");
  EXPECT_NE (posted_detail (0).find ("missing.js"), std::string::npos);
}

// A run of a path returns how the script ended, and the script becomes
// the last script
TEST_F (ScriptRunnerTest, RunFileOfAPathReturnsTheOutcome)
{
  auto      &dispatcher = *session_->operationDispatcher ();
  const auto url_of = [] (const std::filesystem::path &file) {
    return QUrl::fromLocalFile (
      utils::Utf8String::from_path (file).to_qstring ());
  };

  const auto notify_file = script_file (
    "notify.js", "zrythm.app.notify ({ message: \"from the script\" });");
  const auto completed = runner_->runFile (dispatcher, notify_file);
  EXPECT_EQ (completed.outcome, frontends::scripting::ScriptOutcome::Completed);
  EXPECT_EQ (runner_->lastScript (), url_of (notify_file));

  const auto failed = runner_->runFile (
    dispatcher, script_file ("throws.js", "throw new Error (\"boom\");"));
  EXPECT_EQ (failed.outcome, frontends::scripting::ScriptOutcome::Failed);
  EXPECT_EQ (failed.line, 1);

  const auto not_read = runner_->runFile (
    dispatcher,
    utils::Utf8String::from_qstring (script_dir_->path ()).to_path ()
      / "missing.js");
  EXPECT_EQ (not_read.outcome, frontends::scripting::ScriptOutcome::NotRead);
}

// A script that does not end is stopped at the timeout of the service,
// and the run says so
TEST_F (ScriptRunnerTest, AScriptThatDoesNotEndIsStoppedAndReported)
{
  service_->set_timeout (std::chrono::milliseconds{ 200 });
  QSignalSpy posted (center_.get (), &NotificationCenter::notificationPosted);

  runner_->runFile (
    session_->operationDispatcher (),
    write_script ("endless.js", "while (true) {}"));

  ASSERT_EQ (posted.size (), 1);
  EXPECT_EQ (posted_at (0)->severity (), Notification::Warning);
  EXPECT_EQ (posted_title (0), "Script Stopped");
  EXPECT_NE (posted_detail (0).find ("stopped"), std::string::npos);
}

// A run without a dispatcher or without a local file runs nothing and
// leaves the last script alone
TEST_F (ScriptRunnerTest, RunFileNeedsADispatcherAndALocalFile)
{
  utils::init_test_logging ();
  QSignalSpy posted (center_.get (), &NotificationCenter::notificationPosted);
  QSignalSpy remembered (runner_.get (), &ScriptRunner::lastScriptChanged);

  runner_->runFile (nullptr, QUrl::fromLocalFile ("/nowhere/script.js"));
  runner_->runFile (session_->operationDispatcher (), QUrl ());
  runner_->runFile (
    session_->operationDispatcher (), QUrl ("https://example.com/script.js"));

  EXPECT_TRUE (posted.empty ());
  EXPECT_TRUE (runner_->lastScript ().isEmpty ());
  EXPECT_FALSE (runner_->hasLastScript ());
  EXPECT_TRUE (remembered.empty ());

  const auto entries = utils::get_last_log_entries (10);
  const auto warned = [&entries] (std::string_view needle) {
    return std::ranges::any_of (entries, [needle] (const auto &entry) {
      return entry.str ().find (needle) != std::string::npos;
    });
  };
  EXPECT_TRUE (warned ("A script needs the operation dispatcher of a session"));
  EXPECT_TRUE (warned ("A script needs the URL of a local file"));
}

} // namespace zrythm::frontends::gui
