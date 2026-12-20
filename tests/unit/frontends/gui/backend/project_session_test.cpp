// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <expected>
#include <filesystem>
#include <string_view>

#include "dsp/parameter.h"
#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/project_session.h"
#include "frontends/gui/qquick/qfuture_qml_wrapper.h"
#include "frontends/mcp/mcp_service.h"
#include "plugins/modulators/engines/macro_engine.h"
#include "plugins/modulators/modulator.h"
#include "plugins/plugin_configuration.h"
#include "utils/qt.h"
#include "utils/registry_utils.h"
#include "utils/utf8_string.h"

#include <QDeadlineTimer>
#include <QItemSelectionModel>
#include <QSignalSpy>
#include <QTest>

#include "helpers/qt_helpers.h"
#include "helpers/scoped_env_var.h"

#include "operations/operation.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"
#include "operations/track_operations.h"
#include "unit/frontends/gui/backend/project_session_test.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::frontends::gui
{

class ProjectSessionOperationsTest : public ProjectSessionTestFixture
{
protected:
  /** A session over a new project that counts its quit requests and
   * its load requests. */
  utils::QObjectUniquePtr<ProjectSession> make_counting_session ()
  {
    bootstrap::Session::HostHooks hooks;
    hooks.quit_request = [this] { ++quit_request_count_; };
    hooks.load_request = [this] (const std::filesystem::path &project_dir)
      -> std::expected<void, QString> {
      ++load_request_count_;
      loaded_dir_ = project_dir;
      return {};
    };
    return make_session (std::move (hooks));
  }

  /**
   * Saves @p session to @p directory and waits for the end of the
   * save.
   */
  void
  save_and_wait (ProjectSession &session, const std::filesystem::path &directory)
  {
    session.setProjectDirectory (
      utils::Utf8String::from_path (directory).to_qstring ());
    const std::unique_ptr<qquick::QFutureQmlWrapper> wrapper (session.save ());
    QSignalSpy saved (wrapper.get (), &qquick::QFutureQmlWrapper::succeeded);
    EXPECT_TRUE (saved.wait (test_helpers::kFutureWaitTimeout));
    // The session applies the outcome on a pass of the event loop
    EXPECT_TRUE (
      QTest::qWaitFor (
        [&] { return !session.isSaving (); },
        QDeadlineTimer (test_helpers::kFutureWaitTimeout)));
  }

  /** Number of times the sessions of the fixture asked the host to
   * quit. */
  int quit_request_count_ = 0;

  /** Number of times the sessions of the fixture asked the host to
   * open another project, and the directory of the last request. */
  int                   load_request_count_ = 0;
  std::filesystem::path loaded_dir_;
};

namespace
{

/**
 * Dispatches @p id with the current revision of the session's undo
 * stack.
 */
operations::OperationReport
dispatch (ProjectSession &session, operations::OperationId id, nlohmann::json args)
{
  const operations::DispatchOptions options{
    .expected_revision = session.undoStack ()->revision ()
  };
  return session.operation_registry ()->dispatch (
    id, args, *session.operation_environment (), options);
}

} // namespace

// Application-scope parameters resolve through the session's composite
// registry, so control-room state accepts live writes from any frontend
TEST_F (ProjectSessionOperationsTest, SessionLiveWritesApplicationParameter)
{
  auto app_param_ref = utils::create_object<dsp::ProcessorParameter> (
    app_registry_, app_registry_,
    dsp::ProcessorParameter::UniqueId (u8"monitor_level"),
    dsp::ParameterRange (dsp::ParameterRange::Type::Linear, 0.f, 1.f, 0.f, 0.5f),
    utils::Utf8String::from_utf8_encoded_string ("Monitor Level"));
  auto * app_param = app_param_ref.get ();
  ASSERT_NE (app_param, nullptr);
  app_param->setBaseValue (0.5f);

  auto session = make_counting_session ();

  const auto param_uuid =
    type_safe::get (app_param->get_uuid ())
      .toString (QUuid::WithoutBraces)
      .toStdString ();
  const auto report = dispatch (
    *session,
    {
      "parameter", "set_value_live"
  },
    { { "parameter", param_uuid }, { "value", 0.9 } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_FLOAT_EQ (app_param->baseValue (), 0.9f);
  EXPECT_EQ (session->undoStack ()->index (), 0);

  // the undoable variant refuses application state: the undo history is
  // project-scoped
  const auto edit_report = dispatch (
    *session,
    {
      "parameter", "set_value"
  },
    { { "parameter", param_uuid }, { "value", 0.2 } });
  EXPECT_TRUE (edit_report.refused ());
  EXPECT_FLOAT_EQ (app_param->baseValue (), 0.9f);
  EXPECT_EQ (session->undoStack ()->index (), 0);
}

// The session constructs the environment and registry from its own
// services, so every frontend dispatches against the same project state
// and the same undo stack
TEST_F (ProjectSessionOperationsTest, SessionDispatchesOperations)
{
  auto session = make_counting_session ();

  // tracks are created after the session installed its recording callback
  session->project ()->add_default_tracks ();

  auto report =
    dispatch (*session, { "track", "list" }, nlohmann::json::object ());
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_GT (report.result.at ("total_count").get<int> (), 0);

  // an edit flows through the session's undo stack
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
  EXPECT_EQ (session->undoStack ()->index (), 1);

  session->undoStack ()->undo ();
  EXPECT_EQ (session->undoStack ()->index (), 0);
}

// The session names "GUI" as the caller of its dispatcher: the
// edits of its shells pass inside a gesture, and the gesture is one
// undo step
TEST_F (ProjectSessionOperationsTest, SessionNamesTheGuiAndGroupsAGesture)
{
  auto session = make_counting_session ();
  session->project ()->add_default_tracks ();
  ASSERT_TRUE (session->operation_dispatcher ()->caller ().has_value ());
  EXPECT_EQ (session->operation_dispatcher ()->caller ()->name, "GUI");
  auto * gestures = session->gestureController ();
  ASSERT_NE (gestures, nullptr);
  auto * collection = session->project ()->tracklist ()->collection ();
  ASSERT_GE (collection->rowCount (), 2);

  const auto id = gestures->beginGesture (QStringLiteral ("Rename Tracks"));

  ASSERT_FALSE (id.isEmpty ());
  for (const auto row : { 0, 1 })
    {
      // A dispatch through invoke(), as each shell of the session runs it
      auto * track =
        collection->index (row, 0)
          .data (structure::tracks::TrackCollection::TrackPtrRole)
          .value<structure::tracks::Track *> ();
      ASSERT_NE (track, nullptr);
      const auto report = session->operation_dispatcher ()->invoke (
        operations::track_set_name_operation (), track,
        utils::Utf8String::from_utf8_encoded_string ("Renamed in a gesture"));
      EXPECT_TRUE (report.applied ()) << report.message;
    }
  EXPECT_FALSE (session->undoStack ()->canUndo ());

  EXPECT_TRUE (gestures->commitGesture (id));

  EXPECT_EQ (session->undoStack ()->count (), 1);
  EXPECT_EQ (session->undoStack ()->text (0), QStringLiteral ("Rename Tracks"));
}

// dispatch() names the caller of its options. A dispatch that names
// none, like an MCP request without a caller, is refused inside a
// gesture of the GUI.
TEST_F (ProjectSessionOperationsTest, SessionRefusesACallerlessEditInsideAGesture)
{
  auto session = make_counting_session ();
  session->project ()->add_default_tracks ();
  auto * gestures = session->gestureController ();
  ASSERT_NE (gestures, nullptr);
  const auto listed =
    dispatch (*session, { "track", "list" }, nlohmann::json::object ());
  ASSERT_TRUE (listed.applied ()) << listed.message;
  const auto uuid =
    listed.result.at ("items").at (0).at ("uuid").get<std::string> ();

  const auto id = gestures->beginGesture (QStringLiteral ("Move Objects"));

  ASSERT_FALSE (id.isEmpty ());
  const operations::OperationId set_name{ "track", "set_name" };
  const auto                    report = dispatch (
    *session, set_name,
    {
      { "track",    uuid      },
      { "new_name", "Refused" }
  });
  EXPECT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);

  EXPECT_TRUE (gestures->commitGesture (id));

  EXPECT_EQ (session->undoStack ()->count (), 0);
}

// hasUnsavedChanges follows the undo history position, and a successful
// save records the position at the start of the save
TEST_F (ProjectSessionOperationsTest, SessionTracksUnsavedChanges)
{
  auto session = make_session ();
  session->project ()->add_default_tracks ();

  QSignalSpy changed (session.get (), &ProjectSession::hasUnsavedChangesChanged);
  EXPECT_FALSE (session->hasUnsavedChanges ());

  auto report =
    dispatch (*session, { "track", "list" }, nlohmann::json::object ());
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto uuid =
    report.result.at ("items").at (0).at ("uuid").get<std::string> ();
  auto applied = dispatch (
    *session,
    {
      "track", "set_name"
  },
    { { "track", uuid }, { "new_name", "Unsaved Rename" } });
  ASSERT_TRUE (applied.applied ()) << applied.message;
  EXPECT_TRUE (session->hasUnsavedChanges ());
  EXPECT_EQ (changed.size (), 1);

  session->undoStack ()->undo ();
  EXPECT_FALSE (session->hasUnsavedChanges ());

  session->undoStack ()->redo ();
  EXPECT_TRUE (session->hasUnsavedChanges ());

  session->setProjectDirectory (
    utils::Utf8String::from_path (project_dir_).to_qstring ());
  const std::unique_ptr<qquick::QFutureQmlWrapper> wrapper (session->save ());
  QSignalSpy saved (wrapper.get (), &qquick::QFutureQmlWrapper::succeeded);
  ASSERT_TRUE (saved.wait (test_helpers::kFutureWaitTimeout));
  EXPECT_FALSE (session->hasUnsavedChanges ());
  EXPECT_EQ (changed.size (), 4);
}

// isSaving is true from the call of save() until the save ended, and
// savingChanged reports both moments
TEST_F (ProjectSessionOperationsTest, SessionReportsASaveInFlight)
{
  auto session = make_session ();
  session->setProjectDirectory (
    utils::Utf8String::from_path (project_dir_).to_qstring ());
  QSignalSpy saving (session.get (), &ProjectSession::savingChanged);
  EXPECT_FALSE (session->isSaving ());

  const std::unique_ptr<qquick::QFutureQmlWrapper> wrapper (session->save ());
  // The save runs on a pool thread; its end reaches the session on a
  // later pass of the event loop
  EXPECT_TRUE (session->isSaving ());
  EXPECT_EQ (saving.size (), 1);
  ASSERT_TRUE (saving.wait (test_helpers::kFutureWaitTimeout));
  EXPECT_FALSE (session->isSaving ());
}

// The session answers selection.get from the selection models its
// views registered. A scope without a view returns no items.
TEST_F (ProjectSessionOperationsTest, SessionAnswersSelectionGetFromItsViews)
{
  auto session = make_counting_session ();
  session->project ()->add_default_tracks ();
  auto * selection_source = session->selectionSource ();

  // two tracks of the track list
  auto * collection = session->project ()->tracklist ()->collection ();
  ASSERT_GE (collection->rowCount (), 2);
  QItemSelectionModel track_selection (collection);
  selection_source->addModel (
    operations::SelectionScope::Track, &track_selection);
  track_selection.select (collection->index (0, 0), QItemSelectionModel::Select);
  track_selection.select (collection->index (1, 0), QItemSelectionModel::Select);

  // a modulator of the modulators group
  const auto descriptor = plugins::modulators::Modulator::make_descriptor (
    plugins::modulators::MacroEngine::kDescriptorId);
  auto config =
    plugins::PluginConfiguration::create_new_for_descriptor (*descriptor);
  auto plugin_ref =
    session->project ()->plugin_factory_->create_plugin_from_setting (
      *config,
      plugins::PluginFactory::InstantiationFinishOptions{
        .handler_ = [] (plugins::PluginUuidReference, bool, const QString &) { },
        .handler_context_ = nullptr });
  auto * modulators = session->project ()->modulators ();
  modulators->append_plugin (plugin_ref);
  QItemSelectionModel plugin_selection (modulators);
  selection_source->addModel (
    operations::SelectionScope::Plugin, &plugin_selection);
  plugin_selection.select (
    modulators->index (0, 0), QItemSelectionModel::Select);

  auto report = dispatch (
    *session,
    {
      "selection", "get"
  },
    { { "scope", "track" } });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &track_items = report.result.at ("items");
  ASSERT_EQ (track_items.size (), 2);
  for (const auto row : { 0, 1 })
    {
      const auto * track =
        collection->index (row, 0)
          .data (structure::tracks::TrackCollection::TrackPtrRole)
          .value<structure::tracks::Track *> ();
      ASSERT_NE (track, nullptr);
      EXPECT_EQ (
        track_items.at (row).at ("uuid").get<std::string> (),
        operations::uuid_to_string (type_safe::get (track->get_uuid ())));
      EXPECT_EQ (track_items.at (row).at ("kind"), "track");
    }

  report = dispatch (
    *session,
    {
      "selection", "get"
  },
    { { "scope", "plugin" } });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (report.result.at ("items").size (), 1);
  EXPECT_EQ (
    report.result.at ("items").at (0).at ("uuid").get<std::string> (),
    operations::uuid_to_string (type_safe::get (plugin_ref.id ())));
  EXPECT_EQ (report.result.at ("items").at (0).at ("kind"), "plugin");

  report = dispatch (
    *session,
    {
      "selection", "get"
  },
    { { "scope", "midi_editor" } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.result.at ("items").empty ());
}

// A status message of the session reaches its notification center as
// an info notification whose title is the message
TEST_F (ProjectSessionOperationsTest, SessionShowsStatusMessagesThroughItsCenter)
{
  auto       session = make_counting_session ();
  QSignalSpy posted (center_.get (), &NotificationCenter::notificationPosted);

  auto shown = dispatch (
    *session,
    {
      "app", "notify"
  },
    { { "message", "Bounce finished" } });
  ASSERT_TRUE (shown.applied ()) << shown.message;

  EXPECT_EQ (posted.size (), 1);
  ASSERT_EQ (center_->history ()->rowCount (), 1);
  const auto * notification = center_->history ()->entries ()[0];
  EXPECT_EQ (notification->severity (), Notification::Info);
  EXPECT_EQ (
    utils::Utf8String::from_qstring (notification->title ()).view (),
    std::string_view ("Bounce finished"));
}

// app.quit of the session reaches the host of the session
TEST_F (ProjectSessionOperationsTest, SessionAsksItsHostToQuit)
{
  auto session = make_counting_session ();

  const auto report =
    dispatch (*session, { "app", "quit" }, nlohmann::json::object ());

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (quit_request_count_, 1);
  EXPECT_EQ (report.revision_after, report.revision_before);
}

// project.load of the session reaches the host of the session with
// the directory of the project
TEST_F (ProjectSessionOperationsTest, SessionAsksItsHostToOpenAnotherProject)
{
  auto session = make_counting_session ();
  // The save puts the project file into the directory
  save_and_wait (*session, project_dir_);

  const auto report = dispatch (
    *session,
    {
      "project", "load"
  },
    { { "path", utils::Utf8String::from_path (project_dir_).str () },
      { "discard_unsaved_changes", true } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (load_request_count_, 1);
  EXPECT_EQ (loaded_dir_, project_dir_);
  EXPECT_EQ (report.revision_after, report.revision_before);
}

// A status message that comes after the notification center is
// destroyed is dropped
TEST_F (
  ProjectSessionOperationsTest,
  SessionDropsStatusMessagesAfterItsCenterIsGone)
{
  auto session = make_counting_session ();
  center_.reset ();

  auto shown = dispatch (
    *session,
    {
      "app", "notify"
  },
    { { "message", "Bounce finished" } });
  EXPECT_TRUE (shown.applied ()) << shown.message;
}

class ProjectSessionMcpTest : public ProjectSessionTestFixture
{
protected:
  void SetUp () override
  {
    ProjectSessionTestFixture::SetUp ();
    // The settings decide whether the endpoint starts.
    qunsetenv ("ZRYTHM_MCP_TOKEN");
    qunsetenv ("ZRYTHM_MCP_PORT");
  }

  test_helpers::ScopedEnvVar              token_guard_{ "ZRYTHM_MCP_TOKEN" };
  test_helpers::ScopedEnvVar              port_guard_{ "ZRYTHM_MCP_PORT" };
  utils::QObjectUniquePtr<ProjectSession> session_;
};

// The session exposes its endpoint, and the endpoint follows the MCP
// settings: enabling the setting without a token leaves it Failed
TEST_F (ProjectSessionMcpTest, SessionExposesAnEndpointThatFollowsTheSettings)
{
  app_settings_->set_mcpEnabled (true);

  session_ = make_session ();
  ASSERT_NE (session_->mcpEndpoint (), nullptr);
  EXPECT_EQ (
    session_->mcpEndpoint ()->state (), mcp::McpEndpoint::State::Failed);
  EXPECT_FALSE (session_->mcpEndpoint ()->errorText ().isEmpty ());
}

} // namespace zrythm::frontends::gui
