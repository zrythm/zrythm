// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstddef>
#include <vector>

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"

namespace zrythm::operations
{

namespace history_detail
{

/** The step an operation takes through the undo history. */
enum class HistoryStep
{
  Undo,
  Redo,
};

/**
 * Moves the undo history one step and builds the report.
 *
 * Refuses when there is no such step or the engine refused to run it;
 * the history is then unchanged. On success the result names the text
 * of the command the step moved, under "undone" or "redone".
 */
OperationReport
step (OperationContext &ctx, HistoryStep step);

} // namespace history_detail

/**
 * Undoes the last edit. Control; a dispatch must carry the expected
 * revision, because the step acts on the history the caller last saw.
 */
inline const auto &
history_undo_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, { "history", "undo" }, "Undo the last edit",
    std::array<ParamSpec, 0>{},
    "Returns the text of the command the step undid, under `undone`.",
    [] (OperationContext &ctx) -> OperationReport {
      return history_detail::step (ctx, history_detail::HistoryStep::Undo);
    },
    RevisionRequirement::Required);
  return operation;
}

/**
 * Applies the edit that was undone last. Control; a dispatch must carry
 * the expected revision, because the step acts on the history the
 * caller last saw.
 */
inline const auto &
history_redo_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, { "history", "redo" },
    "Redo the edit that was undone last", std::array<ParamSpec, 0>{},
    "Returns the text of the command the step redid, under `redone`.",
    [] (OperationContext &ctx) -> OperationReport {
      return history_detail::step (ctx, history_detail::HistoryStep::Redo);
    },
    RevisionRequirement::Required);
  return operation;
}

/** The history.* operations. */
std::vector<Operation>
make_history_operations ();

} // namespace zrythm::operations
