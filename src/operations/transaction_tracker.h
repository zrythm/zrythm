// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <chrono>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

#include "undo/undo_stack.h"
#include "utils/refusal.h"
#include "utils/utf8_string.h"

#include <QObject>
#include <QString>
#include <QTimer>

#include "operations/operation.h"

namespace zrythm::operations
{

/**
 * The undo group a session has open, and the caller that owns it.
 *
 * A group is one transaction of the undo stack: either a transaction
 * that a caller began with transaction.begin, or the undo step of the
 * script run in progress. A session has at most one group open. While
 * one is open, only its owner may edit: check_call() refuses the Edit
 * of every other caller.
 *
 * The tracker is used on the thread of the undo stack and is not
 * synchronized.
 */
class TransactionTracker : public QObject
{
  Q_OBJECT

public:
  /**
   * How long a group may stay open without a call from its owner
   * before the tracker reverts it. A session sets this as the idle
   * timeout.
   */
  static constexpr std::chrono::milliseconds kDefaultIdleTimeout{
    std::chrono::minutes{ 5 }
  };

  /** Why a group is open. */
  enum class Purpose
  {
    /** A caller groups its edits until it commits or aborts. */
    Transaction,
    /** A script run groups the edits between two of its waits. */
    ScriptStep,
  };

  /** The open group of the session, as plain data. */
  struct OpenGroup
  {
    /** The UUID of the group, without braces. */
    std::string id;
    /** The name of the group in the undo history and in messages. */
    utils::Utf8String label;
    /** The caller that began the group. */
    CallerId owner;
    Purpose  purpose{};
  };

  /**
   * Tracks the groups of @p stack.
   *
   * The tracker must be destroyed before the stack. It commits a group
   * that is open when it is destroyed. The idle timeout is 0 at first,
   * so a group stays open until its owner ends it.
   */
  explicit TransactionTracker (
    undo::UndoStack &stack,
    QObject *        parent = nullptr);
  ~TransactionTracker () override;

  /**
   * Sets how long a group may stay open without a call from its
   * owner. Each call of the owner starts the time again. When the time
   * passed, the tracker reverts the open group and logs a warning. A
   * timeout of 0 lets a group stay open until its owner ends it.
   */
  void set_idle_timeout (std::chrono::milliseconds timeout);

  /** How long a group may stay open without a call from its owner. */
  [[nodiscard]] std::chrono::milliseconds idle_timeout () const
  {
    return idle_timeout_;
  }

  /** The open group, or no value when none is open. */
  [[nodiscard]] const std::optional<OpenGroup> &open () const;

  /** The id of the open group; empty when none is open. */
  [[nodiscard]] std::string_view open_id () const;

  /**
   * Returns why @p caller cannot run an operation of @p kind, or no
   * value when it can.
   *
   * The owner of the open group is known by the id of its caller: a
   * call with that id is a call of the owner, whatever name the caller
   * has. A call of the owner starts the idle time again. While a group
   * is open, an Edit of any other caller, also of a dispatch that
   * names no caller, is refused with InvalidState. The other kinds are
   * never refused here.
   */
  [[nodiscard]] std::optional<utils::RefusalReason>
  check_call (OperationKind kind, const std::optional<CallerId> &caller);

  /**
   * Begins a transaction named @p label for @p owner and returns its
   * id.
   *
   * Refuses with InvalidState when @p owner has no id, while another
   * caller has a group open, and while @p owner has a transaction
   * open. A script step of @p owner is committed first, so its edits
   * are their own undo step; when the stack refuses to commit the
   * step, the call refuses with Unavailable and nothing changes.
   * Refuses with InvalidState when the stack cannot open a group: a
   * plain macro is open or a command is running.
   */
  [[nodiscard]] std::expected<std::string, utils::RefusalReason>
  begin_transaction (const utils::Utf8String &label, const CallerId &owner);

  /**
   * Commits the transaction with the id @p id as one undo step.
   *
   * Refuses with NotFound when no transaction with that id is open,
   * with InvalidState when @p caller did not begin the transaction,
   * and with Unavailable when the stack refused to close it; the
   * transaction then stays open and the call can be made again.
   */
  [[nodiscard]] std::expected<void, utils::RefusalReason>
  commit_transaction (std::string_view id, const std::optional<CallerId> &caller);

  /**
   * Reverts the transaction with the id @p id and leaves no entry in
   * the history. The refusals are those of commit_transaction().
   */
  [[nodiscard]] std::expected<void, utils::RefusalReason>
  abort_transaction (std::string_view id, const std::optional<CallerId> &caller);

  /**
   * Makes sure the script run @p run has a group: the transaction or
   * the step it has, or a new step named @p label.
   *
   * Refuses with InvalidState while another caller has a group open,
   * and when the stack cannot open a step: a plain macro is open or a
   * command is running.
   *
   * @pre @p run has an id.
   */
  [[nodiscard]] std::expected<void, utils::RefusalReason>
  ensure_script_step (const QString &label, const CallerId &run);

  /**
   * Commits the open step of a script. A transaction stays open.
   *
   * @return False when a script step is still open after the call:
   * the stack refused to commit it.
   */
  [[nodiscard]] bool commit_script_step ();

  /**
   * Ends the group of the script run @p run: committed when @p commit
   * is true, reverted otherwise. A group of another caller stays open.
   * A group the stack refused to end the way asked is dropped, and
   * the stack transaction reverts it.
   *
   * @return False when a group of @p run was open and the stack
   * refused to end it the way asked.
   */
  [[nodiscard]] bool end_of_run (const CallerId &run, bool commit);

  /**
   * Commits the open group, whichever caller began it and for
   * whatever purpose. The stack transaction reverts a group the stack
   * refuses to commit.
   */
  void commit_all ();

Q_SIGNALS:
  /** A group opened or ended. */
  void changed ();

  /** The group with the id @p id was reverted. */
  void reverted (const QString &id);

private:
  /**
   * Ends the transaction with the id @p id: committed when @p commit
   * is true, reverted otherwise. The refusals are those of
   * commit_transaction().
   */
  [[nodiscard]] std::expected<void, utils::RefusalReason> end_transaction (
    std::string_view               id,
    const std::optional<CallerId> &caller,
    bool                           commit);

  /** Whether @p caller is the owner of the open group, by id. */
  [[nodiscard]] bool is_owner (const CallerId &caller) const
  {
    return open_.has_value () && open_.value ().owner.id == caller.id;
  }

  /**
   * Ends the open group the way @p commit names. The group stays open
   * and its idle time starts again when the stack refused.
   */
  [[nodiscard]] bool close (bool commit);

  /**
   * Ends the open group the way @p commit names, whatever the stack
   * says: the stack transaction reverts a group it did not end.
   *
   * @return Whether the stack ended the group the way asked.
   */
  bool close_forced (bool commit);

  /** Forgets the open group and reports the end: reverted() when @p
   * was_reverted is true, then changed(). */
  void end_open_group (bool was_reverted);

  /**
   * Starts the idle time of the open group again, or stops the timer
   * when no group is open or the timeout is 0.
   */
  void restart_idle_timer ();

  /** Reverts the open group when its idle time passed. */
  void abort_idle_group ();

  /**
   * The refusal of a caller that needs the undo history while another
   * caller has a group open.
   */
  [[nodiscard]] utils::RefusalReason another_caller_refusal () const;

  /**
   * The open group in a message, for example "a transaction of the
   * MCP client 'claude' is open ('Batch')".
   */
  [[nodiscard]] std::string describe_open_group () const;

  /**
   * The owner of the open group in a message. An owner without a name
   * is "another caller".
   */
  [[nodiscard]] std::string_view describe_owner () const;

  /** A new id for a group: a UUID, without braces. */
  [[nodiscard]] static std::string new_group_id ();

  undo::UndoStack &stack_;

  /** The open group; the stack transaction below is open with it. */
  std::optional<OpenGroup> open_;

  /**
   * The transaction of the stack that holds the commands of the open
   * group.
   */
  std::optional<undo::UndoStack::Transaction> transaction_;

  std::chrono::milliseconds idle_timeout_{};

  /** Counts the idle time of the open group. */
  QTimer idle_timer_;
};

} // namespace zrythm::operations
