// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/project_session.h"
#include "services/clipboard.h"
#include "utils/object_registry.h"
#include "utils/qt.h"

#include <QObject>
#include <QtQmlIntegration/qqmlintegration.h>

#include "helpers/project_fixture.h"

namespace zrythm::frontends::gui::qml_tests
{

/**
 * @brief A project session for a QML test.
 *
 * createSession() makes a session over a new project, with no tracks.
 * destroySession() ends it. The status messages of the operations and
 * the reports of the shells of the session go to a notification center
 * of the fixture.
 */
class ProjectSessionFixture : public QObject
{
  Q_OBJECT
  Q_PROPERTY (
    zrythm::frontends::gui::ProjectSession * session READ session NOTIFY
      sessionChanged FINAL)
  QML_ELEMENT
  Q_DISABLE_COPY_MOVE (ProjectSessionFixture)

public:
  explicit ProjectSessionFixture (QObject * parent = nullptr);
  ~ProjectSessionFixture () override;

  /** Makes a session over a new project. A session that exists ends
   * first. */
  Q_INVOKABLE void createSession ();

  /** Ends the session. */
  Q_INVOKABLE void destroySession ();

  /** The session, or null while none exists. */
  zrythm::frontends::gui::ProjectSession * session () const
  {
    return session_.get ();
  }

Q_SIGNALS:
  /** The session was made or ended. */
  void sessionChanged ();

private:
  // Declared in the order in which the session needs them, and so that
  // the session is destroyed first
  test_helpers::ProjectEnvironment             environment_;
  utils::ObjectRegistry                        app_registry_;
  utils::QObjectUniquePtr<services::Clipboard> clipboard_;
  utils::QObjectUniquePtr<NotificationCenter>  center_;
  utils::QObjectUniquePtr<ProjectSession>      session_;
};

} // namespace zrythm::frontends::gui::qml_tests
