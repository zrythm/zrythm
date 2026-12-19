// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <filesystem>
#include <functional>

#include "frontends/gui/backend/notification_center.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <QtQmlIntegration/qqmlintegration.h>

#include "operations/operation.h"

namespace zrythm::operations
{
class OperationDispatcher;
}

namespace zrythm::frontends::gui
{

/**
 * Receives the report of a run once it ended: the report of the job
 * of the app.run_script call, or an error or refusal report when no
 * run started.
 */
using ScriptRunEndCallback =
  std::function<void (const operations::OperationReport &report)>;

/**
 * Runs script files for the user through app.run_script and shows the
 * outcome of each run as a notification.
 *
 * The runner reads the file and dispatches app.run_script against the
 * operations of the session; the run is the job of that call. It ends
 * when the script ends, when the script service stops the script, or
 * when the session of the script ends while the script waits for a
 * job.
 *
 * The runner is busy from the dispatch to the end of the job and
 * refuses a second run in that time. It remembers the script of the
 * last run, whatever the outcome of that run was.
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
   * @param center Shows the outcome of each run. The runner keeps no
   * ownership of it.
   * @param parent The parent object of the runner.
   */
  ScriptRunner (NotificationCenter &center, QObject * parent = nullptr);

  /** The script of the last run, or an empty URL before the first run. */
  [[nodiscard]] QUrl lastScript () const;

  /** Whether a script ran already. */
  [[nodiscard]] bool hasLastScript () const;

  /** Whether a run is in progress. */
  [[nodiscard]] bool running () const;

  /**
   * Runs the script file @p file against the operations that @p
   * dispatcher dispatches, through app.run_script, and shows the
   * outcome as one notification. @p file becomes the last script.
   *
   * The function returns before the run ended. @p on_ended, when
   * given, runs with the report of the run after the run ended and the
   * notification was posted, from the event loop of the thread of the
   * runner. It runs before running becomes false, so a handler of
   * runningChanged() sees what the callback did. The report is the
   * report of the job when the run started, and otherwise the report
   * that says why no run started: the file could not be read, the
   * session cannot run scripts, or a run is in progress.
   *
   * A run while another one is in progress is refused with a warning
   * notification: nothing runs and the last script stays.
   */
  void runFile (
    const zrythm::operations::OperationDispatcher &dispatcher,
    const std::filesystem::path                   &file,
    ScriptRunEndCallback                           on_ended = {});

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
  /** The notification that reports the end of a run. */
  struct Outcome
  {
    Notification::Severity severity{};
    QString                title;
    QString                detail;
  };

  /**
   * Ends a run from the event loop: posts @p outcome, runs @p on_ended
   * with @p report, and frees the runner.
   */
  void end_run (
    const Outcome                     &outcome,
    const operations::OperationReport &report,
    ScriptRunEndCallback               on_ended);

  /** The notification that reports @p report of the run of @p file. */
  [[nodiscard]] static Outcome outcome_of (
    const operations::OperationReport &report,
    const std::filesystem::path       &file);

  QPointer<NotificationCenter> center_;
  QUrl                         last_script_;
  bool                         running_{};
};

} // namespace zrythm::frontends::gui
