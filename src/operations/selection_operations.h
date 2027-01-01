// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <utility>
#include <vector>

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

/**
 * Returns the objects the user selected in a view. Query; takes the
 * scope. Returns them as "items" of UUID and kind, in view order.
 *
 * A scope without an open view returns no items. A session without
 * views refuses with Unavailable.
 */
inline const auto &
selection_get_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query, { "selection", "get" },
    "Return the objects the user selected in a view",
    std::array<ParamSpec, 1>{
      { { "scope",
          "The view: timeline, midi_editor, automation_editor, chord_editor, "
          "audio_editor, track or plugin" } } },
    "Returns the objects selected in the given view under `items`, "
    "each an object with the object's UUID under `uuid` and its kind "
    "under `kind`, in view order.",
    [] (OperationContext &ctx, SelectionScopeParam scope) -> OperationReport {
      auto items = ctx.environment ().selected_items (scope.value ());
      if (!items.has_value ())
        {
          return ctx.refused (items.error ());
        }
      auto json_items = nlohmann::json::array ();
      for (const auto &item : *items)
        {
          json_items.push_back (
            nlohmann::json{
              { "uuid", item.uuid },
              { "kind", item.kind }
          });
        }
      return ctx.applied (
        nlohmann::json{
          { "items", std::move (json_items) }
      });
    });
  return operation;
}

/** The selection.* operations. */
std::vector<Operation>
make_selection_operations ();

} // namespace zrythm::operations
