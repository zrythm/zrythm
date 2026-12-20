// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <filesystem>
#include <fstream>
#include <optional>
#include <ranges>
#include <vector>

#include "bootstrap/session.h"
#include "frontends/mcp/mcp_endpoint.h"
#include "frontends/scripting/script_service.h"
#include "plugins/plugin_catalog.h"
#include "services/clipboard.h"
#include "services/project_file.h"
#include "structure/project/project_directory.h"
#include "structure/project/project_path_provider.h"
#include "undo/journal.h"
#include "utils/object_registry.h"
#include "utils/qfuture_outcome.h"
#include "utils/qt.h"
#include "utils/utf8_string.h"

#include <QDeadlineTimer>
#include <QPromise>
#include <QSignalSpy>
#include <QTest>

#include "helpers/job_helpers.h"
#include "helpers/project_fixture.h"
#include "helpers/qt_helpers.h"
#include "helpers/scoped_env_var.h"

#include "operations/job.h"
#include "operations/operation.h"
#include "operations/operation_registry.h"
#include "operations/transaction_operations.h"
#include "operations/transaction_tracker.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::bootstrap
{

/** @p script with each "@job@" replaced by @p job_id. */
std::string
with_job_id (std::string script, const std::string &job_id)
{
  constexpr std::string_view marker = "@job@";
  for (
    auto pos = script.find (marker); pos != std::string::npos;
    pos = script.find (marker))
    {
      script.replace (pos, marker.size (), job_id);
    }
  return script;
}

class SessionTest : public test_helpers::ProjectTestFixture
{
protected:
  void SetUp () override
  {
    ProjectTestFixture::SetUp ();
    script_service_ = std::make_unique<frontends::scripting::ScriptService> ();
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
        .quit_request = [this] { ++quit_request_count_; },
        .load_request = [this] (const std::filesystem::path &project_dir)
          -> std::expected<void, QString> {
          ++load_request_count_;
          loaded_dir_ = project_dir;
          if (load_refusal_)
            {
              return std::unexpected (*load_refusal_);
            }
          return {};
        } });
  }

  /** Creates a session over a new project with @p hooks. */
  utils::QObjectUniquePtr<Session>
  make_session_with_hooks (Session::HostHooks hooks)
  {
    auto project = create_minimal_project ();
    return utils::make_qobject_unique<Session> (
      *app_settings_, app_registry_, clipboard_, std::move (project),
      std::move (hooks), *plugin_catalog_);
  }

  /**
   * Dispatches @p id with the current revision of the undo stack of
   * @p session.
   */
  static operations::OperationReport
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

  /** Waits for the save @p future and for @p session to see the end
   * of the save. */
  static void wait_for_save (Session &session, QFuture<QString> &future)
  {
    ASSERT_TRUE (wait_for_end (future));
    ASSERT_TRUE (
      QTest::qWaitFor (
        [&session] { return !session.is_saving (); },
        QDeadlineTimer (test_helpers::kFutureWaitTimeout)));
  }

  /** Saves @p session to @p directory and waits for the end of the
   * save. */
  static void
  save_and_wait (Session &session, const std::filesystem::path &directory)
  {
    session.set_project_directory (
      utils::Utf8String::from_path (directory).to_qstring ());
    auto future = session.start_save ();
    EXPECT_TRUE (session.is_saving ());
    wait_for_save (session, future);
  }

  /**
   * Starts @p script against the operations of @p session and returns
   * at once. The run goes on while the event loop runs.
   */
  void start_script (Session &session, std::string_view script)
  {
    script_result_.reset ();
    script_service_->run (
      *session.operation_dispatcher (), script, "test.js",
      [this] (frontends::scripting::ScriptRunResult result) {
        script_result_ = result;
      });
  }

  /**
   * Waits until the script that started ended and returns how it
   * ended.
   */
  frontends::scripting::ScriptRunResult wait_for_script ()
  {
    EXPECT_TRUE (
      QTest::qWaitFor (
        [this] { return script_result_.has_value (); },
        QDeadlineTimer (test_helpers::kFutureWaitTimeout)))
      << "the script did not report its end";
    return script_result_.value_or (
      frontends::scripting::ScriptRunResult{
        frontends::scripting::ScriptOutcome::Interrupted,
        "the run reported no result", 0 });
  }

  /** Runs @p script against the operations of @p session. */
  frontends::scripting::ScriptRunResult
  run_script (Session &session, std::string_view script)
  {
    start_script (session, script);
    return wait_for_script ();
  }

  /** Renames the first track of @p session, which makes the project
   * unsaved. */
  static void rename_first_track (Session &session, const char * name)
  {
    const auto tracks =
      dispatch (session, { "track", "list" }, nlohmann::json::object ());
    ASSERT_TRUE (tracks.applied ()) << tracks.message;
    const auto uuid =
      tracks.result.at ("items").at (0).at ("uuid").get<std::string> ();
    const auto renamed = dispatch (
      session,
      {
        "track", "set_name"
    },
      { { "track", uuid }, { "new_name", name } });
    ASSERT_TRUE (renamed.applied ()) << renamed.message;
  }

  /** The arguments of project.load for @p directory. */
  static nlohmann::json
  load_args (const std::filesystem::path &directory, bool discard_unsaved_changes)
  {
    return {
      { "path",                    utils::Utf8String::from_path (directory).str () },
      { "discard_unsaved_changes", discard_unsaved_changes                         }
    };
  }

  /** The arguments of project.save_as for @p path. */
  static nlohmann::json
  save_as_args (const std::filesystem::path &path, bool overwrite)
  {
    return {
      { "path",      utils::Utf8String::from_path (path).str () },
      { "overwrite", overwrite                                  }
    };
  }

  test_helpers::ScopedEnvVar token_guard_{ "ZRYTHM_MCP_TOKEN" };
  test_helpers::ScopedEnvVar port_guard_{ "ZRYTHM_MCP_PORT" };
  // declared before any session so that they outlive it
  utils::ObjectRegistry              app_registry_;
  services::Clipboard                clipboard_;
  int                                quit_request_count_{};
  std::vector<std::string>           status_messages_;
  std::vector<operations::ObjectRef> selected_;

  /** Number of times the host of the sessions was asked to load. */
  int load_request_count_{};
  /** The directory of the last load request. */
  std::filesystem::path loaded_dir_;
  /** The refusal the host answers a load request with, when a test
   * sets it. */
  std::optional<QString> load_refusal_;

  /** The result of the script run that ended last, once it ended. */
  std::optional<frontends::scripting::ScriptRunResult> script_result_;

  /** Declared last: its watchdog thread ends before the state it ran
   * against. */
  std::unique_ptr<frontends::scripting::ScriptService> script_service_;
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

// project.save starts a save of the session to its directory; the
// report carries the directory and the job of the save, the session
// reports the end of the save, and job.get gives the outcome
TEST_F (SessionTest, SessionSavesTheProjectThroughTheOperation)
{
  auto session = make_session ();
  session->project ()->add_default_tracks ();
  session->set_project_directory (
    utils::Utf8String::from_path (project_dir_).to_qstring ());
  rename_first_track (*session, "Unsaved Rename");
  ASSERT_TRUE (session->has_unsaved_changes ());
  QSignalSpy saving (session.get (), &Session::savingChanged);
  QSignalSpy failed (session.get (), &Session::saveFailed);

  const auto report =
    dispatch (*session, { "project", "save" }, nlohmann::json::object ());

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (
    report.result.at ("path").get<std::string> (),
    utils::Utf8String::from_path (project_dir_).str ());
  EXPECT_TRUE (session->is_saving ());
  EXPECT_EQ (saving.size (), 1);
  EXPECT_EQ (report.revision_after, report.revision_before);
  ASSERT_TRUE (
    QTest::qWaitFor (
      [&] { return saving.size () == 2; },
      QDeadlineTimer (test_helpers::kFutureWaitTimeout)));
  EXPECT_FALSE (session->is_saving ());
  EXPECT_FALSE (session->has_unsaved_changes ());
  EXPECT_EQ (failed.size (), 0);

  ASSERT_TRUE (report.job.has_value ());
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (
      session->operation_environment ()->jobs (), report.job->id));
  const auto outcome = dispatch (
    *session,
    {
      "job", "get"
  },
    { { "id", report.job->id } });
  ASSERT_TRUE (outcome.applied ()) << outcome.message;
  ASSERT_TRUE (outcome.job.has_value ());
  EXPECT_EQ (outcome.job->state, operations::JobState::Succeeded);
  EXPECT_EQ (outcome.result.at ("status"), "applied");
}

// project.save refuses with no project directory and while another
// save runs
TEST_F (SessionTest, SessionRefusesASaveOperationItCannotRun)
{
  auto       session = make_session ();
  const auto save_now = [&] {
    return dispatch (*session, { "project", "save" }, nlohmann::json::object ());
  };

  auto refused = save_now ();
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidState);

  save_and_wait (*session, project_dir_);
  auto future = session->start_save ();
  refused = save_now ();
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_NE (refused.message.find ("already running"), std::string::npos);
  wait_for_save (*session, future);
}

// A save that fails in the background reports its error through
// saveFailed
TEST_F (SessionTest, SessionReportsAFailedSave)
{
  auto session = make_session ();
  // A regular file in the path of the project directory makes the
  // directory creation of the save fail
  const auto blocker = project_dir_ / "blocker";
  {
    std::ofstream file (blocker);
    file << "x";
  }
  session->set_project_directory (
    utils::Utf8String::from_path (blocker / "Project").to_qstring ());
  QSignalSpy failed (session.get (), &Session::saveFailed);

  const auto report =
    dispatch (*session, { "project", "save" }, nlohmann::json::object ());

  // The save started; it fails in the background
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (
    QTest::qWaitFor (
      [&failed] { return failed.size () == 1; },
      QDeadlineTimer (test_helpers::kFutureWaitTimeout)));
  EXPECT_FALSE (failed.at (0).at (0).toString ().isEmpty ());
  EXPECT_FALSE (session->is_saving ());

  // The job of the save failed with the error of the save
  ASSERT_TRUE (report.job.has_value ());
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (
      session->operation_environment ()->jobs (), report.job->id));
  const auto outcome = dispatch (
    *session,
    {
      "job", "get"
  },
    { { "id", report.job->id } });
  ASSERT_TRUE (outcome.applied ()) << outcome.message;
  ASSERT_TRUE (outcome.job.has_value ());
  EXPECT_EQ (outcome.job->state, operations::JobState::Failed);
  EXPECT_EQ (outcome.result.at ("status"), "error");
  EXPECT_FALSE (outcome.result.contains ("result"));
  EXPECT_EQ (
    outcome.result.at ("message").get<std::string> (),
    utils::to_std_string (failed.at (0).at (0).toString ()));
}

// project.save_as saves the project to the directory the caller
// names; once the save ended, the session moved to the copy
TEST_F (SessionTest, SessionSavesTheProjectToAnotherDirectoryThroughTheOperation)
{
  auto session = make_session ();
  session->project ()->add_default_tracks ();
  save_and_wait (*session, project_dir_);
  rename_first_track (*session, "Saved Copy Rename");
  ASSERT_TRUE (session->has_unsaved_changes ());
  QSignalSpy title (session.get (), &Session::titleChanged);
  QSignalSpy failed (session.get (), &Session::saveFailed);
  const auto copy = project_dir_ / "Copy";

  const auto report =
    dispatch (*session, { "project", "save_as" }, save_as_args (copy, false));

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (
    report.result.at ("path").get<std::string> (),
    utils::Utf8String::from_path (copy).str ());
  EXPECT_EQ (report.revision_after, report.revision_before);
  EXPECT_TRUE (session->is_saving ());
  ASSERT_TRUE (
    QTest::qWaitFor (
      [&] { return !session->is_saving (); },
      QDeadlineTimer (test_helpers::kFutureWaitTimeout)));
  // The save reports its outcome before the session reports its end
  EXPECT_EQ (title.size (), 1);
  EXPECT_EQ (session->title (), QString ("Copy"));
  EXPECT_EQ (
    utils::Utf8String::from_qstring (session->project_directory ()).to_path (),
    copy);
  EXPECT_FALSE (session->has_unsaved_changes ());
  EXPECT_EQ (failed.size (), 0);
  // The copy holds the project file
  EXPECT_TRUE (
    std::filesystem::exists (
      copy
      / structure::project::ProjectPathProvider::get_path (
        structure::project::ProjectPathProvider::ProjectPath::ProjectFile)));
}

// The session applies the outcome of a save before the job of the
// save reports its end: when the job reports the end, the save no
// longer runs and the session moved to the copy. A future delivers
// its end to its watchers in the order they subscribed, and the
// session subscribes its watcher before the hook returns the future
TEST_F (SessionTest, SessionAppliesTheOutcomeOfASaveBeforeItsJobReportsItsEnd)
{
  auto session = make_session ();
  session->project ()->add_default_tracks ();
  save_and_wait (*session, project_dir_);
  rename_first_track (*session, "Job Outcome Rename");
  ASSERT_TRUE (session->has_unsaved_changes ());
  const auto copy = project_dir_ / "Copy";
  auto       saving_when_reported = std::vector<bool>{};
  auto       unsaved_when_reported = std::vector<bool>{};
  auto       directory_when_reported = std::vector<std::string>{};
  QObject::connect (
    &session->operation_environment ()->jobs (),
    &operations::JobTracker::jobChanged, session.get (), [&] (const QString &) {
      saving_when_reported.push_back (session->is_saving ());
      unsaved_when_reported.push_back (session->has_unsaved_changes ());
      directory_when_reported.push_back (
        utils::Utf8String::from_qstring (session->project_directory ()).str ());
    });

  const auto report =
    dispatch (*session, { "project", "save_as" }, save_as_args (copy, false));
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (
      session->operation_environment ()->jobs (), report.job->id));

  // The first report is the start of the job, the second its end
  EXPECT_EQ (saving_when_reported, (std::vector<bool>{ true, false }));
  EXPECT_EQ (unsaved_when_reported, (std::vector<bool>{ true, false }));
  EXPECT_EQ (
    directory_when_reported,
    (std::vector<std::string>{
      utils::Utf8String::from_path (project_dir_).str (),
      utils::Utf8String::from_path (copy).str () }));
}

// project.save_as refuses a target that cannot hold the project, with
// the kind of what is wrong
TEST_F (SessionTest, SessionRefusesASaveAsToATargetThatCannotHoldTheProject)
{
  auto session = make_session ();
  save_and_wait (*session, project_dir_);
  QSignalSpy title (session.get (), &Session::titleChanged);
  const auto save_as =
    [&] (const std::filesystem::path &path, bool overwrite = false) {
      return dispatch (
        *session, { "project", "save_as" }, save_as_args (path, overwrite));
    };

  // a directory whose name is not a file name
  auto refused = save_as (project_dir_ / "a|b");
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidParameter);

  // a parent directory that does not exist
  refused = save_as (project_dir_ / "Missing" / "Copy");
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (refused.message.find ("does not exist"), std::string::npos);

  // a parent directory that is a file
  {
    std::ofstream file (project_dir_ / "blocker");
  }
  refused = save_as (project_dir_ / "blocker" / "Copy");
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (refused.message.find ("is not a directory"), std::string::npos);

  // a directory that holds unrelated files
  const auto other = project_dir_ / "Other";
  std::filesystem::create_directory (other);
  {
    std::ofstream file (other / "notes.txt");
  }
  refused = save_as (other);
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidParameter);

  // the directory of the open project, whatever the flag is: saving
  // the project is what project.save does
  refused = save_as (project_dir_, false);
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidParameter);
  refused = save_as (project_dir_, true);
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidParameter);

  EXPECT_FALSE (session->is_saving ());
  EXPECT_EQ (title.size (), 0);
}

// project.save_as replaces the project at the target when the caller
// allows it
TEST_F (SessionTest, SessionReplacesTheProjectAtTheTargetOnSaveAs)
{
  auto session = make_session ();
  session->project ()->add_default_tracks ();
  save_and_wait (*session, project_dir_);
  const auto save_as_and_wait =
    [&] (const std::filesystem::path &path, bool overwrite) {
      const auto report = dispatch (
        *session, { "project", "save_as" }, save_as_args (path, overwrite));
      EXPECT_TRUE (
        QTest::qWaitFor (
          [&] { return !session->is_saving (); },
          QDeadlineTimer (test_helpers::kFutureWaitTimeout)));
      return report;
    };

  // The first Save As moves the session to the copy
  const auto first = save_as_and_wait (project_dir_ / "Copy", false);
  ASSERT_TRUE (first.applied ()) << first.message;
  // The directory the session left holds a project, and the edit made
  // the open project unsaved
  rename_first_track (*session, "Second Rename");
  ASSERT_TRUE (session->has_unsaved_changes ());
  const auto refused = save_as_and_wait (project_dir_, false);
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::AlreadyExists);

  const auto replaced = save_as_and_wait (project_dir_, true);
  ASSERT_TRUE (replaced.applied ()) << replaced.message;
  EXPECT_EQ (
    utils::Utf8String::from_qstring (session->project_directory ()).to_path (),
    project_dir_);
  EXPECT_FALSE (session->has_unsaved_changes ());
}

// Session::start_save and Session::start_save_as refuse while any save
// runs: the first with a failed future, the second with an empty path
TEST_F (SessionTest, SessionRefusesADirectSaveWhileASaveRuns)
{
  auto session = make_session ();
  save_and_wait (*session, project_dir_);

  auto first = session->start_save ();
  EXPECT_TRUE (session->is_saving ());
  auto second = session->start_save ();
  EXPECT_EQ (utils::future_outcome (second).end, utils::FutureEnd::Failed);
  const auto save_as = session->start_save_as (
    project_dir_, utils::Utf8String::from_utf8_encoded_string ("Copy"), false);
  EXPECT_TRUE (save_as.isFinished ());
  EXPECT_TRUE (save_as.result ().isEmpty ());
  wait_for_save (*session, first);
}

// project.save_as and project.save refuse while any save runs
TEST_F (SessionTest, SessionRefusesASaveWhileASaveRuns)
{
  auto session = make_session ();
  save_and_wait (*session, project_dir_);
  const auto copy = project_dir_ / "Copy";

  auto future = session->start_save ();
  auto refused =
    dispatch (*session, { "project", "save_as" }, save_as_args (copy, false));
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_NE (refused.message.find ("already running"), std::string::npos);
  wait_for_save (*session, future);

  const auto save_as =
    dispatch (*session, { "project", "save_as" }, save_as_args (copy, false));
  ASSERT_TRUE (save_as.applied ()) << save_as.message;
  refused =
    dispatch (*session, { "project", "save" }, nlohmann::json::object ());
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidState);
  ASSERT_TRUE (
    QTest::qWaitFor (
      [&] { return !session->is_saving (); },
      QDeadlineTimer (test_helpers::kFutureWaitTimeout)));
}

// project.load refuses while the project has unsaved changes unless
// the caller discards them; then it asks the host for the directory
TEST_F (SessionTest, SessionRefusesALoadWithUnsavedChangesUnlessDiscarded)
{
  auto session = make_session ();
  session->project ()->add_default_tracks ();
  save_and_wait (*session, project_dir_);
  rename_first_track (*session, "Unsaved Rename");
  ASSERT_TRUE (session->has_unsaved_changes ());

  auto refused =
    dispatch (*session, { "project", "load" }, load_args (project_dir_, false));
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_EQ (load_request_count_, 0);
  EXPECT_TRUE (session->has_unsaved_changes ());

  const auto accepted =
    dispatch (*session, { "project", "load" }, load_args (project_dir_, true));
  ASSERT_TRUE (accepted.applied ()) << accepted.message;
  EXPECT_EQ (load_request_count_, 1);
  EXPECT_EQ (
    loaded_dir_, structure::project::resolve_project_directory (project_dir_));
  EXPECT_EQ (
    accepted.result.at ("path").get<std::string> (),
    utils::Utf8String::from_path (loaded_dir_).str ());
  EXPECT_EQ (accepted.revision_after, accepted.revision_before);
  // The load ends the session of the caller, so it starts no job
  EXPECT_FALSE (accepted.job.has_value ());
}

// project.load refuses while a save runs and with the refusal of the
// host; a session whose host cannot open another project refuses
// with Unavailable
TEST_F (SessionTest, SessionRefusesALoadItCannotRun)
{
  auto session = make_session ();
  save_and_wait (*session, project_dir_);

  auto future = session->start_save ();
  auto refused =
    dispatch (*session, { "project", "load" }, load_args (project_dir_, true));
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_EQ (load_request_count_, 0);
  wait_for_save (*session, future);

  load_refusal_ = QStringLiteral ("Another project is already being opened");
  refused =
    dispatch (*session, { "project", "load" }, load_args (project_dir_, true));
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_EQ (refused.message, "Another project is already being opened");

  auto       hostless = make_session_with_hooks (Session::HostHooks{});
  const auto other_dir = project_dir_ / "No Host";
  save_and_wait (*hostless, other_dir);
  refused =
    dispatch (*hostless, { "project", "load" }, load_args (other_dir, true));
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::Unavailable);
  EXPECT_EQ (load_request_count_, 1);
}

// A script waits for the save it started: the yield gives the report
// of project.save after the save ended, the session finished the save
// before the script went on, and the project on disk holds the edit
TEST_F (SessionTest, SessionLetsAScriptWaitForASave)
{
  auto session = make_session ();
  session->project ()->add_default_tracks ();
  session->set_project_directory (
    utils::Utf8String::from_path (project_dir_).to_qstring ());
  QSignalSpy failed (session.get (), &Session::saveFailed);

  start_script (*session, R"js(
    const tracks = zrythm.track.list ();
    const renamed = zrythm.track.set_name (
      { track: tracks.result.items[0].uuid, new_name: "Saved By A Script" },
      tracks.revision_after);
    if (renamed.status !== "applied")
      throw new Error ("the edit was refused: " + renamed.message);
    const saving = zrythm.project.save ();
    if (saving.status !== "applied")
      throw new Error ("the save was refused: " + saving.message);
    zrythm.app.notify ({ message: "save: " + saving.job.state });
    const saved = yield saving;
    // The session finished the save before the script went on, so the
    // next save starts
    const next = zrythm.project.save ();
    zrythm.app.notify ({
      message: [
        saved.status, saved.job.state, next.status,
        saved.result.path === next.result.path ].join ("|") });
  )js");

  // The script waits for the save: the event loop did not run since
  // the save started
  EXPECT_TRUE (script_service_->running ());
  EXPECT_TRUE (session->is_saving ());
  ASSERT_EQ (status_messages_.size (), 1);
  EXPECT_EQ (status_messages_[0], "save: running");

  const auto result = wait_for_script ();
  ASSERT_EQ (result.outcome, frontends::scripting::ScriptOutcome::Completed)
    << result.message;
  ASSERT_EQ (status_messages_.size (), 2);
  EXPECT_EQ (status_messages_[1], "applied|succeeded|applied|true");

  // The second save ends, and the project on disk holds the edit
  ASSERT_TRUE (
    QTest::qWaitFor (
      [&session] { return !session->is_saving (); },
      QDeadlineTimer (test_helpers::kFutureWaitTimeout)));
  EXPECT_EQ (failed.size (), 0);
  EXPECT_FALSE (session->has_unsaved_changes ());
  const auto saved_text = nlohmann::json::parse (
    services::ProjectLoader::get_uncompressed_project_text (project_dir_));
  EXPECT_NE (saved_text.dump ().find ("Saved By A Script"), std::string::npos);
}

// A script that waits for a save that fails gets the error report of
// the save, and the run ends Completed
TEST_F (SessionTest, SessionGivesAScriptTheErrorOfAFailedSave)
{
  auto session = make_session ();
  // A regular file in the path of the project directory makes the
  // directory creation of the save fail
  const auto blocker = project_dir_ / "blocker";
  {
    std::ofstream file (blocker);
    file << "x";
  }
  session->set_project_directory (
    utils::Utf8String::from_path (blocker / "Project").to_qstring ());
  QSignalSpy failed (session.get (), &Session::saveFailed);

  start_script (*session, R"js(
    const saving = zrythm.project.save ();
    const saved = yield saving;
    zrythm.app.notify ({
      message: [
        saving.status, saved.status, saved.job.state,
        saved.result === undefined, saved.message ].join ("|") });
  )js");

  const auto result = wait_for_script ();
  ASSERT_EQ (result.outcome, frontends::scripting::ScriptOutcome::Completed)
    << result.message;
  // The session reports the failure before the job of the save ends
  ASSERT_EQ (failed.size (), 1);
  ASSERT_EQ (status_messages_.size (), 1);
  EXPECT_EQ (
    status_messages_[0],
    "applied|error|failed|true|"
      + utils::to_std_string (failed.at (0).at (0).toString ()));
  EXPECT_FALSE (session->is_saving ());
}

// A session that ends while a script waits for a job stops the script
TEST_F (SessionTest, SessionEndStopsAScriptThatWaitsForAJob)
{
  QPromise<QString> promise;
  promise.start ();
  {
    auto       session = make_session ();
    const auto job = session->operation_environment ()->jobs ().start (
      operations::OperationId{ "project", "save" },
      operations::OperationReport{}, promise.future ());

    start_script (
      *session,
      with_job_id (
        R"js(
      const report = yield zrythm.job.get ({ id: "@job@" });
      zrythm.app.notify ({ message: "after the wait" });
    )js",
        job.id));
    EXPECT_TRUE (script_service_->running ());

    // The session ends: its jobs end before its dispatcher
  }

  const auto result = wait_for_script ();
  ASSERT_EQ (result.outcome, frontends::scripting::ScriptOutcome::Interrupted)
    << result.message;
  EXPECT_NE (result.message.find ("session ended"), std::string::npos);
  EXPECT_TRUE (status_messages_.empty ());
  EXPECT_FALSE (script_service_->running ());
}

// A session gives the transactions of its undo history the default
// idle time
TEST_F (SessionTest, SessionSetsTheIdleTimeOfTransactions)
{
  auto session = make_session ();
  EXPECT_EQ (
    session->operation_environment ()->transactions ().idle_timeout (),
    operations::TransactionTracker::kDefaultIdleTimeout);
}

// A transaction that is open when its session ends is committed: the
// journal records no abort for it
TEST_F (SessionTest, SessionEndCommitsAnOpenTransaction)
{
  std::vector<undo::JournalEntryKind> journal_kinds;
  const auto caller = operations::make_caller ("the test");
  {
    auto session = make_session ();
    session->project ()->add_default_tracks ();
    session->undo_stack ()->set_journal_callback (
      [&journal_kinds] (const undo::JournalEntry &entry) {
        journal_kinds.push_back (entry.kind);
      });

    /** Dispatches @p id as the caller of the transaction. */
    const auto dispatch_as =
      [&] (operations::OperationId id, nlohmann::json args, bool with_revision) {
        operations::DispatchOptions options = { .caller = caller };
        if (with_revision)
          {
            options.expected_revision = session->undo_stack ()->revision ();
          }
        return session->operation_registry ()->dispatch (
          id, std::move (args), *session->operation_environment (), options);
      };
    const auto begun = dispatch_as (
      operations::kTransactionBeginId, nlohmann::json::object (), false);
    ASSERT_TRUE (begun.applied ()) << begun.message;
    const auto tracks = dispatch_as (
      operations::OperationId{ "track", "list" }, nlohmann::json::object (),
      false);
    ASSERT_TRUE (tracks.applied ()) << tracks.message;
    const auto uuid =
      tracks.result.at ("items").at (0).at ("uuid").get<std::string> ();
    const auto renamed = dispatch_as (
      operations::OperationId{
        "track", "set_name"
    },
      { { "track", uuid }, { "new_name", "Kept" } }, true);
    ASSERT_TRUE (renamed.applied ()) << renamed.message;
    ASSERT_TRUE (
      session->operation_environment ()->transactions ().open ().has_value ());

    // The session ends with the transaction open.
  }

  ASSERT_FALSE (journal_kinds.empty ());
  EXPECT_EQ (
    std::ranges::find (journal_kinds, undo::JournalEntryKind::Abort),
    journal_kinds.end ());
}

// Clipboard operations are wired through the session's shared clipboard and
// reflect project identity across sessions.
TEST_F (SessionTest, ClipboardOperationsWorkAcrossSessions)
{
  auto session_a = make_session ();
  session_a->project ()->add_default_tracks ();
  const auto empty =
    dispatch (*session_a, { "clipboard", "get" }, nlohmann::json::object ());
  ASSERT_TRUE (empty.applied ()) << empty.message;
  EXPECT_TRUE (empty.result.at ("empty").get<bool> ());

  const auto marker_track_id =
    utils::Utf8String::from_qstring (
      session_a->project ()
        ->tracklist ()
        ->singletonTracks ()
        ->markerTrack ()
        ->raw_uuid ()
        .toString (QUuid::WithoutBraces))
      .str ();
  const auto added = dispatch (
    *session_a,
    {
      "marker", "add"
  },
    { { "track", marker_track_id }, { "name", "Verse" }, { "ticks", 960.0 } });
  ASSERT_TRUE (added.applied ()) << added.message;
  const auto marker_id = added.result.at ("marker").get<std::string> ();

  const auto copied = dispatch (
    *session_a,
    {
      "arranger", "copy"
  },
    { { "objects", nlohmann::json::array ({ marker_id }) } });
  ASSERT_TRUE (copied.applied ()) << copied.message;

  const auto info_a =
    dispatch (*session_a, { "clipboard", "get" }, nlohmann::json::object ());
  ASSERT_TRUE (info_a.applied ());
  EXPECT_FALSE (info_a.result.at ("empty").get<bool> ());
  EXPECT_EQ (info_a.result.at ("type").get<std::string> (), "arranger_objects");
  EXPECT_TRUE (info_a.result.at ("same_project").get<bool> ());

  auto session_b = make_session ();
  session_b->project ()->add_default_tracks ();
  const auto info_b =
    dispatch (*session_b, { "clipboard", "get" }, nlohmann::json::object ());
  ASSERT_TRUE (info_b.applied ());
  EXPECT_FALSE (info_b.result.at ("same_project").get<bool> ());

  const auto pasted = dispatch (
    *session_b,
    {
      "arranger", "paste"
  },
    { { "ticks", 3840.0 } });
  ASSERT_TRUE (pasted.applied ()) << pasted.message;
  EXPECT_EQ (pasted.result.at ("objects").size (), 1u);
}

} // namespace zrythm::bootstrap
