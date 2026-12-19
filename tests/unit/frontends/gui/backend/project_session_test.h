// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
#include <filesystem>

#include "bootstrap/session.h"
#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/project_session.h"
#include "plugins/plugin_catalog.h"
#include "services/clipboard.h"
#include "structure/project/project.h"
#include "utils/object_registry.h"
#include "utils/qt.h"

#include "helpers/project_fixture.h"

#include "operations/operation_environment.h"

namespace zrythm::frontends::gui
{

/**
 * @brief A project fixture that also holds the application objects a
 * ProjectSession needs: the application registry, the clipboard and the
 * notification center.
 *
 * make_session() creates a session over a new project.
 */
class ProjectSessionTestFixture : public test_helpers::ProjectTestFixture
{
protected:
  void SetUp () override
  {
    ProjectTestFixture::SetUp ();
    clipboard_ = utils::make_qobject_unique<services::Clipboard> ();
    center_ = utils::make_qobject_unique<NotificationCenter> ();
  }

  /**
   * @brief Creates a session over a new project with @p hooks as the
   * callouts of its host.
   *
   * The status messages of the session's operations and the reports of
   * its shells go to the notification center of the fixture.
   *
   * The session reads the plugin catalog of the fixture, which starts
   * empty.
   *
   * @param hooks The callouts of the host, as ProjectSession takes
   * them. The session fills the selection provider and the status
   * message sink itself. A hook left empty makes its operation refuse:
   * `app.quit`, `project.load`, `app.run_script` and `app.check_script`
   * refuse by default.
   */
  utils::QObjectUniquePtr<ProjectSession>
  make_session (bootstrap::Session::HostHooks hooks = {})
  {
    auto project = create_minimal_project_without_recording_callback ();
    utils::QObjectUniquePtr<structure::project::Project> project_ptr (
      project.release ());
    return utils::make_qobject_unique<ProjectSession> (
      *app_settings_, *clipboard_, app_registry_, std::move (project_ptr),
      *center_, std::move (hooks), *plugin_catalog_);
  }

  // outlive every session a test creates
  utils::ObjectRegistry                        app_registry_;
  utils::QObjectUniquePtr<services::Clipboard> clipboard_;
  utils::QObjectUniquePtr<NotificationCenter>  center_;
};

} // namespace zrythm::frontends::gui
