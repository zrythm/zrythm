// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>

#include "bootstrap/active_session_manager.h"
#include "bootstrap/session.h"
#include "structure/project/project.h"
#include "structure/project/project_directory.h"
#include "utils/qfuture_outcome.h"
#include "utils/qt.h"
#include "utils/utf8_string.h"

#include <QSignalSpy>
#include <QTest>

#include "helpers/project_fixture.h"
#include "helpers/qt_helpers.h"

#include <gtest/gtest.h>

namespace zrythm::bootstrap
{

class ActiveSessionManagerTest : public test_helpers::ProjectTestFixture
{
protected:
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

  /** Creates a session over a new project. */
  utils::QObjectUniquePtr<Session> make_session ()
  {
    return utils::make_qobject_unique<Session> (
      *app_settings_, *registry_, create_minimal_project (),
      Session::HostHooks{});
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
  void create_and_wait (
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

  /**
   * Runs after a manager built a session, when a test sets it.
   *
   * A hook captures by value: the fixture keeps it for the whole test.
   */
  std::function<void ()> on_session_built_;

  int prepare_count_{ 0 };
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

} // namespace zrythm::bootstrap
