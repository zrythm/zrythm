// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "utils/refusal.h"
#include "utils/utf8_string.h"

#include "operations/app_operations.h"
#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/transaction_operations.h"
#include "operations/transaction_tracker.h"
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

namespace transaction_detail
{

OperationReport
begin (OperationContext &ctx, const std::optional<utils::Utf8String> &label)
{
  const auto &env = ctx.environment ();
  const auto &caller = ctx.caller ();
  if (!caller.has_value ())
    {
      return ctx.refused (
        utils::RefusalKind::InvalidState,
        "this dispatch names no caller: a transaction belongs to the caller "
        "that begins it");
    }
  // A script holds no group between two of its waits, and a transaction
  // begun then would catch the edits of its next step
  if (
    !env.transactions ().open ().has_value ()
    && env.jobs ().is_running (kAppRunScriptId))
    {
      return ctx.refused (
        utils::RefusalKind::InvalidState,
        "a script is running; wait for its job to end before beginning a "
        "transaction");
    }
  // The completion of running work would push its commands inside the
  // transaction
  if (env.jobs ().is_running_an_edit ())
    {
      return ctx.refused (
        utils::RefusalKind::InvalidState,
        "asynchronous work that ends with an edit is running; wait for its "
        "job to end before beginning a transaction");
    }
  auto begun = env.transactions ().begin_transaction (
    label.value_or (
      utils::Utf8String::from_utf8_encoded_string (kDefaultTransactionLabel)),
    *caller);
  if (!begun.has_value ())
    {
      return ctx.refused (begun.error ());
    }
  return ctx.applied (
    nlohmann::json{
      { "id", std::move (*begun) }
  });
}

namespace
{

/**
 * Ends the transaction with the id @p id: committed when @p commit is
 * true, reverted otherwise.
 */
OperationReport
end (OperationContext &ctx, std::string_view id, bool commit)
{
  const auto &env = ctx.environment ();
  // The completion of running work would push its commands after the
  // transaction ended
  if (env.jobs ().is_running_an_edit_of (id))
    {
      return ctx.refused (
        utils::RefusalKind::InvalidState,
        "asynchronous work that ends with an edit is running inside the "
        "transaction; wait for its job to end before ending the transaction");
    }
  const auto ended =
    commit
      ? env.transactions ().commit_transaction (id, ctx.caller ())
      : env.transactions ().abort_transaction (id, ctx.caller ());
  if (!ended.has_value ())
    {
      return ctx.refused (ended.error ());
    }
  return ctx.applied (
    nlohmann::json{
      { "id", std::string (id) }
  });
}

} // namespace

OperationReport
commit (OperationContext &ctx, std::string_view id)
{
  return end (ctx, id, true);
}

OperationReport
abort (OperationContext &ctx, std::string_view id)
{
  return end (ctx, id, false);
}

} // namespace transaction_detail

std::vector<Operation>
make_transaction_operations ()
{
  return {
    Operation{ transaction_begin_operation () },
    Operation{ transaction_commit_operation () },
    Operation{ transaction_abort_operation () },
  };
}

} // namespace zrythm::operations
