// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "project_session_test_fixture.h"
#include "structure/project/project.h"
#include "utils/qt.h"

namespace zrythm::frontends::gui::qml_tests
{

ProjectSessionFixture::ProjectSessionFixture (QObject * parent)
    : QObject (parent),
      clipboard_ (utils::make_qobject_unique<services::Clipboard> ()),
      center_ (utils::make_qobject_unique<NotificationCenter> ())
{
}

ProjectSessionFixture::~ProjectSessionFixture () = default;

void
ProjectSessionFixture::createSession ()
{
  destroySession ();
  utils::QObjectUniquePtr<structure::project::Project> project (
    environment_.create_minimal_project_without_recording_callback ().release ());
  session_ = utils::make_qobject_unique<ProjectSession> (
    environment_.app_settings (), *clipboard_, app_registry_,
    std::move (project), *center_, bootstrap::Session::HostHooks{},
    environment_.plugin_catalog ());
  Q_EMIT sessionChanged ();
}

void
ProjectSessionFixture::destroySession ()
{
  if (session_ == nullptr)
    return;
  session_.reset ();
  Q_EMIT sessionChanged ();
}

} // namespace zrythm::frontends::gui::qml_tests
