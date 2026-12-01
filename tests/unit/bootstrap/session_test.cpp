// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <fstream>

#include "bootstrap/session.h"
#include "frontends/mcp/mcp_endpoint.h"
#include "utils/object_registry.h"
#include "utils/qfuture_outcome.h"
#include "utils/qt.h"
#include "utils/utf8_string.h"

#include <QSignalSpy>

#include "helpers/project_fixture.h"
#include "helpers/qt_helpers.h"
#include "helpers/scoped_env_var.h"

#include "operations/operation.h"
#include "operations/operation_registry.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::bootstrap
{

class SessionTest : public test_helpers::ProjectTestFixture
{
protected:
  void SetUp () override
  {
    ProjectTestFixture::SetUp ();
    // The settings decide whether the MCP endpoint starts
    qunsetenv ("ZRYTHM_MCP_TOKEN");
    qunsetenv ("ZRYTHM_MCP_PORT");
  }

  /**
   * Creates a session over a new project. Its operations report to
   * the members below.
   */
  utils::QObjectUniquePtr<Session> make_session ()
  {
    return make_session_with_hooks (
      Session::HostHooks{
        .selection_provider =
          [this] (operations::SelectionScope) { return selected_; },
        .status_message_sink =
          [this] (const utils::Utf8String &message) {
            status_messages_.emplace_back (message.view ());
          },
        .quit_request = [this] { ++quit_request_count_; } });
  }

  /** Creates a session over a new project with @p hooks. */
  utils::QObjectUniquePtr<Session>
  make_session_with_hooks (Session::HostHooks hooks)
  {
    auto project = create_minimal_project ();
    return utils::make_qobject_unique<Session> (
      *app_settings_, app_registry_, std::move (project), std::move (hooks));
  }

  /**
   * Dispatches @p id with the current revision of the undo stack of
   * @p session.
   */
  operations::OperationReport
  dispatch (Session &session, operations::OperationId id, nlohmann::json args)
  {
    const operations::DispatchOptions options{
      .expected_revision = session.undo_stack ()->revision ()
    };
    return session.operation_registry ()->dispatch (
      id, args, *session.operation_environment (), options);
  }

  /** Waits for @p future while the event loop runs. */
  static bool wait_for_end (QFuture<QString> &future)
  {
    return test_helpers::waitForFutureWithEvents (future);
  }

  test_helpers::ScopedEnvVar token_guard_{ "ZRYTHM_MCP_TOKEN" };
  test_helpers::ScopedEnvVar port_guard_{ "ZRYTHM_MCP_PORT" };
  // declared before any session so that they outlive it
  utils::ObjectRegistry              app_registry_;
  int                                quit_request_count_{};
  std::vector<std::string>           status_messages_;
  std::vector<operations::ObjectRef> selected_;
};

// An edit of an operation goes through the undo stack of the session
// and marks the project unsaved until it is undone
TEST_F (SessionTest, SessionDispatchesOperationsThroughItsUndoStack)
{
  auto session = make_session ();
  session->project ()->add_default_tracks ();
  EXPECT_EQ (session->undo_stack ()->index (), 0);
  EXPECT_FALSE (session->has_unsaved_changes ());

  auto report =
    dispatch (*session, { "track", "list" }, nlohmann::json::object ());
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_GT (report.result.at ("total_count").get<int> (), 0);

  const auto uuid =
    report.result.at ("items").at (0).at ("uuid").get<std::string> ();
  auto applied = dispatch (
    *session,
    {
      "track", "set_name"
  },
    { { "track", uuid }, { "new_name", "Session Renamed" } });
  ASSERT_TRUE (applied.applied ()) << applied.message;
  EXPECT_GT (applied.revision_after, applied.revision_before);
  EXPECT_EQ (session->undo_stack ()->index (), 1);
  EXPECT_TRUE (session->has_unsaved_changes ());

  session->undo_stack ()->undo ();
  EXPECT_EQ (session->undo_stack ()->index (), 0);
  EXPECT_FALSE (session->has_unsaved_changes ());
}

// The undo history of the session takes its limit from the settings
TEST_F (SessionTest, SessionFollowsTheUndoLimitSetting)
{
  auto session = make_session ();
  EXPECT_EQ (
    session->undo_stack ()->undo_limit (), app_settings_->undoStackLength ());

  app_settings_->set_undoStackLength (7);
  EXPECT_EQ (session->undo_stack ()->undo_limit (), 7);
}

// app.notify, app.quit and selection.get reach the hooks of the
// session
TEST_F (SessionTest, SessionPassesItsHooksToTheOperations)
{
  auto session = make_session ();
  selected_.push_back (
    operations::ObjectRef{ .uuid = "uuid-1", .kind = "midi_note" });

  auto shown = dispatch (
    *session,
    {
      "app", "notify"
  },
    { { "message", "Bounce finished" } });
  ASSERT_TRUE (shown.applied ()) << shown.message;
  ASSERT_EQ (status_messages_.size (), 1);
  EXPECT_EQ (status_messages_[0], "Bounce finished");

  const auto quit =
    dispatch (*session, { "app", "quit" }, nlohmann::json::object ());
  ASSERT_TRUE (quit.applied ()) << quit.message;
  EXPECT_EQ (quit_request_count_, 1);
  EXPECT_EQ (quit.revision_after, quit.revision_before);

  auto selected = dispatch (
    *session,
    {
      "selection", "get"
  },
    { { "scope", "midi_editor" } });
  ASSERT_TRUE (selected.applied ()) << selected.message;
  const auto &items = selected.result.at ("items");
  ASSERT_EQ (items.size (), 1);
  EXPECT_EQ (items.at (0).at ("uuid").get<std::string> (), "uuid-1");
  EXPECT_EQ (items.at (0).at ("kind").get<std::string> (), "midi_note");
}

// The operations that need a hook refuse with Unavailable in a
// session that has none
TEST_F (SessionTest, SessionRefusesOperationsWhoseHookIsEmpty)
{
  auto session = make_session_with_hooks (Session::HostHooks{});

  const auto notify = dispatch (
    *session,
    {
      "app", "notify"
  },
    { { "message", "Bounce finished" } });
  EXPECT_TRUE (notify.refused ());
  EXPECT_EQ (notify.refusal_kind, utils::RefusalKind::Unavailable);

  const auto quit =
    dispatch (*session, { "app", "quit" }, nlohmann::json::object ());
  EXPECT_TRUE (quit.refused ());
  EXPECT_EQ (quit.refusal_kind, utils::RefusalKind::Unavailable);

  const auto selected = dispatch (
    *session,
    {
      "selection", "get"
  },
    { { "scope", "timeline" } });
  EXPECT_TRUE (selected.refused ());
  EXPECT_EQ (selected.refusal_kind, utils::RefusalKind::Unavailable);

  EXPECT_TRUE (status_messages_.empty ());
  EXPECT_EQ (quit_request_count_, 0);
}

// The session exposes an endpoint, and the endpoint follows the MCP
// settings: enabling the setting without a token leaves it Failed
TEST_F (SessionTest, SessionExposesAnEndpointThatFollowsTheSettings)
{
  app_settings_->set_mcpEnabled (true);

  auto session = make_session ();
  ASSERT_NE (session->mcp_endpoint (), nullptr);
  EXPECT_EQ (
    session->mcp_endpoint ()->state (),
    frontends::mcp::McpEndpoint::State::Failed);
  EXPECT_FALSE (session->mcp_endpoint ()->errorText ().isEmpty ());
}

// is_saving is true from the call of start_save () until the save
// ends, and a save that succeeds records the saved state
TEST_F (SessionTest, SessionTracksASaveAndRecordsTheSavedState)
{
  auto session = make_session ();
  session->project ()->add_default_tracks ();
  session->set_project_directory (
    utils::Utf8String::from_path (project_dir_).to_qstring ());
  QSignalSpy saving (session.get (), &Session::savingChanged);
  QSignalSpy changed (session.get (), &Session::hasUnsavedChangesChanged);
  EXPECT_FALSE (session->is_saving ());
  EXPECT_FALSE (session->has_unsaved_changes ());

  // an edit makes the project unsaved
  auto report =
    dispatch (*session, { "track", "list" }, nlohmann::json::object ());
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto uuid =
    report.result.at ("items").at (0).at ("uuid").get<std::string> ();
  ASSERT_TRUE (
    dispatch (
      *session,
      {
        "track", "set_name"
  },
      { { "track", uuid }, { "new_name", "Unsaved Rename" } })
      .applied ());
  EXPECT_TRUE (session->has_unsaved_changes ());
  EXPECT_EQ (changed.size (), 1);

  auto future = session->start_save ();
  // The save runs on a pool thread; its end reaches the session on a
  // later pass of the event loop
  EXPECT_TRUE (session->is_saving ());
  EXPECT_EQ (saving.size (), 1);
  ASSERT_TRUE (wait_for_end (future));
  EXPECT_FALSE (future.isCanceled ());
  EXPECT_FALSE (future.result ().isEmpty ());
  ASSERT_TRUE (
    QTest::qWaitFor (
      [&] { return saving.size () == 2; },
      QDeadlineTimer (test_helpers::kFutureWaitTimeout)));
  EXPECT_FALSE (session->is_saving ());
  EXPECT_FALSE (session->has_unsaved_changes ());
  EXPECT_EQ (changed.size (), 2);
}

// A save that fails in the background reports its error, clears
// is_saving and leaves the saved state and the project directory
// unchanged
TEST_F (SessionTest, SessionKeepsTheProjectUnsavedWhenTheSaveFails)
{
  auto session = make_session ();
  session->project ()->add_default_tracks ();
  const auto report =
    dispatch (*session, { "track", "list" }, nlohmann::json::object ());
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto uuid =
    report.result.at ("items").at (0).at ("uuid").get<std::string> ();
  ASSERT_TRUE (
    dispatch (
      *session,
      {
        "track", "set_name"
  },
      { { "track", uuid }, { "new_name", "Unsaved Rename" } })
      .applied ());
  ASSERT_TRUE (session->has_unsaved_changes ());

  // A regular file in the path of the project directory makes the
  // directory creation of the save fail
  const auto blocker = project_dir_ / "blocker";
  {
    std::ofstream file (blocker);
    file << "x";
  }
  const auto save_directory = blocker / "Project";
  session->set_project_directory (
    utils::Utf8String::from_path (save_directory).to_qstring ());
  QSignalSpy saving (session.get (), &Session::savingChanged);

  auto future = session->start_save ();
  EXPECT_TRUE (session->is_saving ());
  ASSERT_TRUE (wait_for_end (future));
  EXPECT_TRUE (
    QTest::qWaitFor (
      [&session] { return !session->is_saving (); },
      QDeadlineTimer (test_helpers::kFutureWaitTimeout)));
  EXPECT_EQ (saving.size (), 2);

  const auto outcome = utils::future_outcome (future);
  EXPECT_EQ (outcome.end, utils::FutureEnd::Failed);
  EXPECT_FALSE (outcome.error.isEmpty ());
  EXPECT_FALSE (session->is_saving ());
  EXPECT_TRUE (session->has_unsaved_changes ());
  EXPECT_EQ (
    utils::Utf8String::from_qstring (session->project_directory ()).to_path (),
    save_directory);
}

// A Save As moves the project directory and the title to the saved
// copy
TEST_F (SessionTest, SessionMovesToTheSavedCopyOnSaveAs)
{
  auto       session = make_session ();
  QSignalSpy title (session.get (), &Session::titleChanged);
  const auto copy = project_dir_ / "Copy";

  auto future = session->start_save_as (
    project_dir_, utils::Utf8String::from_utf8_encoded_string ("Copy"), false);
  EXPECT_TRUE (session->is_saving ());
  ASSERT_TRUE (wait_for_end (future));
  EXPECT_FALSE (future.isCanceled ());
  EXPECT_EQ (
    utils::Utf8String::from_qstring (future.result ()).to_path (), copy);

  // The session applies the outcome on a pass of the event loop
  ASSERT_TRUE (
    QTest::qWaitFor (
      [&] { return title.size () == 1; },
      QDeadlineTimer (test_helpers::kFutureWaitTimeout)));
  EXPECT_EQ (session->title (), QString ("Copy"));
  EXPECT_EQ (
    utils::Utf8String::from_qstring (session->project_directory ()).to_path (),
    copy);
  EXPECT_FALSE (session->is_saving ());
}

// A Save As that is refused resolves to an empty path at once and
// changes nothing
TEST_F (SessionTest, SessionRefusesASaveAsItCannotRun)
{
  auto       session = make_session ();
  QSignalSpy title (session.get (), &Session::titleChanged);

  // a name that is not a file name
  auto refused = session->start_save_as (
    project_dir_, utils::Utf8String::from_utf8_encoded_string ("a/b"), false);
  EXPECT_TRUE (refused.isFinished ());
  EXPECT_TRUE (refused.result ().isEmpty ());

  // a parent directory that is not absolute
  refused = session->start_save_as (
    "relative", utils::Utf8String::from_utf8_encoded_string ("Copy"), false);
  EXPECT_TRUE (refused.isFinished ());
  EXPECT_TRUE (refused.result ().isEmpty ());

  EXPECT_FALSE (session->is_saving ());
  EXPECT_EQ (title.size (), 0);
  EXPECT_TRUE (session->project_directory ().isEmpty ());
}

} // namespace zrythm::bootstrap
