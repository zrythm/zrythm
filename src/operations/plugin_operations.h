// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "plugins/plugin.h"
#include "plugins/plugin_catalog.h"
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

/** The id of plugin.get. */
inline constexpr OperationId kPluginGetId{ "plugin", "get" };

/** The id of plugin.remove. */
inline constexpr OperationId kPluginRemoveId{ "plugin", "remove" };

/** The id of plugin.move. */
inline constexpr OperationId kPluginMoveId{ "plugin", "move" };

/** The id of plugin.copy. */
inline constexpr OperationId kPluginCopyId{ "plugin", "copy" };

/** The id of plugin.cut. */
inline constexpr OperationId kPluginCutId{ "plugin", "cut" };

/** The id of plugin.paste. */
inline constexpr OperationId kPluginPasteId{ "plugin", "paste" };

/** The id of plugin.duplicate. */
inline constexpr OperationId kPluginDuplicateId{ "plugin", "duplicate" };

/** The id of plugin.replace. */
inline constexpr OperationId kPluginReplaceId{ "plugin", "replace" };

/** The id of modulator.list. */
inline constexpr OperationId kModulatorListId{ "modulator", "list" };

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

/**
 * Describes @p plugin under the contract of plugin_get_operation()
 * and returns the report of the call.
 */
[[nodiscard]] OperationReport
describe_plugin (OperationContext &ctx, const plugins::Plugin &plugin);

/**
 * Removes @p plugins under the contract of plugin_remove_operation()
 * and returns the report of the call.
 */
[[nodiscard]] OperationReport
remove_plugins (
  OperationContext                  &ctx,
  std::span<plugins::Plugin * const> plugins);

/**
 * Moves @p plugins to the group of the kind @p group of @p track at
 * @p index under the contract of plugin_move_operation() and returns
 * the report of the call.
 */
[[nodiscard]] OperationReport
move_plugins (
  OperationContext                         &ctx,
  std::span<plugins::Plugin * const>        plugins,
  std::optional<structure::tracks::Track *> track,
  plugins::PluginGroup::DeviceGroupType     group,
  std::optional<int>                        index);

/**
 * Copies @p plugins to the clipboard under the contract of
 * plugin_copy_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
copy_plugins (OperationContext &ctx, std::span<plugins::Plugin * const> plugins);

/**
 * Cuts @p plugins to the clipboard under the contract of
 * plugin_cut_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
cut_plugins (OperationContext &ctx, std::span<plugins::Plugin * const> plugins);

/**
 * Pastes the plugins of the clipboard to the group of the kind @p
 * group of @p track at @p index under the contract of
 * plugin_paste_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
paste_plugins (
  OperationContext                         &ctx,
  std::optional<structure::tracks::Track *> track,
  plugins::PluginGroup::DeviceGroupType     group,
  std::optional<int>                        index);

/**
 * Duplicates @p plugins under the contract of
 * plugin_duplicate_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
duplicate_plugins (
  OperationContext                  &ctx,
  std::span<plugins::Plugin * const> plugins);

/**
 * Replaces @p plugin with the installed plugin @p requested under the
 * contract of plugin_replace_operation() and returns the report of
 * the call.
 */
[[nodiscard]] OperationReport
replace_plugin (
  OperationContext          &ctx,
  plugins::Plugin           &plugin,
  const PluginDescriptorRef &requested);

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
    "Returns one page of installed plugins. `items` holds one object "
    "per plugin with `protocol`, `unique_id`, `name`, `author`, "
    "`category`, the flags `is_instrument`, `is_midi_modifier`, "
    "`is_modulator` and `is_effect`, and `path_or_id` when the plugin "
    "has an install location. `total_count` is the number of "
    "installed plugins, `next_cursor` is the cursor of the next page "
    "or null on the last page, and `revision_changed` states whether "
    "the catalog changed since the cursor was made.",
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
 * Unsupported when the track cannot host a plugin of that category or
 * already holds an instrument, and with OutOfRange when the position
 * is past the end of the group.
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
    "Returns the UUID of the new plugin under `plugin`, the name of "
    "its group under `group`, and under `track` the UUID of the given "
    "track, or null when the call creates a track or targets the rack "
    "of modulators that belong to no track. The call starts a job for "
    "the instantiation; after the job succeeded, the report of the "
    "job holds the same keys, and `track` names the track the plugin "
    "joined, including a track the call created, or null in the rack "
    "of modulators that belong to no track. When the instantiation "
    "ended before the call returned, the report holds the final "
    "result and no job.",
    [] (
      OperationContext &ctx, PluginDescriptorParam descriptor,
      OptionalParam<TrackParam> track,
      OptionalParam<IndexParam> index) -> OperationReport {
      return detail::add_plugin (
        ctx, descriptor.value (), track.value (), index.value ());
    });
  return operation;
}

/**
 * Describes a plugin of the project. Query; takes the plugin. Returns
 * its UUID, its name, its identity (the format and the identifier the
 * format gives it) and its category as plugin.list reports them for
 * the installed plugin, the UUID of its track in `track` (null in the
 * rack of the modulators that belong to no track), the name of its
 * group in `group`, its position in the group in `index`, counting
 * from 0, whether it is bypassed, its instantiation status in
 * `instantiation_status` (`pending`, `successful` or `failed`) and its
 * parameters in `parameters` (the UUID and the label of each).
 *
 * Refuses with NotFound when no plugin with that UUID is registered
 * and when the plugin is in no plugin group, for example while its
 * instantiation runs after plugin.add.
 */
inline const auto &
plugin_get_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query, kPluginGetId,
    "Describe a plugin: its group, its state and its parameters",
    std::array<ParamSpec, 1>{ { { "plugin", "UUID of the plugin" } } },
    "Returns the plugin's UUID under `uuid`, its name under `name`, "
    "its identity under `identity` as an object with `protocol` and "
    "`unique_id`, and its category under `category`. Returns its "
    "track UUID under `track` (null in the rack of modulators that "
    "belong to no track), its group name under `group`, its 0-based "
    "position in the group under `index`, whether it is bypassed "
    "under `bypassed`, its instantiation status under "
    "`instantiation_status` and its parameters under `parameters`, "
    "each with `uuid` and `label`.",
    [] (OperationContext &ctx, PluginParam plugin) -> OperationReport {
      return detail::describe_plugin (ctx, *plugin.value ());
    });
  return operation;
}

/**
 * Lists the modulators that belong to no track. Query; takes no
 * arguments. Returns the UUID and the name of each modulator of the
 * rack, in rack order, in `modulators`. Refuses with Unavailable in a
 * session that has no such rack.
 */
inline const auto &
modulator_list_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query, kModulatorListId,
    "List the modulators that belong to no track", std::array<ParamSpec, 0>{},
    "Returns the modulators of the rack under `modulators`, each an "
    "object with the modulator's UUID under `uuid` and its name under "
    "`name`, in rack order.",
    [] (OperationContext &ctx) -> OperationReport {
      const auto * rack = ctx.environment ().plugins ().global_modulators ();
      if (rack == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable,
            "this session has no rack for the modulators that belong to no "
            "track");
        }
      return ctx.applied (
        nlohmann::json{
          { "modulators", detail::describe_plugins (rack) }
      });
    });
  return operation;
}

/**
 * Removes one or more plugins from the project. Edit; takes the
 * plugins (at least one, each named once). Each plugin leaves the
 * group that holds it with its port connections and its automation
 * tracks. One call is one undo step, "Remove N Plugin(s)". Returns
 * the UUIDs of the removed plugins in `plugins` and lists each as an
 * object the call changed.
 *
 * Refuses the whole call, and removes nothing, when the list names a
 * plugin twice (InvalidParameter) or a plugin that is in no plugin
 * group (NotFound).
 */
inline const auto &
plugin_remove_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, kPluginRemoveId,
    "Remove one or more plugins from the project",
    std::array<ParamSpec, 1>{
      { { "plugins", "UUIDs of the plugins to remove (1 to 1000)" } } },
    "Returns the UUIDs of the removed plugins under `plugins`.",
    [] (OperationContext &ctx, PluginsParam plugins) -> OperationReport {
      return detail::remove_plugins (ctx, plugins.value ());
    });
  return operation;
}

/**
 * Moves one or more plugins to another group, or to another position
 * in their group. Edit; takes the plugins (at least one, each named
 * once), the target group (`instrument`, `midi_fx`, `inserts` or
 * `modulators`) and optionally the track that holds the target group
 * and the position the first plugin takes in it, counting from 0;
 * without a position the plugins go to the end of the group. The
 * plugins keep the order of their group when they come from one group.
 * The automation tracks of each plugin follow it to the target track.
 * Without a track the target is the rack of the modulators that belong
 * to no track, which takes modulators only. One call is one undo step,
 * "Move N Plugin(s)". The result carries the UUIDs of the moved
 * plugins in `plugins`, the UUID of the track in `track` (null in the
 * rack of the modulators that belong to no track) and the name of the
 * group in `group`, and lists each plugin as an object the call
 * changed.
 *
 * Refuses the whole call, and moves nothing, when the list names a
 * plugin twice (InvalidParameter), names a plugin that is in no plugin
 * group (NotFound), when a plugin is not of the kind the target group
 * takes or the track cannot host it, when the target is an instrument
 * group that would hold more than one instrument, or when the target
 * is a group other than the modulators and no track is given
 * (Unsupported), and when the position is past the end of the target
 * group (OutOfRange).
 */
inline const auto &
plugin_move_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, kPluginMoveId,
    "Move one or more plugins to another group, or to another position",
    std::array<ParamSpec, 4>{
      { { "plugins", "UUIDs of the plugins to move (1 to 1000)" },
       { "track",
          "UUID of the track that holds the target group; absent names the "
          "rack of the modulators that belong to no track" },
       { "group",
          "The group to move the plugins into: instrument, midi_fx, inserts "
          "or modulators" },
       { "index",
          "Position of the first plugin in the target group, counting from "
          "0; absent puts the plugins at the end" } }
  },
    "Returns the UUIDs of the moved plugins under `plugins`, the UUID "
    "of the track under `track` (null for the rack of modulators that "
    "belong to no track) and the name of the group under `group`.",
    [] (
      OperationContext &ctx, PluginsParam plugins,
      OptionalParam<TrackParam> track, PluginGroupParam group,
      OptionalParam<IndexParam> index) -> OperationReport {
      return detail::move_plugins (
        ctx, plugins.value (), track.value (), group.value (), index.value ());
    });
  return operation;
}

/**
 * Copies plugins to the clipboard. Control; takes the plugins (at
 * least one, each named once). Each plugin goes to the clipboard with
 * its ports and its parameters. Pushes no undo step. Returns the UUIDs
 * of the copied plugins in `plugins`.
 *
 * Refuses the whole call, and leaves the clipboard unchanged, when
 * this session has no clipboard (Unavailable), when the list names a
 * plugin twice (InvalidParameter) or a plugin that is in no plugin
 * group (NotFound), when serialization fails (InvalidState), or when
 * the encoded payload exceeds the clipboard size limit (OutOfRange).
 */
inline const auto &
plugin_copy_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, kPluginCopyId, "Copy plugins to the clipboard",
    std::array<ParamSpec, 1>{
      { { "plugins", "UUIDs of the plugins to copy (1 to 1000)" } } },
    "Returns the UUIDs of the copied plugins under `plugins`.",
    [] (OperationContext &ctx, PluginsParam plugins) -> OperationReport {
      return detail::copy_plugins (ctx, plugins.value ());
    });
  return operation;
}

/**
 * Cuts plugins to the clipboard and removes them from the project.
 * Edit; takes the plugins (at least one, each named once). The call
 * copies them as plugin.copy does and then removes them as
 * plugin.remove does. One call is one undo step, "Cut N Plugins".
 * Returns the UUIDs of the cut plugins in `plugins` and lists each as
 * an object the call changed.
 *
 * Refuses the whole call, leaving both the project and the clipboard
 * unchanged, for the reasons plugin.copy refuses. When the undo stack
 * refuses the removal, the report is an error and the clipboard stays
 * unchanged.
 */
inline const auto &
plugin_cut_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, kPluginCutId,
    "Cut plugins to the clipboard and remove them from the project",
    std::array<ParamSpec, 1>{
      { { "plugins", "UUIDs of the plugins to cut (1 to 1000)" } } },
    "Returns the UUIDs of the cut plugins under `plugins`.",
    [] (OperationContext &ctx, PluginsParam plugins) -> OperationReport {
      return detail::cut_plugins (ctx, plugins.value ());
    });
  return operation;
}

/**
 * Pastes the plugins of the clipboard into a group. Edit; takes the
 * target group (`instrument`, `midi_fx`, `inserts` or `modulators`)
 * and optionally the track that holds the target group and the
 * position the first plugin takes in it, counting from 0; without a
 * position the plugins go to the end of the group. Without a track the
 * target is the rack of the modulators that belong to no track, which
 * takes modulators only.
 *
 * Every plugin of the clipboard joins the group when its instantiation
 * ended. The report carries the instantiations as one job, and the
 * result carries the UUIDs of the plugins in `plugins`, the UUID of
 * the track in `track` (null in the rack of no track) and the name of
 * the group in `group`. When every instantiation ended before the
 * operation returned, the plugins are in the group and the report
 * carries no job. One call is one undo step, "Paste N Plugins". A
 * plugin that fails to instantiate, or that is still instantiating
 * after 30 seconds, fails the job, and nothing is pasted.
 *
 * Refuses the whole call, and pastes nothing, when this session has no
 * clipboard (Unavailable); when the clipboard is empty, holds another
 * kind of content, or holds tracks or arranger objects besides the
 * plugins (InvalidState); when a plugin of the clipboard is not
 * installed (NotFound); when a plugin is not of the kind the target
 * group takes or the track cannot host it, or when the target is an
 * instrument group that would hold more than one instrument
 * (Unsupported); and when the position is past the end of the target
 * group (OutOfRange).
 */
inline const auto &
plugin_paste_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, kPluginPasteId,
    "Paste the plugins of the clipboard into a group",
    std::array<ParamSpec, 3>{
      { { "track",
          "UUID of the track that holds the target group; absent names the "
          "rack of the modulators that belong to no track" },
       { "group",
          "The group to paste the plugins into: instrument, midi_fx, inserts "
          "or modulators" },
       { "index",
          "Position of the first plugin in the target group, counting from "
          "0; absent puts the plugins at the end" } }
  },
    "Returns the UUIDs of the pasted plugins under `plugins`, the "
    "UUID of the track under `track` (null for the rack of modulators "
    "that belong to no track) and the name of the group under "
    "`group`. The call starts one job for the instantiations; after "
    "the job succeeded, the report of the job holds the same result. "
    "When every instantiation ended before the call returned, the "
    "report holds the result and no job.",
    [] (
      OperationContext &ctx, OptionalParam<TrackParam> track,
      PluginGroupParam          group,
      OptionalParam<IndexParam> index) -> OperationReport {
      return detail::paste_plugins (
        ctx, track.value (), group.value (), index.value ());
    });
  return operation;
}

/**
 * Duplicates plugins inside their group. Edit; takes the plugins (at
 * least one, each named once), all in one group. A copy of each
 * plugin, with its ports and its parameters, goes into the group after
 * the last of the plugins. The clipboard stays as it is.
 *
 * The copies join the group when their instantiations ended, as
 * plugin.paste describes: the report carries the instantiations as one
 * job, the result carries the UUIDs of the copies in `plugins`, the
 * UUID of the track in `track` (null in the rack of no track) and the
 * name of the group in `group`, and one call is one undo step,
 * "Duplicate N Plugins". A copy that fails to instantiate, or that is
 * still instantiating after 30 seconds, fails the job, and nothing is
 * duplicated.
 *
 * Refuses the whole call, and duplicates nothing, when this session
 * cannot import plugins (Unavailable); when the list names a plugin
 * twice or plugins of more than one group (InvalidParameter), or a
 * plugin that is in no plugin group (NotFound); when a plugin is not
 * installed (NotFound); and when the group is an instrument group
 * (Unsupported).
 */
inline const auto &
plugin_duplicate_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, kPluginDuplicateId, "Duplicate plugins in their group",
    std::array<ParamSpec, 1>{
      { { "plugins", "UUIDs of the plugins to duplicate (1 to 1000)" } } },
    "Returns the UUIDs of the copies under `plugins`, the UUID of the "
    "track under `track` (null for the rack of modulators that belong "
    "to no track) and the name of the group under `group`. The call "
    "starts one job for the instantiations; after the job succeeded, "
    "the report of the job holds the same result. When every "
    "instantiation ended before the call returned, the report holds "
    "the result and no job.",
    [] (OperationContext &ctx, PluginsParam plugins) -> OperationReport {
      return detail::duplicate_plugins (ctx, plugins.value ());
    });
  return operation;
}

/**
 * Replaces a plugin with an installed plugin at its position. Edit;
 * takes the plugin and the new plugin as the fields plugin.list
 * reports (its format, the identifier the format gives it and,
 * optionally, where the copy to use is installed). The new plugin must
 * be of the kind of the group of the old plugin: an instrument
 * replaces an instrument, an audio effect replaces an audio effect.
 *
 * The new plugin takes the position of the old one when its
 * instantiation ended, and the old plugin leaves with its port
 * connections and its automation tracks. The report carries the
 * instantiation as a job, and the result carries the UUID of the new
 * plugin in `plugin`, the UUID of the old plugin in `replaced`, the
 * UUID of the track in `track` (null in the rack of no track), the
 * name of the group in `group` and the position in `index`. When the
 * instantiation ended before the operation returned, the new plugin is
 * in the group and the report carries no job. One call is one undo
 * step, "Replace <name of the old plugin>". A new plugin that fails to
 * instantiate changes nothing and fails the job with the error of the
 * plugin.
 *
 * Refuses with Unavailable in a session that cannot instantiate
 * plugins, with NotFound when the old plugin is in no plugin group or
 * no installed plugin matches the new plugin, and with Unsupported
 * when the new plugin is not of the kind of the group.
 */
inline const auto &
plugin_replace_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, kPluginReplaceId,
    "Replace a plugin with an installed plugin at the same position",
    std::array<ParamSpec, 2>{
      { { "plugin", "UUID of the plugin to replace" },
       { "descriptor",
          "The plugin to add in place of the old one: its format and its "
          "identifier, as plugin.list reports them" } }
  },
    "Returns the UUID of the new plugin under `plugin`, the UUID of "
    "the old plugin under `replaced`, the UUID of the track under "
    "`track` (null for the rack of modulators that belong to no "
    "track), the name of the group under `group` and the position "
    "under `index`. The call starts a job for the new plugin's "
    "instantiation; after the job succeeded, the report of the job "
    "holds the same keys, with `index` the position the new plugin "
    "takes at the old plugin's place. When the instantiation ended "
    "before the call returned, the report holds the final result and "
    "no job.",
    [] (
      OperationContext &ctx, PluginParam plugin,
      PluginDescriptorParam descriptor) -> OperationReport {
      return detail::replace_plugin (ctx, *plugin.value (), descriptor.value ());
    });
  return operation;
}

/** The plugin.* and modulator.* operations. */
std::vector<Operation>
make_plugin_operations ();

} // namespace zrythm::operations
