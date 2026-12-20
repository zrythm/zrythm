// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/operation_reporter.h"
#include "undo/undo_stack.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

namespace zrythm::frontends::gui
{

OperationReporter::OperationReporter (
  undo::UndoStack    &undo_stack,
  NotificationCenter &notification_center,
  QObject *           parent)
    : QObject (parent), undo_stack_ (undo_stack),
      notification_center_ (&notification_center)
{
  // The undo stack reports each closed group, so the next group posts
  // its first refusal again
  QObject::connect (
    &undo_stack_, &undo::UndoStack::canUndoChanged, this, [this] () {
      if (!undo_stack_.macroActive ())
        refusal_posted_in_macro_ = false;
    });
}

void
OperationReporter::report (
  std::string_view                   what,
  const operations::OperationReport &report)
{
  if (report.applied ())
    {
      return;
    }
  log_problem (what, report);
  post_refusal (
    utils::Utf8String::from_utf8_encoded_string (report.message).to_qstring ());
}

void
OperationReporter::report (std::string_view what, const QString &reason)
{
  z_warning (
    "{} was refused: {}", what,
    utils::Utf8String::from_qstring (reason).view ());
  post_refusal (reason);
}

void
OperationReporter::log (
  std::string_view                   what,
  const operations::OperationReport &report)
{
  if (report.applied ())
    {
      return;
    }
  log_problem (what, report);
}

void
OperationReporter::report_modified_paste (const QString &summary)
{
  z_warning (
    "Paste modified content: {}",
    utils::Utf8String::from_qstring (summary).view ());
  if (notification_center_ != nullptr)
    {
      notification_center_->post (
        Notification::Warning, tr ("Pasted Content Modified"), summary);
    }
}

void
OperationReporter::report_plugin_not_added (
  const QString &plugin_name,
  const QString &reason)
{
  z_warning (
    "Plugin '{}' could not be added: {}",
    utils::Utf8String::from_qstring (plugin_name),
    utils::Utf8String::from_qstring (reason));
  if (notification_center_ != nullptr)
    {
      notification_center_->post (
        Notification::Error, tr ("Plugin Not Added"),
        plugin_name + QStringLiteral ("\n") + reason);
    }
}

void
OperationReporter::report_failed_import (
  const QString &file_path,
  const QString &reason)
{
  z_warning (
    "File '{}' could not be imported: {}",
    utils::Utf8String::from_qstring (file_path),
    utils::Utf8String::from_qstring (reason));
  if (notification_center_ != nullptr)
    {
      notification_center_->post (
        Notification::Error, tr ("Cannot Import File"),
        file_path + QStringLiteral ("\n") + reason);
    }
}

void
OperationReporter::log_problem (
  std::string_view                   what,
  const operations::OperationReport &report)
{
  if (report.failed ())
    z_error ("{} failed: {}", what, report.message);
  else
    z_warning ("{} was refused: {}", what, report.message);
}

void
OperationReporter::post_refusal (const QString &reason)
{
  if (undo_stack_.macroActive ())
    {
      if (refusal_posted_in_macro_)
        return;
      refusal_posted_in_macro_ = true;
    }
  if (notification_center_ != nullptr)
    {
      notification_center_->post (
        Notification::Error, tr ("Cannot Perform Operation"), reason);
    }
}

} // namespace zrythm::frontends::gui
