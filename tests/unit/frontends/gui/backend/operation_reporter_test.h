// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <ranges>
#include <vector>

#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/operation_reporter.h"
#include "undo/undo_stack.h"
#include "utils/qt.h"

namespace zrythm::frontends::gui
{

/**
 * @brief A notification center with an operation reporter over an undo
 * stack, and the notifications the reporter posted.
 *
 * A test creates the harness after its undo stack and hands reporter()
 * to the shells it creates, which must not outlive the harness. A Qt
 * application must be running.
 */
class OperationReporterHarness
{
public:
  explicit OperationReporterHarness (undo::UndoStack &undo_stack)
      : center_ (utils::make_qobject_unique<NotificationCenter> ()),
        reporter_ (
          utils::make_qobject_unique<OperationReporter> (undo_stack, *center_))
  {
  }

  OperationReporter * reporter () const { return reporter_.get (); }

  /** The center the reporter posts to. */
  NotificationCenter * center () const { return center_.get (); }

  /** The notifications posted so far, oldest first. */
  [[nodiscard]] std::vector<Notification *> posted () const
  {
    return center_->history ()->entries () | std::views::reverse
           | std::ranges::to<std::vector<Notification *>> ();
  }

  /** The notifications posted so far whose severity is @p severity. */
  [[nodiscard]] std::vector<Notification *>
  posted_with (Notification::Severity severity) const
  {
    return posted ()
           | std::views::filter ([severity] (const Notification * notification) {
               return notification->severity () == severity;
             })
           | std::ranges::to<std::vector> ();
  }

  /** The errors posted so far, oldest first. */
  [[nodiscard]] std::vector<Notification *> errors () const
  {
    return posted_with (Notification::Error);
  }

  /** The warnings posted so far, oldest first. */
  [[nodiscard]] std::vector<Notification *> warnings () const
  {
    return posted_with (Notification::Warning);
  }

  /** Forgets the notifications posted so far. */
  void clear () { center_->clearHistory (); }

private:
  utils::QObjectUniquePtr<NotificationCenter> center_;
  utils::QObjectUniquePtr<OperationReporter>  reporter_;
};

} // namespace zrythm::frontends::gui
