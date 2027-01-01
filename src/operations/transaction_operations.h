// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

#include "utils/utf8_string.h"

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"

namespace zrythm::operations
{

/** Longest label transaction.begin accepts, in bytes. */
inline constexpr std::size_t kMaxTransactionLabelBytes = 128;

/** The label of a transaction whose caller gave none. */
inline constexpr std::string_view kDefaultTransactionLabel = "Transaction";

/** The id of transaction.begin. */
inline constexpr OperationId
  kTransactionBeginId{ .group = "transaction", .function = "begin" };

/** The id of transaction.commit. */
inline constexpr OperationId
  kTransactionCommitId{ .group = "transaction", .function = "commit" };

/** The id of transaction.abort. */
inline constexpr OperationId
  kTransactionAbortId{ .group = "transaction", .function = "abort" };

namespace transaction_detail
{

/**
 * The handler of transaction.begin. @p label is the label the caller
 * gave, or no value.
 */
OperationReport
begin (OperationContext &ctx, const std::optional<utils::Utf8String> &label);

/** The handler of transaction.commit for the transaction with the id
 * @p id. */
OperationReport
commit (OperationContext &ctx, std::string_view id);

/** The handler of transaction.abort for the transaction with the id
 * @p id. */
OperationReport
abort (OperationContext &ctx, std::string_view id);

} // namespace transaction_detail

/**
 * Begins a transaction and returns its id in result.id. Control; takes
 * the name of the undo step the transaction becomes, which is
 * "Transaction" when absent.
 *
 * The edits that follow, up to transaction.commit or
 * transaction.abort, become one undo step. The caller of the dispatch
 * owns the transaction: until it ends, the Edits of every other
 * caller are refused with InvalidState. A dispatch that names no
 * caller is refused with InvalidState.
 *
 * A session has one transaction at a time. The call is refused with
 * InvalidState while a group of the undo history is open and while a
 * script runs. It is refused with InvalidState while asynchronous
 * work that ends with an edit runs, because the commands of that work
 * would land inside the transaction.
 */
inline const auto &
transaction_begin_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, kTransactionBeginId,
    "Begin a transaction: the edits that follow, up to transaction.commit "
    "or transaction.abort, become one undo step",
    std::array<ParamSpec, 1>{
      ParamSpec{
                .name = "label",
                .description =
          "Name of the undo step of the transaction; \"Transaction\" when absent" }
  },
    "Returns the UUID of the transaction, under `id`.",
    [] (
      OperationContext                                        &ctx,
      OptionalParam<StringParam<1, kMaxTransactionLabelBytes>> label)
      -> OperationReport {
      return transaction_detail::begin (ctx, label.value ());
    });
  return operation;
}

/**
 * Commits the transaction with the given id as one undo step. Control;
 * takes the id transaction.begin returned.
 *
 * Refuses with NotFound when no transaction with the id is open, with
 * InvalidState when the caller did not begin that transaction and
 * while work that ends with an edit runs inside it, and with
 * Unavailable when the undo stack refused to close it; the transaction
 * then stays open.
 */
inline const auto &
transaction_commit_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, kTransactionCommitId,
    "Commit the transaction as one undo step",
    std::array<ParamSpec, 1>{
      ParamSpec{
                .name = "id", .description = "The id transaction.begin returned" }
  },
    "Returns the UUID of the transaction, under `id`.",
    [] (OperationContext &ctx, UuidParam id) -> OperationReport {
      return transaction_detail::commit (ctx, id.uuid_string ());
    });
  return operation;
}

/**
 * Reverts the transaction with the given id: its edits are undone and
 * the history holds no entry for them. Control; takes the id
 * transaction.begin returned. The refusals are those of
 * transaction.commit.
 */
inline const auto &
transaction_abort_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, kTransactionAbortId,
    "Abort the transaction: its edits are reverted and leave no undo entry",
    std::array<ParamSpec, 1>{
      ParamSpec{
                .name = "id", .description = "The id transaction.begin returned" }
  },
    "Returns the UUID of the transaction, under `id`.",
    [] (OperationContext &ctx, UuidParam id) -> OperationReport {
      return transaction_detail::abort (ctx, id.uuid_string ());
    });
  return operation;
}

/** The transaction.* operations. */
std::vector<Operation>
make_transaction_operations ();

} // namespace zrythm::operations
