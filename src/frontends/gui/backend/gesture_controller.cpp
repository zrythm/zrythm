// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <string>

#include "frontends/gui/backend/gesture_controller.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include <QUuid>

#include "operations/operation_dispatcher.h"
#include "operations/transaction_operations.h"
#include "operations/transaction_tracker.h"
#include <fmt/format.h>

namespace zrythm::frontends::gui
{

GestureController::GestureController (
  operations::OperationDispatcher &operation_dispatcher,
  QObject *                        parent)
    : QObject (parent), operation_dispatcher_ (operation_dispatcher)
{
  // A recording, the end of the session and the idle lease end a
  // gesture without a call of commitGesture() or abortGesture()
  QObject::connect (
    &operation_dispatcher_.environment ().transactions (),
    &operations::TransactionTracker::changed, this,
    &GestureController::forget_ended_gesture);
}

QString
GestureController::beginGesture (const QString &label)
{
  const auto label_text = utils::Utf8String::from_qstring (label);
  if (!open_gesture_.isEmpty ())
    {
      const auto open_gesture = open_gesture_;
      const auto open_gesture_text =
        utils::Utf8String::from_qstring (open_gesture);
      const bool committed = end_open_gesture (true);
      if (committed)
        {
          z_warning (
            "The gesture '{}' was still open while the gesture '{}' began, "
            "so it was committed",
            open_gesture_text.view (), label_text.view ());
        }
      else
        {
          z_warning (
            "The gesture '{}' was still open while the gesture '{}' began "
            "and could not be committed, so it stays open",
            open_gesture_text.view (), label_text.view ());
        }
    }
  const auto report = operation_dispatcher_.invoke (
    operations::transaction_begin_operation (), label_text);
  if (!report.applied ())
    {
      // The undo stack refuses a transaction while a group is open, for
      // example the macro of a recording; a gesture follows that rule
      const auto message = fmt::format (
        "The gesture '{}' gets no transaction, so no group of its own: {}",
        label_text.view (), report.message);
      if (operation_dispatcher_.environment ().undo_stack ().macroActive ())
        z_debug ("{}", message);
      else
        z_warning ("{}", message);
      return {};
    }
  const auto id =
    utils::Utf8String::from_utf8_encoded_string (
      report.result.at ("id").get<std::string> ())
      .to_qstring ();
  set_open_gesture (id);
  return id;
}

bool
GestureController::commitGesture (const QString &id)
{
  return end_gesture (id, true);
}

bool
GestureController::abortGesture (const QString &id)
{
  return end_gesture (id, false);
}

bool
GestureController::end_gesture (const QString &id, bool commit)
{
  if (id.isEmpty () || id != open_gesture_)
    return false;
  return end_open_gesture (commit);
}

bool
GestureController::end_open_gesture (bool commit)
{
  const auto id = QUuid::fromString (open_gesture_);
  const auto report =
    commit
      ? operation_dispatcher_.invoke (
          operations::transaction_commit_operation (), id)
      : operation_dispatcher_.invoke (
          operations::transaction_abort_operation (), id);
  // An applied report ended the group, and the tracker reported that to
  // forget_ended_gesture()
  if (!report.applied ())
    {
      z_warning (
        "The gesture '{}' could not be {}: {}",
        utils::Utf8String::from_qstring (open_gesture_).view (),
        commit ? "committed" : "reverted", report.message);
      return false;
    }
  return true;
}

void
GestureController::forget_ended_gesture ()
{
  if (open_gesture_.isEmpty ())
    return;
  const auto open_id =
    operation_dispatcher_.environment ().transactions ().open_id ();
  if (open_id != utils::Utf8String::from_qstring (open_gesture_).view ())
    {
      set_open_gesture (QString ());
    }
}

void
GestureController::set_open_gesture (const QString &id)
{
  if (open_gesture_ == id)
    return;
  open_gesture_ = id;
  Q_EMIT openGestureChanged ();
}

} // namespace zrythm::frontends::gui
