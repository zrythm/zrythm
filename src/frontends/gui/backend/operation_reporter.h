// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <string_view>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QtQmlIntegration/qqmlintegration.h>

#include "operations/operation.h"

namespace zrythm::undo
{
class UndoStack;
}

namespace zrythm::frontends::gui
{

class NotificationCenter;

/**
 * @brief Reports the operation calls of the GUI that did not apply.
 *
 * Each shell hands the reporter the report of a call that did not
 * apply. The reporter logs the report and decides what the user sees:
 * a command (report()) is posted as an error to the notification
 * center, and an edit (log()) stays in the log. Three outcomes have a
 * notification of their own: a paste that changed content, a plugin
 * that was not added and a file that was not imported.
 */
class OperationReporter : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  /**
   * @param undo_stack The undo history of the session. An open group of
   * the undo history groups the calls of one gesture of the user.
   * @param notification_center Receives the reports the user sees. The
   * reporter keeps no ownership of it.
   */
  explicit OperationReporter (
    undo::UndoStack    &undo_stack,
    NotificationCenter &notification_center,
    QObject *           parent = nullptr);

  /**
   * @brief Reports the command @p what ("Removing objects") that did
   * not apply.
   *
   * A refused call is logged as a warning and a failed call as an
   * error. The reason is posted to the user as an error notification
   * titled "Cannot Perform Operation", on each call outside an open
   * group of the undo history and once inside one. An applied report is
   * ignored.
   */
  void
  report (std::string_view what, const operations::OperationReport &report);

  /**
   * @brief Reports the command @p what that was refused with @p
   * reason before it reached an operation.
   *
   * The refusal is logged as a warning and posted as report()
   * describes.
   */
  void report (std::string_view what, const QString &reason);

  /**
   * @brief Logs the report of the edit @p what ("Moving objects") that
   * did not apply. The user is not told.
   *
   * A refused edit is logged as a warning and a failed edit as an
   * error. An applied report is ignored.
   */
  void log (std::string_view what, const operations::OperationReport &report);

  /**
   * @brief Reports that a paste changed the content it pasted, as
   * @p summary describes.
   *
   * The summary is logged as a warning and posted as a warning
   * notification titled "Pasted Content Modified", with the summary as
   * its detail.
   */
  void report_modified_paste (const QString &summary);

  /**
   * @brief Reports that the plugin @p plugin_name could not be added,
   * with @p reason.
   *
   * The failure is logged as a warning and posted as an error
   * notification titled "Plugin Not Added", with the plugin name and
   * the reason on separate lines as its detail.
   */
  void
  report_plugin_not_added (const QString &plugin_name, const QString &reason);

  /**
   * @brief Reports that the file @p file_path could not be imported,
   * with @p reason.
   *
   * The failure is logged as a warning and posted as an error
   * notification titled "Cannot Import File", with the file path and
   * the reason on separate lines as its detail.
   */
  void report_failed_import (const QString &file_path, const QString &reason);

private:
  /** Logs @p report of the call @p what, which did not apply. */
  static void
  log_problem (std::string_view what, const operations::OperationReport &report);

  /**
   * @brief Posts @p reason to the user as a refused command: on each
   * call outside an open group of the undo history and once inside one.
   */
  void post_refusal (const QString &reason);

  undo::UndoStack             &undo_stack_;
  QPointer<NotificationCenter> notification_center_;

  /** Whether a refusal was posted inside the open group of the undo
   * history. */
  bool refusal_posted_in_macro_{};
};

} // namespace zrythm::frontends::gui
