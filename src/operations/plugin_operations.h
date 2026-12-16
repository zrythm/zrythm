// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "plugins/plugin_catalog.h"
#include "plugins/plugin_descriptor.h"
#include "plugins/plugin_protocol.h"
#include "utils/hash.h"
#include "utils/utf8_string.h"
#include "utils/views.h"

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/pagination.h"
#include "operations/param_types.h"
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

/** The id of plugin.list. */
inline constexpr OperationId kPluginListId{ "plugin", "list" };

namespace detail
{

/** @p descriptor as the object plugin.list returns for it. */
inline nlohmann::json
describe_plugin_descriptor (const plugins::PluginDescriptor &descriptor)
{
  const auto identity = descriptor.identity ();
  return nlohmann::json{
    { "protocol",         plugins::Protocol::to_string (identity.protocol_) },
    { "path_or_id",       descriptor.source_identifier ().str ()            },
    { "unique_id",        identity.unique_id_.str ()                        },
    { "name",             descriptor.name_.str ()                           },
    { "author",           descriptor.author_.str ()                         },
    { "category",         descriptor.category_str_.str ()                   },
    { "is_instrument",    descriptor.isInstrument ()                        },
    { "is_midi_modifier", descriptor.isMidiModifier ()                      },
    { "is_modulator",     descriptor.isModulator ()                         },
    { "is_effect",        descriptor.isEffect ()                            },
  };
}

} // namespace detail

/**
 * Lists the plugins installed on this system. Query; takes an
 * optional page limit and an opaque cursor from a previous
 * response's next_cursor.
 *
 * Returns one page of plugin summaries in catalog order, with the
 * total number of installed plugins, the cursor to the next page, and
 * whether the catalog changed since the cursor was made. A scan that
 * adds or removes plugins shifts the rows, so a page that follows a
 * cursor can serve a plugin twice or skip one; revision_changed
 * reports that, and a caller that needs a consistent list restarts
 * from the first page.
 *
 * Each summary carries the identity of the plugin: `protocol`, the
 * name of the plugin format, and `unique_id`, the identifier the
 * format gives the plugin, such as an LV2 URI or a CLAP id. It also
 * carries `path_or_id`, where this copy of the plugin is installed:
 * the path of the file or bundle, or the key of a plugin bundled with
 * Zrythm. The summary carries the name, author and category of the
 * plugin as well, and the flags that tell where it can be added.
 * Refuses with Unavailable in a session that has no plugin catalog.
 */
inline const auto &
plugin_list_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query, kPluginListId,
    "List the plugins installed on this system",
    std::array<ParamSpec, 2>{
      { { "limit", "Maximum number of plugins to return" },
       { "cursor",
          "Opaque pagination cursor from a previous response's next_cursor" } }
  },
    [] (OperationContext &ctx, LimitParam limit, CursorParam cursor)
      -> OperationReport {
      const auto * catalog = ctx.environment ().plugins ().catalog ();
      if (catalog == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable,
            "this session has no plugin catalog");
        }
      // The snapshot holds the descriptors and the revision of the
      // list together, so a page is built from one state of the catalog
      const auto  snapshot = catalog->snapshot ();
      PageBuilder page (limit, cursor, snapshot.revision);
      for (
        const auto &[row, descriptor] :
        snapshot.descriptors | utils::views::enumerate)
        {
          // The row orders the page and is unique in the snapshot. The
          // digest of the identifier fills the second part of the cursor
          // pair and stays short enough for the cursor
          page.consider (
            static_cast<std::uint64_t> (row),
            utils::hash::to_string (
              utils::hash::get_string_hash (descriptor->unique_id_.str ())),
            [&descriptor] {
              return detail::describe_plugin_descriptor (*descriptor);
            });
        }
      return ctx.applied (page.finish (
        static_cast<std::uint64_t> (snapshot.descriptors.size ())));
    });
  return operation;
}

/** The plugin.* operations. */
std::vector<Operation>
make_plugin_operations ();

} // namespace zrythm::operations
