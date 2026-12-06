// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <filesystem>
#include <functional>

#include "frontends/scripting/script_service.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::frontends::gui
{
class NotificationCenter;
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
 * A run takes place in steps on the event loop of the thread of the
 * runner. It ends when the script ends, when the script service stops
 * the script, or when the session of the script ends while the script
 * waits for a job.
 *
 * The runner is busy from the start of a run to its end and refuses a
 * second run in that time. It remembers the script of the last run,
 * whatever the outcome of that run was.
 */
class ScriptRunner : public QObject
{
  Q_OBJECT
  /** The script of the last run, or an empty URL before the first run. */
  Q_PROPERTY (QUrl lastScript READ lastScript NOTIFY lastScriptChanged FINAL)
  /** Whether a script ran already. */
  Q_PROPERTY (
    bool hasLastScript READ hasLastScript NOTIFY lastScriptChanged FINAL)
  /** Whether a run is in progress. */
  Q_PROPERTY (bool running READ running NOTIFY runningChanged FINAL)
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

  /** Whether a run is in progress. */
  [[nodiscard]] bool running () const;

  /**
   * Runs the script file @p file against the operations that @p
   * dispatcher dispatches, and shows the outcome as one notification.
   * @p file becomes the last script.
   *
   * The function returns before the run ended. @p on_ended, when
   * given, runs with the result of the run after the run ended and the
   * notification was posted, from the event loop of the thread of the
   * runner. It runs before running becomes false, so a handler of
   * runningChanged() sees what the callback did.
   *
   * A run while another one is in progress is refused with a warning
   * notification: nothing runs and the last script stays.
   */
  void runFile (
    const zrythm::operations::OperationDispatcher &dispatcher,
    const std::filesystem::path                   &file,
    frontends::scripting::ScriptRunCallback        on_ended = {});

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
  void runningChanged ();

private:
  /** Posts the notification that reports @p result of the run of @p file. */
  void post_outcome (
    const frontends::scripting::ScriptRunResult &result,
    const std::filesystem::path                 &file) const;

  frontends::scripting::ScriptService &service_;
  QPointer<NotificationCenter>         center_;
  QUrl                                 last_script_;
  bool                                 running_{};
};

} // namespace zrythm::frontends::gui
