// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "services/clipboard.h"
#include "structure/project/clipboard_payload.h"
#include "utils/refusal.h"

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/typed_operation.h"
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

namespace detail
{

/** The wire name of @p type in clipboard query results. */
[[nodiscard]] inline std::string_view
clipboard_type_name (structure::project::ClipboardPayload::Type type)
{
  using Type = structure::project::ClipboardPayload::Type;
  switch (type)
    {
    case Type::ArrangerObjects:
      return "arranger_objects";
    case Type::Tracks:
      return "tracks";
    case Type::Plugins:
      return "plugins";
    }
  std::unreachable ();
}

} // namespace detail

/**
 * Describes the contents of the session clipboard. Query; takes no
 * arguments. Returns { empty: true, count: 0 } when the clipboard is
 * empty, or { empty: false, type, count, same_project } when it holds a
 * payload ("arranger_objects", "tracks" or "plugins").
 * Refuses with Unavailable when this session has no clipboard.
 */
inline const auto &
clipboard_get_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query, { "clipboard", "get" },
    "Describe the current contents of the clipboard", std::array<ParamSpec, 0>{},
    "Returns the contents of the clipboard: `empty` states whether "
    "the clipboard is empty and `count` is the number of roots, which "
    "is 0 when it is empty. When the clipboard holds a payload, "
    "`type` is `arranger_objects`, `tracks` or `plugins` and "
    "`same_project` states whether the payload comes from the current "
    "project.",
    [] (OperationContext &ctx) -> OperationReport {
      const auto  &env = ctx.environment ();
      const auto * clipboard = env.clipboard ();
      if (clipboard == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable, "this session has no clipboard");
        }
      const auto &payload = clipboard->payload ();
      if (!payload.has_value ())
        {
          return ctx.applied (
            nlohmann::json{
              { "empty", true },
              { "count", 0    }
          });
        }
      const auto project_id = env.project_id ();
      const bool same_project =
        !project_id.isEmpty () && payload->source_project_id () == project_id;
      return ctx.applied (
        nlohmann::json{
          { "empty",        false                                                        },
          { "type",         std::string (detail::clipboard_type_name (payload->type ())) },
          { "count",        payload->roots ().size ()                                    },
          { "same_project", same_project                                                 }
      });
    });
  return operation;
}

/** The clipboard.* operations. */
std::vector<Operation>
make_clipboard_operations ();

} // namespace zrythm::operations
