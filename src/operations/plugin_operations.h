// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "plugins/plugin_descriptor.h"
#include "plugins/plugin_group.h"
#include "plugins/plugin_protocol.h"
#include "utils/hash.h"
#include "utils/refusal.h"
#include "utils/utf8_string.h"
#include "utils/views.h"

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/pagination.h"
#include "operations/param_types.h"
#include <nlohmann/json.hpp>

namespace zrythm::structure::tracks
{
class Track;
}

namespace zrythm::operations
{

/** The id of plugin.list. */
inline constexpr OperationId kPluginListId{ "plugin", "list" };

/** The id of plugin.add. */
inline constexpr OperationId kPluginAddId{ "plugin", "add" };

namespace detail
{

/**
 * @p descriptor as the object plugin.list returns for it. It carries
 * `path_or_id` when the descriptor has an install location.
 */
inline nlohmann::json
describe_plugin_descriptor (const plugins::PluginDescriptor &descriptor)
{
  const auto identity = descriptor.identity ();
  auto       entry = nlohmann::json{
    { "protocol",         plugins::Protocol::to_string (identity.protocol_) },
    { "unique_id",        identity.unique_id_.str ()                        },
    { "name",             descriptor.name_.str ()                           },
    { "author",           descriptor.author_.str ()                         },
    { "category",         descriptor.category_str_.str ()                   },
    { "is_instrument",    descriptor.isInstrument ()                        },
    { "is_midi_modifier", descriptor.isMidiModifier ()                      },
    { "is_modulator",     descriptor.isModulator ()                         },
    { "is_effect",        descriptor.isEffect ()                            },
  };
  const auto location = descriptor.source_identifier ();
  if (!location.empty ())
    {
      entry["path_or_id"] = location.str ();
    }
  return entry;
}

/**
 * The plugins of @p group in group order, each with its UUID and its
 * name. A null @p group gives an empty list.
 */
[[nodiscard]] nlohmann::json
describe_plugins (const plugins::PluginGroup * group);

/**
 * Adds the installed plugin @p requested names: to @p track at @p
 * index, or to the target the category of the plugin picks when no
 * track is given. plugin_add_operation() states the contract.
 */
[[nodiscard]] OperationReport
add_plugin (
  OperationContext                         &ctx,
  const PluginDescriptorRef                &requested,
  std::optional<structure::tracks::Track *> track,
  std::optional<int>                        index);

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
 * format gives the plugin, such as an LV2 URI or a CLAP id. When the
 * plugin has an install location, the summary also carries it in
 * `path_or_id`: the path of the file or bundle, or the key of a plugin
 * bundled with Zrythm. The summary carries the name, author and
 * category of the plugin as well, and the flags that tell where it can
 * be added. Refuses with Unavailable in a session that has no plugin
 * catalog.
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

/**
 * Adds an installed plugin to the project. Edit; takes the plugin as
 * the fields plugin.list reports (its format, the identifier the
 * format gives it, and optionally where the copy to use is installed),
 * and optionally the track to add it to and the position it takes in
 * the group of the track, counted from 0. Without a track, the
 * operation creates a track of the type the plugin needs: an
 * instrument track, a MIDI bus or an audio bus. A modulator without a
 * track goes to the rack of the modulators that belong to no track,
 * and `index` then is its position in that rack.
 *
 * The plugin joins its group when its instantiation ended. The report
 * carries the instantiation as a job, and the result carries the UUID
 * of the plugin in `plugin`, the UUID of its track in `track` (null in
 * the rack of no track) and the name of its group in `group`. A plugin
 * that fails to instantiate changes nothing and fails the job with the
 * error of the plugin. When the instantiation ended before the
 * operation returned, the plugin is in its group and the report
 * carries no job.
 *
 * Refuses with Unavailable in a session that cannot instantiate
 * plugins, with NotFound when no installed plugin matches, with
 * Unsupported when the track cannot host a plugin of that category,
 * and with OutOfRange when the position is past the end of the group.
 */
inline const auto &
plugin_add_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, kPluginAddId,
    "Add an installed plugin to a track, or to a new track of the type it "
    "needs",
    std::array<ParamSpec, 3>{
      { { "descriptor",
          "The plugin to add: its format and its identifier, as plugin.list "
          "reports them" },
       { "track",
          "UUID of the track to add the plugin to; absent adds the plugin "
          "to a new track" },
       { "index",
          "Position of the plugin in its group, counting from 0; absent puts "
          "it at the end" } }
  },
    [] (
      OperationContext &ctx, PluginDescriptorParam descriptor,
      OptionalParam<TrackParam> track,
      OptionalParam<BoundedIntParam<0, (std::numeric_limits<int>::max) ()>>
        index) -> OperationReport {
      return detail::add_plugin (
        ctx, descriptor.value (), track.value (), index.value ());
    });
  return operation;
}

/** The plugin.* operations. */
std::vector<Operation>
make_plugin_operations ();

} // namespace zrythm::operations
