// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <chrono>
#include <expected>
#include <optional>
#include <string_view>
#include <utility>

#include "undo/undo_stack.h"
#include "utils/logger.h"
#include "utils/refusal.h"
#include "utils/utf8_string.h"

#include <QObject>
#include <QString>
#include <QUuid>

#include "operations/operation.h"
#include "operations/transaction_tracker.h"
#include <fmt/format.h>

namespace zrythm::operations
{

namespace
{

/** A refusal of @p kind with the message @p text. */
utils::RefusalReason
refusal (utils::RefusalKind kind, std::string_view text)
{
  return {
    .kind = kind, .text = utils::Utf8String::from_utf8_encoded_string (text)
  };
}

} // namespace

TransactionTracker::TransactionTracker (undo::UndoStack &stack, QObject * parent)
    : QObject (parent), stack_ (stack)
{
  idle_timer_.setSingleShot (true);
  QObject::connect (
    &idle_timer_, &QTimer::timeout, this, &TransactionTracker::abort_idle_group);
}

TransactionTracker::~TransactionTracker ()
{
  // The stack transaction of an open group must not outlive the stack
  commit_all ();
}

void
TransactionTracker::set_idle_timeout (std::chrono::milliseconds timeout)
{
  idle_timeout_ = timeout;
  restart_idle_timer ();
}

const std::optional<TransactionTracker::OpenGroup> &
TransactionTracker::open () const
{
  return open_;
}

std::string_view
TransactionTracker::open_id () const
{
  return open_.has_value () ? std::string_view (open_->id) : std::string_view{};
}

std::optional<utils::RefusalReason>
TransactionTracker::check_call (
  OperationKind                  kind,
  const std::optional<CallerId> &caller)
{
  if (!open_.has_value ())
    {
      return std::nullopt;
    }
  if (caller.has_value () && is_owner (*caller))
    {
      restart_idle_timer ();
      return std::nullopt;
    }
  if (kind != OperationKind::Edit)
    {
      return std::nullopt;
    }
  return refusal (
    utils::RefusalKind::InvalidState,
    fmt::format (
      "{}; only the caller that began it may edit until it ends",
      describe_open_group ()));
}

std::expected<std::string, utils::RefusalReason>
TransactionTracker::begin_transaction (
  const utils::Utf8String &label,
  const CallerId          &owner)
{
  if (owner.id.empty ())
    {
      return std::unexpected (refusal (
        utils::RefusalKind::InvalidState,
        "the caller has no id, so no transaction can belong to it"));
    }
  if (open_.has_value ())
    {
      if (!is_owner (owner))
        {
          return std::unexpected (another_caller_refusal ());
        }
      if (open_->purpose == Purpose::Transaction)
        {
          return std::unexpected (refusal (
            utils::RefusalKind::InvalidState,
            fmt::format (
              "this caller has a transaction open ('{}'); commit or abort it "
              "before beginning another",
              open_->label.view ())));
        }
      // The edits of the open script step become their own undo step
      if (!close (true))
        {
          return std::unexpected (refusal (
            utils::RefusalKind::Unavailable,
            "the undo step of the script could not be committed, so no "
            "transaction began"));
        }
    }
  auto transaction = stack_.begin_transaction (label.to_qstring ());
  if (!transaction.has_value ())
    {
      return std::unexpected (refusal (
        utils::RefusalKind::InvalidState,
        "the undo history is busy: a plain macro is open or a command is "
        "running"));
    }
  transaction_.emplace (std::move (*transaction));
  open_ = OpenGroup{
    .id = new_group_id (),
    .label = label,
    .owner = owner,
    .purpose = Purpose::Transaction
  };
  restart_idle_timer ();
  Q_EMIT changed ();
  return open_.value ().id;
}

std::expected<void, utils::RefusalReason>
TransactionTracker::commit_transaction (
  std::string_view               id,
  const std::optional<CallerId> &caller)
{
  return end_transaction (id, caller, true);
}

std::expected<void, utils::RefusalReason>
TransactionTracker::abort_transaction (
  std::string_view               id,
  const std::optional<CallerId> &caller)
{
  return end_transaction (id, caller, false);
}

std::expected<void, utils::RefusalReason>
TransactionTracker::end_transaction (
  std::string_view               id,
  const std::optional<CallerId> &caller,
  bool                           commit)
{
  if (
    !open_.has_value () || open_->purpose != Purpose::Transaction
    || open_->id != id)
    {
      return std::unexpected (refusal (
        utils::RefusalKind::NotFound,
        fmt::format ("no transaction with the id '{}' is open", id)));
    }
  if (!caller.has_value () || !is_owner (*caller))
    {
      return std::unexpected (refusal (
        utils::RefusalKind::InvalidState,
        fmt::format (
          "{}; only the caller that began it may end it",
          describe_open_group ())));
    }
  if (!close (commit))
    {
      return std::unexpected (refusal (
        utils::RefusalKind::Unavailable,
        fmt::format (
          "the transaction '{}' could not be {}; it stays open",
          open_.value ().label.view (), commit ? "committed" : "reverted")));
    }
  return {};
}

std::expected<void, utils::RefusalReason>
TransactionTracker::ensure_script_step (const QString &label, const CallerId &run)
{
  assert (!run.id.empty ());
  if (open_.has_value ())
    {
      if (!is_owner (run))
        {
          return std::unexpected (another_caller_refusal ());
        }
      // The run keeps the transaction or the step it has
      return {};
    }
  auto transaction = stack_.begin_transaction (label);
  if (!transaction.has_value ())
    {
      return std::unexpected (refusal (
        utils::RefusalKind::InvalidState,
        "the undo history is busy: a plain macro is open or a command is "
        "running"));
    }
  transaction_.emplace (std::move (*transaction));
  open_ = OpenGroup{
    .id = new_group_id (),
    .label = utils::Utf8String::from_qstring (label),
    .owner = run,
    .purpose = Purpose::ScriptStep
  };
  restart_idle_timer ();
  Q_EMIT changed ();
  return {};
}

bool
TransactionTracker::commit_script_step ()
{
  // A transaction stays open across the waits of the script
  if (!open_.has_value () || open_->purpose == Purpose::Transaction)
    {
      return true;
    }
  return close (true);
}

bool
TransactionTracker::end_of_run (const CallerId &run, bool commit)
{
  if (!is_owner (run))
    {
      return true;
    }
  return close_forced (commit);
}

void
TransactionTracker::commit_all ()
{
  if (open_.has_value ())
    {
      close_forced (true);
    }
}

bool
TransactionTracker::close (bool commit)
{
  assert (open_.has_value () && transaction_.has_value ());
  const bool ended = commit ? transaction_->commit () : transaction_->abort ();
  if (!ended)
    {
      // The stack logged why; the owner can try again
      restart_idle_timer ();
      return false;
    }
  end_open_group (!commit);
  return true;
}

bool
TransactionTracker::close_forced (bool commit)
{
  assert (open_.has_value () && transaction_.has_value ());
  const bool ended = commit ? transaction_->commit () : transaction_->abort ();
  if (!ended)
    {
      // The stack logs what becomes of the group when it is dropped
      z_critical (
        "The undo group '{}' of {} could not be {} and is dropped",
        open_->label.view (), describe_owner (),
        commit ? "committed" : "reverted");
    }
  // A commit the stack refused ends with the revert of the stack
  // transaction
  end_open_group (!commit || !ended);
  return ended;
}

void
TransactionTracker::end_open_group (bool was_reverted)
{
  assert (open_.has_value () && transaction_.has_value ());
  if (was_reverted)
    {
      Q_EMIT reverted (
        utils::Utf8String::from_utf8_encoded_string (open_.value ().id)
          .to_qstring ());
    }
  transaction_.reset ();
  open_.reset ();
  idle_timer_.stop ();
  Q_EMIT changed ();
}

void
TransactionTracker::restart_idle_timer ()
{
  if (open_.has_value () && idle_timeout_ > std::chrono::milliseconds::zero ())
    {
      idle_timer_.start (idle_timeout_);
      return;
    }
  idle_timer_.stop ();
}

void
TransactionTracker::abort_idle_group ()
{
  if (!open_.has_value ())
    {
      return;
    }
  const auto seconds =
    std::chrono::duration_cast<std::chrono::seconds> (idle_timeout_).count ();
  z_warning (
    "Reverting the {} '{}' of {}: {} seconds passed without a call from its "
    "owner",
    open_->purpose == Purpose::Transaction ? "transaction" : "undo step",
    open_->label.view (), describe_owner (), seconds);
  if (!close (false))
    {
      z_warning (
        "The undo stack refused to revert it; it is reverted when the idle "
        "time passes again");
    }
}

utils::RefusalReason
TransactionTracker::another_caller_refusal () const
{
  return refusal (
    utils::RefusalKind::InvalidState,
    fmt::format (
      "{}; only one undo group is open at a time", describe_open_group ()));
}

std::string
TransactionTracker::describe_open_group () const
{
  switch (open_.value ().purpose)
    {
    case Purpose::Transaction:
      return fmt::format (
        "a transaction of {} is open ('{}')", describe_owner (),
        open_.value ().label.view ());
    case Purpose::ScriptStep:
      return fmt::format ("the undo step of {} is open", describe_owner ());
    }
  std::unreachable ();
}

std::string_view
TransactionTracker::describe_owner () const
{
  const auto &name = open_.value ().owner.name;
  return name.empty ()
           ? std::string_view{ "another caller" }
           : std::string_view{ name };
}

std::string
TransactionTracker::new_group_id ()
{
  return utils::Utf8String::
    from_qstring (QUuid::createUuid ().toString (QUuid::WithoutBraces))
      .str ();
}

} // namespace zrythm::operations
