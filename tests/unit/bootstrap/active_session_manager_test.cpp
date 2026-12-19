// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>

#include "bootstrap/active_session_manager.h"
#include "bootstrap/session.h"
#include "frontends/scripting/script_service.h"
#include "plugins/plugin_catalog.h"
#include "services/clipboard.h"
#include "structure/project/project.h"
#include "structure/project/project_directory.h"
#include "structure/project/project_path_provider.h"
#include "utils/qfuture_outcome.h"
#include "utils/qt.h"
#include "utils/utf8_string.h"

#include <QPointer>
#include <QPromise>
#include <QSignalSpy>
#include <QTest>

#include "helpers/project_fixture.h"
#include "helpers/qt_helpers.h"

#include "operations/app_operations.h"
#include "operations/job.h"
#include <gtest/gtest.h>

namespace zrythm::bootstrap
{

class ActiveSessionManagerTest : public test_helpers::ProjectTestFixture
{
protected:
  void SetUp () override
  {
    ProjectTestFixture::SetUp ();
    script_service_ = std::make_unique<frontends::scripting::ScriptService> ();
  }

  /** Creates a manager whose sessions are built from the fixture. */
  utils::QObjectUniquePtr<ActiveSessionManager> make_manager ()
  {
    return utils::make_qobject_unique<
      ActiveSessionManager> (ActiveSessionManager::HostHooks{
      .session_factory =
        [this] (const std::filesystem::path &) {
          auto session = make_session ();
          if (on_session_built_)
            on_session_built_ ();
          return session;
        },
      .session_preparer = [this] (Session &) { ++prepare_count_; } });
  }

  /** Creates a session over a new project that runs its scripts with
   * the script service of the fixture. */
  utils::QObjectUniquePtr<Session> make_session ()
  {
    auto project = create_minimal_project ();
    return utils::make_qobject_unique<Session> (
      *app_settings_, *registry_, clipboard_, std::move (project),
      Session::HostHooks{
        .script_run_starter =
          frontends::scripting::make_script_run_starter (*script_service_),
        .script_check_request =
          frontends::scripting::make_script_check_request () },
      *plugin_catalog_);
  }

  static utils::Utf8String name (const char * text)
  {
    return utils::Utf8String::from_utf8_encoded_string (text);
  }

  /** A new directory for the projects of a test. */
  std::filesystem::path make_projects_dir ()
  {
    const auto dir = project_dir_ / "projects";
    std::filesystem::create_directories (dir);
    return dir;
  }

  /**
   * Creates the project @p project_name in @p parent and waits until
   * it is the active session of @p manager.
   */
  static void create_and_wait (
    ActiveSessionManager        &manager,
    const std::filesystem::path &parent,
    const char *                 project_name,
    const std::filesystem::path &template_dir = {})
  {
    auto result =
      manager.create_project (parent, name (project_name), template_dir);
    ASSERT_TRUE (result)
      << utils::Utf8String::from_qstring (result.error ()).view ();
    auto future = std::move (*result);
    EXPECT_EQ (wait_for_end (future).end, utils::FutureEnd::Succeeded);
    EXPECT_EQ (
      future.result (),
      utils::Utf8String::from_path (parent / project_name).to_qstring ());
  }

  /** Waits for @p future while the event loop runs. */
  static utils::FutureOutcome wait_for_end (QFuture<QString> &future)
  {
    EXPECT_TRUE (test_helpers::waitForFutureWithEvents (future));
    return utils::future_outcome (future);
  }

  /** Loads the saved project in @p project_dir and waits until it is
   * the active session of @p manager. */
  static void load_and_wait (
    ActiveSessionManager        &manager,
    const std::filesystem::path &project_dir)
  {
    auto result = manager.load_project (project_dir);
    ASSERT_TRUE (result)
      << utils::Utf8String::from_qstring (result.error ()).view ();
    auto future = std::move (*result);
    EXPECT_EQ (wait_for_end (future).end, utils::FutureEnd::Succeeded);
    ASSERT_NE (manager.active_session (), nullptr);
  }

  /** Waits until the active session of @p manager is titled @p title. */
  static bool
  wait_for_active_title (ActiveSessionManager &manager, const char * title)
  {
    return QTest::qWaitFor (
      [&manager, expected = QString::fromUtf8 (title)] {
        return manager.active_session () != nullptr
               && manager.active_session ()->title () == expected;
      },
      test_helpers::kFutureWaitTimeout);
  }

  /**
   * Runs after a manager built a session, when a test sets it.
   *
   * A hook captures by value: the fixture keeps it for the whole test.
   */
  std::function<void ()> on_session_built_;

  int                 prepare_count_{};
  services::Clipboard clipboard_;

  /** Declared last: its watchdog thread ends before the state it ran
   * against. */
  std::unique_ptr<frontends::scripting::ScriptService> script_service_;
};

// A creation that starts saves the project, makes it the active
// session and reports it as loaded
TEST_F (ActiveSessionManagerTest, CreatesAProjectAndMakesItTheActiveSession)
{
  auto       manager = make_manager ();
  QSignalSpy loaded_spy (manager.get (), &ActiveSessionManager::projectLoaded);
  QSignalSpy failed_spy (
    manager.get (), &ActiveSessionManager::projectLoadingFailed);
  const auto parent = make_projects_dir ();
  const auto project_dir = parent / "My Project";

  create_and_wait (*manager, parent, "My Project");

  EXPECT_EQ (loaded_spy.count (), 1);
  EXPECT_EQ (failed_spy.count (), 0);
  EXPECT_EQ (prepare_count_, 1);
  ASSERT_NE (manager->active_session (), nullptr);
  EXPECT_EQ (
    manager->active_session ()->title (), QStringLiteral ("My Project"));
  EXPECT_EQ (
    manager->active_session ()->project_directory (),
    utils::Utf8String::from_path (project_dir).to_qstring ());
  EXPECT_EQ (
    structure::project::classify_directory (project_dir),
    structure::project::DirectoryContent::ContainsProjectFile);
  EXPECT_FALSE (manager->is_project_work_in_progress ());
}

// A creation from a template gives the new project the requested title
// and an identity of its own, and leaves the template as it was
TEST_F (ActiveSessionManagerTest, CreatesAProjectFromATemplate)
{
  auto       manager = make_manager ();
  const auto parent = make_projects_dir ();
  const auto template_dir = parent / "Template";
  create_and_wait (*manager, parent, "Template");
  const auto template_id = manager->active_session ()->project ()->project_id ();
  manager->set_active_session (nullptr);

  create_and_wait (*manager, parent, "From Template", template_dir);

  ASSERT_NE (manager->active_session (), nullptr);
  EXPECT_EQ (
    manager->active_session ()->title (), QStringLiteral ("From Template"));
  EXPECT_NE (manager->active_session ()->project ()->project_id (), template_id);
  EXPECT_EQ (
    structure::project::classify_directory (template_dir),
    structure::project::DirectoryContent::ContainsProjectFile);
}

// A creation whose name, target or template is unusable is refused
// before anything starts, and the refusal is the return value
TEST_F (ActiveSessionManagerTest, RefusesACreationWithAnUnusableTarget)
{
  auto       manager = make_manager ();
  QSignalSpy failed_spy (
    manager.get (), &ActiveSessionManager::projectLoadingFailed);
  const auto parent = make_projects_dir ();
  create_and_wait (*manager, parent, "Existing");
  manager->set_active_session (nullptr);

  const auto other_dir = parent / "Other";
  std::filesystem::create_directories (other_dir);
  {
    std::ofstream file (other_dir / "file.txt");
    file << "x";
  }

  const std::filesystem::path relative_parent{ "relative" };
  const auto                  refused = [&] (auto result, const char * what) {
    SCOPED_TRACE (what);
    ASSERT_FALSE (result);
    EXPECT_FALSE (result.error ().isEmpty ());
  };
  refused (manager->create_project (parent, name ("a/b")), "invalid name");
  refused (
    manager->create_project (relative_parent, name ("Relative")),
    "relative parent");
  refused (
    manager->create_project (parent, name ("Existing")), "existing project");
  refused (
    manager->create_project (parent, name ("Other")), "other files in target");
  refused (
    manager->create_project (parent, name ("New"), parent / "Missing"),
    "missing template");
  refused (
    manager->create_project (parent, name ("New"), parent),
    "template is not a project");
  refused (
    manager->create_project (
      parent, name ("New"), std::filesystem::path{ "relative" }),
    "relative template");

  EXPECT_EQ (failed_spy.count (), 0);
  EXPECT_EQ (manager->active_session (), nullptr);
  EXPECT_FALSE (manager->is_project_work_in_progress ());
  EXPECT_EQ (prepare_count_, 1);
}

// A load and a creation are refused while a project is open
TEST_F (ActiveSessionManagerTest, RefusesALoadAndACreationWhileAProjectIsOpen)
{
  auto       manager = make_manager ();
  const auto parent = make_projects_dir ();
  create_and_wait (*manager, parent, "Open");

  ASSERT_FALSE (manager->create_project (parent, name ("Second")));
  ASSERT_FALSE (manager->load_project (parent / "Open"));

  ASSERT_NE (manager->active_session (), nullptr);
  EXPECT_EQ (manager->active_session ()->title (), QStringLiteral ("Open"));
  EXPECT_EQ (prepare_count_, 1);
}

// A load of a saved project makes it the active session with its
// saved title and its directory
TEST_F (ActiveSessionManagerTest, LoadsASavedProject)
{
  auto       manager = make_manager ();
  const auto parent = make_projects_dir ();
  const auto project_dir = parent / "Saved";
  create_and_wait (*manager, parent, "Saved");
  manager->set_active_session (nullptr);
  ASSERT_EQ (manager->active_session (), nullptr);
  QSignalSpy loaded_spy (manager.get (), &ActiveSessionManager::projectLoaded);
  QSignalSpy failed_spy (
    manager.get (), &ActiveSessionManager::projectLoadingFailed);

  auto result = manager->load_project (project_dir);
  ASSERT_TRUE (result);
  auto future = std::move (*result);
  EXPECT_EQ (wait_for_end (future).end, utils::FutureEnd::Succeeded);

  EXPECT_EQ (
    future.result (), utils::Utf8String::from_path (project_dir).to_qstring ());
  EXPECT_EQ (loaded_spy.count (), 1);
  EXPECT_EQ (failed_spy.count (), 0);
  ASSERT_NE (manager->active_session (), nullptr);
  EXPECT_EQ (manager->active_session ()->title (), QStringLiteral ("Saved"));
  EXPECT_EQ (
    manager->active_session ()->project_directory (),
    utils::Utf8String::from_path (project_dir).to_qstring ());
  EXPECT_EQ (prepare_count_, 2);
  EXPECT_FALSE (manager->is_project_work_in_progress ());
}

// A load that fails reports the failure and leaves no session
TEST_F (ActiveSessionManagerTest, ReportsAFailedLoadAndKeepsNoSession)
{
  auto       manager = make_manager ();
  QSignalSpy failed_spy (
    manager.get (), &ActiveSessionManager::projectLoadingFailed);
  const auto parent = make_projects_dir ();

  auto result = manager->load_project (parent / "Missing");
  ASSERT_TRUE (result);
  auto future = std::move (*result);
  EXPECT_EQ (wait_for_end (future).end, utils::FutureEnd::Failed);

  EXPECT_EQ (failed_spy.count (), 1);
  EXPECT_EQ (manager->active_session (), nullptr);
  EXPECT_EQ (prepare_count_, 0);
  EXPECT_FALSE (manager->is_project_work_in_progress ());
}

// A load that is canceled before its session is built adopts no
// session and reports no failure
TEST_F (ActiveSessionManagerTest, CancelingALoadLeavesNoSession)
{
  auto       manager = make_manager ();
  QSignalSpy loaded_spy (manager.get (), &ActiveSessionManager::projectLoaded);
  QSignalSpy failed_spy (
    manager.get (), &ActiveSessionManager::projectLoadingFailed);
  const auto parent = make_projects_dir ();
  const auto project_dir = parent / "Canceled";
  create_and_wait (*manager, parent, "Canceled");
  manager->set_active_session (nullptr);

  auto result = manager->load_project (project_dir);
  ASSERT_TRUE (result);
  auto future = std::move (*result);
  future.cancel ();
  EXPECT_EQ (wait_for_end (future).end, utils::FutureEnd::Canceled);

  EXPECT_EQ (loaded_spy.count (), 1);
  EXPECT_EQ (failed_spy.count (), 0);
  EXPECT_EQ (prepare_count_, 1);
  EXPECT_EQ (manager->active_session (), nullptr);
  EXPECT_FALSE (manager->is_project_work_in_progress ());
}

// A prepared project is discarded and reported as a failed load when
// another session became active in the meantime; that session stays
TEST_F (ActiveSessionManagerTest, DiscardsAProjectWhenAnotherSessionBecameActive)
{
  auto       manager = make_manager ();
  QSignalSpy loaded_spy (manager.get (), &ActiveSessionManager::projectLoaded);
  QSignalSpy failed_spy (
    manager.get (), &ActiveSessionManager::projectLoadingFailed);
  const auto parent = make_projects_dir ();
  const auto project_dir = parent / "Prepared";
  create_and_wait (*manager, parent, "Prepared");
  manager->set_active_session (nullptr);

  // The session the hook makes active, shared by the hook and the test
  auto other_session = std::make_shared<Session *> (nullptr);
  on_session_built_ = [this, manager_ptr = manager.get (), other_session] {
    *other_session = make_session ().release ();
    manager_ptr->set_active_session (*other_session);
  };
  auto result = manager->load_project (project_dir);
  ASSERT_TRUE (result);
  auto future = std::move (*result);
  EXPECT_EQ (wait_for_end (future).end, utils::FutureEnd::Succeeded);
  on_session_built_ = {};

  EXPECT_EQ (future.result (), QString{});
  EXPECT_EQ (loaded_spy.count (), 1);
  EXPECT_EQ (failed_spy.count (), 1);
  EXPECT_EQ (prepare_count_, 1);
  ASSERT_NE (*other_session, nullptr);
  EXPECT_EQ (manager->active_session (), *other_session);
}

// The callback of call_when_project_work_ends() runs at once when no
// work is in progress and once the work ends otherwise
TEST_F (ActiveSessionManagerTest, CallsBackWhenTheProjectWorkEnds)
{
  auto       manager = make_manager ();
  const auto parent = make_projects_dir ();
  const auto project_dir = parent / "Tracked";
  create_and_wait (*manager, parent, "Tracked");
  manager->set_active_session (nullptr);
  int     callback_calls = 0;
  QObject context;

  manager->call_when_project_work_ends (&context, [&] { ++callback_calls; });
  EXPECT_EQ (callback_calls, 1);

  auto result = manager->load_project (project_dir);
  ASSERT_TRUE (result);
  auto future = std::move (*result);
  EXPECT_TRUE (manager->is_project_work_in_progress ());
  manager->call_when_project_work_ends (&context, [&] { ++callback_calls; });
  EXPECT_EQ (callback_calls, 1);

  EXPECT_EQ (wait_for_end (future).end, utils::FutureEnd::Succeeded);
  EXPECT_TRUE (
    QTest::qWaitFor (
      [&] { return callback_calls == 2; }, test_helpers::kFutureWaitTimeout));
  EXPECT_EQ (callback_calls, 2);
  EXPECT_FALSE (manager->is_project_work_in_progress ());
}

// A replacement ends the active session and makes the other project
// the active session; the project work is in progress from the
// request until the load ended
TEST_F (ActiveSessionManagerTest, ReplacesTheActiveSessionWithAnotherProject)
{
  auto       manager = make_manager ();
  QSignalSpy loaded_spy (manager.get (), &ActiveSessionManager::projectLoaded);
  QSignalSpy failed_spy (
    manager.get (), &ActiveSessionManager::projectLoadingFailed);
  const auto parent = make_projects_dir ();
  create_and_wait (*manager, parent, "First");
  manager->set_active_session (nullptr);
  create_and_wait (*manager, parent, "Second");
  manager->set_active_session (nullptr);
  load_and_wait (*manager, parent / "First");
  QPointer<Session> first (manager->active_session ());
  int               callback_calls = 0;
  QObject           context;

  auto result = manager->replace_active_session (parent / "Second");
  ASSERT_TRUE (result)
    << utils::Utf8String::from_qstring (result.error ()).view ();
  // The request holds the project work at once, so a quit that waits
  // for it waits for the replacement
  EXPECT_TRUE (manager->is_project_work_in_progress ());
  manager->call_when_project_work_ends (&context, [&] { ++callback_calls; });
  EXPECT_EQ (callback_calls, 0);
  EXPECT_EQ (manager->active_session (), first);
  EXPECT_EQ (loaded_spy.count (), 3);

  EXPECT_TRUE (wait_for_active_title (*manager, "Second"));
  EXPECT_EQ (loaded_spy.count (), 4);
  EXPECT_EQ (failed_spy.count (), 0);
  EXPECT_EQ (prepare_count_, 4);
  EXPECT_EQ (first, nullptr);
  ASSERT_NE (manager->active_session (), nullptr);
  EXPECT_EQ (
    manager->active_session ()->project_directory (),
    utils::Utf8String::from_path (parent / "Second").to_qstring ());
  // The active session changes before the load ends: wait for the
  // end of the work before checking it
  EXPECT_TRUE (
    QTest::qWaitFor (
      [&] { return callback_calls == 1; }, test_helpers::kFutureWaitTimeout));
  EXPECT_EQ (callback_calls, 1);
  EXPECT_FALSE (manager->is_project_work_in_progress ());
}

// A replacement is refused with no project open, while another one is
// pending, and for a directory that holds no project; a refusal leaves
// the open project as it is
TEST_F (ActiveSessionManagerTest, RefusesAReplacementItCannotRun)
{
  auto       manager = make_manager ();
  QSignalSpy failed_spy (
    manager.get (), &ActiveSessionManager::projectLoadingFailed);
  const auto parent = make_projects_dir ();
  create_and_wait (*manager, parent, "Open");
  manager->set_active_session (nullptr);
  create_and_wait (*manager, parent, "Other");
  manager->set_active_session (nullptr);
  const auto empty = parent / "Empty";
  std::filesystem::create_directories (empty);

  auto refused = manager->replace_active_session (parent / "Other");
  ASSERT_FALSE (refused);
  EXPECT_FALSE (refused.error ().isEmpty ());
  EXPECT_FALSE (manager->is_project_work_in_progress ());

  load_and_wait (*manager, parent / "Open");
  QPointer<Session> open (manager->active_session ());
  for (const auto &project_dir : { parent / "Missing", empty })
    {
      refused = manager->replace_active_session (project_dir);
      ASSERT_FALSE (refused);
      EXPECT_FALSE (refused.error ().isEmpty ());
      EXPECT_EQ (manager->active_session (), open);
      EXPECT_FALSE (manager->is_project_work_in_progress ());
    }

  auto accepted = manager->replace_active_session (parent / "Other");
  ASSERT_TRUE (accepted);
  refused = manager->replace_active_session (parent / "Open");
  ASSERT_FALSE (refused);
  EXPECT_FALSE (refused.error ().isEmpty ());

  EXPECT_TRUE (wait_for_active_title (*manager, "Other"));
  EXPECT_EQ (failed_spy.count (), 0);
  // The active session changes before the load ends: wait for the
  // end of the work before checking it
  EXPECT_TRUE (
    QTest::qWaitFor (
      [&] { return !manager->is_project_work_in_progress (); },
      test_helpers::kFutureWaitTimeout));
}

// A replacement whose load fails ends the open project and reports
// the failure; no project is open afterwards
TEST_F (ActiveSessionManagerTest, ReportsAFailedReplacement)
{
  auto       manager = make_manager ();
  QSignalSpy loaded_spy (manager.get (), &ActiveSessionManager::projectLoaded);
  QSignalSpy failed_spy (
    manager.get (), &ActiveSessionManager::projectLoadingFailed);
  const auto parent = make_projects_dir ();
  create_and_wait (*manager, parent, "First");
  manager->set_active_session (nullptr);
  load_and_wait (*manager, parent / "First");
  QPointer<Session> first (manager->active_session ());
  // A project file that holds nothing passes the check of the target
  const auto broken = parent / "Broken";
  std::filesystem::create_directories (broken);
  {
    std::ofstream file (
      broken
      / structure::project::ProjectPathProvider::get_path (
        structure::project::ProjectPathProvider::ProjectPath::ProjectFile));
  }
  const auto loaded_before = loaded_spy.count ();

  auto result = manager->replace_active_session (broken);

  ASSERT_TRUE (result)
    << utils::Utf8String::from_qstring (result.error ()).view ();
  ASSERT_TRUE (
    QTest::qWaitFor (
      [&] { return failed_spy.count () == 1; },
      test_helpers::kFutureWaitTimeout));
  // The failed load makes no session active
  EXPECT_EQ (loaded_spy.count (), loaded_before);
  EXPECT_EQ (first, nullptr);
  EXPECT_EQ (manager->active_session (), nullptr);
  // The failure is reported before the load ends: wait for the end of
  // the work before checking it
  EXPECT_TRUE (
    QTest::qWaitFor (
      [&] { return !manager->is_project_work_in_progress (); },
      test_helpers::kFutureWaitTimeout));
}

// A replacement waits for the saves of the active session, and the
// session ends after they ended
TEST_F (ActiveSessionManagerTest, StartsTheReplacementAfterTheSavesOfTheSession)
{
  auto       manager = make_manager ();
  const auto parent = make_projects_dir ();
  create_and_wait (*manager, parent, "First");
  manager->set_active_session (nullptr);
  create_and_wait (*manager, parent, "Second");
  manager->set_active_session (nullptr);
  load_and_wait (*manager, parent / "First");
  QPointer<Session> first (manager->active_session ());
  auto              future = first->start_save ();
  ASSERT_TRUE (first->is_saving ());

  auto result = manager->replace_active_session (parent / "Second");
  ASSERT_TRUE (result)
    << utils::Utf8String::from_qstring (result.error ()).view ();
  EXPECT_EQ (wait_for_end (future).end, utils::FutureEnd::Succeeded);

  EXPECT_TRUE (wait_for_active_title (*manager, "Second"));
  EXPECT_EQ (first, nullptr);
}

// A replacement waits for the job of a script run against the active
// session, and the session ends after the job reported its end
TEST_F (
  ActiveSessionManagerTest,
  StartsTheReplacementAfterTheScriptRunOfTheSession)
{
  auto       manager = make_manager ();
  const auto parent = make_projects_dir ();
  create_and_wait (*manager, parent, "First");
  manager->set_active_session (nullptr);
  create_and_wait (*manager, parent, "Second");
  manager->set_active_session (nullptr);
  load_and_wait (*manager, parent / "First");
  QPointer<Session> first (manager->active_session ());
  auto             &jobs = first->operation_environment ()->jobs ();

  // A job of the session whose end the test decides, and a script run
  // that waits for it
  auto                        promise = std::make_shared<QPromise<QString>> ();
  operations::OperationReport started;
  started.status = operations::OperationStatus::Applied;
  const auto waited_job = jobs.start (
    operations::OperationId{ "project", "save" }, std::move (started),
    promise->future ());
  const auto run = first->operation_dispatcher ()->invoke (
    operations::app_run_script_operation (),
    utils::Utf8String::from_utf8_encoded_string (
      "yield zrythm.job.get ({ id: \"" + waited_job.id + "\" });"),
    std::optional<utils::Utf8String>{});
  ASSERT_TRUE (run.applied ()) << run.message;
  ASSERT_TRUE (run.job.has_value ());
  EXPECT_TRUE (first->is_running_a_script ());

  auto result = manager->replace_active_session (parent / "Second");
  ASSERT_TRUE (result)
    << utils::Utf8String::from_qstring (result.error ()).view ();
  // The queued load ran, and it waits for the run
  bool probed = false;
  QMetaObject::invokeMethod (
    manager.get (), [&probed] { probed = true; }, Qt::QueuedConnection);
  ASSERT_TRUE (
    QTest::qWaitFor (
      [&probed] { return probed; }, test_helpers::kFutureWaitTimeout));
  EXPECT_EQ (manager->active_session (), first);
  EXPECT_TRUE (manager->is_project_work_in_progress ());

  // The end of the job ends the run, and the end of the run's job
  // lets the replacement start
  promise->addResult (QString{});
  promise->finish ();
  EXPECT_TRUE (wait_for_active_title (*manager, "Second"));
  EXPECT_EQ (first, nullptr);
}

} // namespace zrythm::bootstrap
