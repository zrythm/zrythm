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
    plugin_catalog_ =
      utils::make_qobject_unique<plugins::discovery::PluginCatalog> ();
  }

  /**
   * @brief Creates a session over a new project. The status messages of
   * the session's operations go to the notification center of the
   * fixture.
   *
   * The session reads the plugin catalog of the fixture, which starts
   * empty.
   *
   * @param quit_request Asks the host of the session to end the
   * application. Empty by default: `app.quit` then refuses.
   * @param load_request Asks the host of the session to open another
   * project in place of this one. Empty by default: `project.load`
   * then refuses.
   */
  utils::QObjectUniquePtr<ProjectSession> make_session (
    operations::QuitRequest                quit_request = {},
    bootstrap::Session::ProjectLoadRequest load_request = {})
  {
    auto project = create_minimal_project_without_recording_callback ();
    utils::QObjectUniquePtr<structure::project::Project> project_ptr (
      project.release ());
    return utils::make_qobject_unique<ProjectSession> (
      *app_settings_, *clipboard_, app_registry_, std::move (project_ptr),
      *center_, std::move (quit_request), std::move (load_request),
      *plugin_catalog_);
  }

  // outlive every session a test creates
  utils::ObjectRegistry                                      app_registry_;
  utils::QObjectUniquePtr<services::Clipboard>               clipboard_;
  utils::QObjectUniquePtr<NotificationCenter>                center_;
  utils::QObjectUniquePtr<plugins::discovery::PluginCatalog> plugin_catalog_;
};

} // namespace zrythm::frontends::gui
