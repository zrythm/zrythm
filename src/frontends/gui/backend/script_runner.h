// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <filesystem>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::frontends::gui
{
class NotificationCenter;
}

namespace zrythm::frontends::scripting
{
class ScriptService;
struct ScriptRunResult;
}

namespace zrythm::operations
{
class OperationDispatcher;
}

namespace zrythm::frontends::gui
{

/**
 * Runs script files for the user and shows the outcome of each run as
 * a notification.
 *
 * A run takes place on the calling thread. It ends when the script
 * ends, or when the script service stops the script at its timeout.
 * The runner remembers the script of the last run, whatever the
 * outcome of that run was.
 */
class ScriptRunner : public QObject
{
  Q_OBJECT
  /** The script of the last run, or an empty URL before the first run. */
  Q_PROPERTY (QUrl lastScript READ lastScript NOTIFY lastScriptChanged FINAL)
  /** Whether a script ran already. */
  Q_PROPERTY (
    bool hasLastScript READ hasLastScript NOTIFY lastScriptChanged FINAL)
  QML_ELEMENT
  QML_UNCREATABLE ("The application owns the script runner.")

public:
  /**
   * @param service Runs the scripts.
   * @param center Shows the outcome of each run. The runner keeps no
   * ownership of it.
   * @param parent The parent object of the runner.
   */
  ScriptRunner (
    frontends::scripting::ScriptService &service,
    NotificationCenter                  &center,
    QObject *                            parent = nullptr);

  /** The script of the last run, or an empty URL before the first run. */
  [[nodiscard]] QUrl lastScript () const;

  /** Whether a script ran already. */
  [[nodiscard]] bool hasLastScript () const;

  /**
   * Runs the script file @p file against the operations that @p
   * dispatcher dispatches, and shows the outcome as one notification.
   * @p file becomes the last script.
   *
   * @return The result of the run.
   */
  [[nodiscard]] frontends::scripting::ScriptRunResult runFile (
    const zrythm::operations::OperationDispatcher &dispatcher,
    const std::filesystem::path                   &file);

  /**
   * Runs the local file that @p file names, as the overload above
   * does.
   *
   * A null dispatcher and a @p file that names no local file are
   * refused with a warning: nothing runs and the last script stays.
   */
  Q_INVOKABLE void runFile (
    zrythm::operations::OperationDispatcher * dispatcher,
    const QUrl                               &file);

Q_SIGNALS:
  void lastScriptChanged ();

private:
  frontends::scripting::ScriptService &service_;
  QPointer<NotificationCenter>         center_;
  QUrl                                 last_script_;
};

} // namespace zrythm::frontends::gui
