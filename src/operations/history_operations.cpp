// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <utility>

#include "operations/history_operations.h"
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

namespace history_detail
{

OperationReport
step (OperationContext &ctx, HistoryStep step)
{
  const bool undoing = step == HistoryStep::Undo;
  auto       moved = undoing ? ctx.undo_last () : ctx.redo_next ();
  if (!moved.has_value ())
    {
      return ctx.refused (moved.error ());
    }
  return ctx.applied (
    nlohmann::json{
      { undoing ? "undone" : "redone", std::move (*moved) }
  });
}

} // namespace history_detail

std::vector<Operation>
make_history_operations ()
{
  return {
    Operation{ history_undo_operation () },
    Operation{ history_redo_operation () },
  };
}

} // namespace zrythm::operations
