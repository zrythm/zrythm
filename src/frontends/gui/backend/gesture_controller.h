// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <QObject>
#include <QString>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::operations
{
class OperationDispatcher;
}

namespace zrythm::frontends::gui
{

/**
 * @brief Groups the edits of a gesture of the user into one undo step.
 *
 * A gesture is a transaction of the operations: beginGesture() begins
 * it, commitGesture() ends it as one undo step, and abortGesture()
 * reverts it. A gesture that gets no transaction has no group of its
 * own: its edits join the group of the undo history that is open, or
 * form undo steps of their own.
 *
 * The controller runs on the thread of the session.
 */
class GestureController : public QObject
{
  Q_OBJECT
  Q_PROPERTY (
    QString openGesture READ openGesture NOTIFY openGestureChanged FINAL)
  QML_ELEMENT
  QML_UNCREATABLE ("One instance per project")

public:
  explicit GestureController (
    operations::OperationDispatcher &operation_dispatcher,
    QObject *                        parent = nullptr);

  /**
   * @brief Begins the gesture named @p label and returns the id of its
   * transaction.
   *
   * A gesture that is still open is committed first, with a warning in
   * the log. When the undo stack refuses that commit, the gesture stays
   * open and the new gesture gets no transaction. Returns an empty
   * string when transaction.begin refused the gesture; the refusal is
   * logged.
   */
  Q_INVOKABLE QString beginGesture (const QString &label);

  /**
   * @brief Commits the gesture with the id @p id as one undo step.
   *
   * @return Whether the gesture was open and ended. False when the
   * gesture ended before, and when the undo stack refused to commit
   * it; the gesture then stays open, and the refusal is logged.
   */
  Q_INVOKABLE bool commitGesture (const QString &id);

  /**
   * @brief Reverts the gesture with the id @p id: its edits are undone
   * and leave no undo step.
   *
   * @return Whether the gesture was open and ended. False when the
   * gesture ended before, and when the undo stack refused to revert
   * it; the gesture then stays open, and the refusal is logged.
   */
  Q_INVOKABLE bool abortGesture (const QString &id);

  /** The id of the open gesture, or an empty string. */
  [[nodiscard]] QString openGesture () const { return open_gesture_; }

Q_SIGNALS:
  /** The open gesture changed. */
  void openGestureChanged ();

private:
  /**
   * @brief Ends the gesture with the id @p id when it is the open one:
   * committed when @p commit is true, reverted otherwise.
   *
   * @return Whether the gesture was open and ended.
   */
  bool end_gesture (const QString &id, bool commit);

  /**
   * @brief Ends the open gesture: committed when @p commit is true,
   * reverted otherwise.
   *
   * @return Whether the gesture ended.
   */
  bool end_open_gesture (bool commit);

  /** Forgets the open gesture when the tracker ended it. */
  void forget_ended_gesture ();

  void set_open_gesture (const QString &id);

  operations::OperationDispatcher &operation_dispatcher_;
  QString                          open_gesture_;
};

} // namespace zrythm::frontends::gui
