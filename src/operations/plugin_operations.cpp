// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <chrono>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "commands/add_plugin_command.h"
#include "commands/move_plugins_command.h"
#include "commands/remove_plugins_command.h"
#include "plugins/plugin.h"
#include "plugins/plugin_catalog.h"
#include "plugins/plugin_configuration.h"
#include "plugins/plugin_factory.h"
#include "plugins/plugin_identity.h"
#include "plugins/plugin_instantiation.h"
#include "services/clipboard.h"
#include "structure/project/clipboard_payload.h"
#include "structure/project/project_registry.h"
#include "structure/tracks/automation_tracklist.h"
#include "structure/tracks/channel.h"
#include "structure/tracks/plugin_owner_lookup.h"
#include "structure/tracks/track.h"
#include "undo/undo_stack.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include <QPromise>
#include <QString>
#include <QUuid>

#include "operations/plugin_operations.h"
#include "operations/track_operations.h"
#include <fmt/format.h>
#include <fmt/ranges.h>

namespace zrythm::operations
{

namespace
{

using plugins::PluginGroup;
using structure::tracks::AutomationTracklist;
using structure::tracks::Track;

/** What the instantiation of a plugin ended with. */
struct InstantiationOutcome
{
  bool    successful = false;
  QString error;
};

/** How long an edit waits for the instantiation of the plugins it imports. */
constexpr auto kInstantiationWait = std::chrono::seconds (30);

/**
 * The result of starting a plugin instantiation: the plugin, the end
 * of its work and its outcome.
 */
struct StartedPluginInstantiation
{
  /** The plugin; it stays registered as long as this lives. */
  plugins::PluginUuidReference plugin_ref;
  /** Ends when the instantiation ended. */
  QFuture<void> end;
  /** What the instantiation ended with; set when @p end ended. */
  std::shared_ptr<InstantiationOutcome> outcome;
};

/**
 * The type of the track a plugin of the kind @p type is added to when
 * it gets a new track. A modulator has none: it goes to the rack of its
 * track.
 */
Track::Type
track_type_for (PluginGroup::DeviceGroupType type)
{
  switch (type)
    {
    case PluginGroup::DeviceGroupType::Instrument:
      return Track::Type::Instrument;
    case PluginGroup::DeviceGroupType::MIDI:
      return Track::Type::MidiBus;
    case PluginGroup::DeviceGroupType::Audio:
      return Track::Type::AudioBus;
    case PluginGroup::DeviceGroupType::CV:
      break;
    }
  std::unreachable ();
}

/**
 * The group of @p track that holds plugins of the kind @p type, or null
 * when the track has no such group.
 */
PluginGroup *
group_for (const Track &track, PluginGroup::DeviceGroupType type)
{
  auto * channel = track.channel ();
  switch (type)
    {
    case PluginGroup::DeviceGroupType::Instrument:
      return channel != nullptr ? channel->instruments () : nullptr;
    case PluginGroup::DeviceGroupType::MIDI:
      return channel != nullptr ? channel->midiFx () : nullptr;
    case PluginGroup::DeviceGroupType::CV:
      return track.modulators ();
    case PluginGroup::DeviceGroupType::Audio:
      return channel != nullptr ? channel->inserts () : nullptr;
    }
  std::unreachable ();
}

/** The automation tracklist of @p track; null without a track. */
AutomationTracklist *
automation_tracklist_of (std::optional<std::reference_wrapper<Track>> track)
{
  return track.has_value () ? track->get ().automationTracklist () : nullptr;
}

/**
 * Why a plugin cannot be put at @p index of @p group, or no value when
 * it can. The end of the group is a valid position.
 */
std::optional<Refusal>
index_refusal_of (const PluginGroup &group, std::optional<int> index)
{
  if (!index.has_value ())
    {
      return std::nullopt;
    }
  const auto count = group.rowCount ();
  if (*index > count)
    {
      return Refusal{
        .kind = utils::RefusalKind::OutOfRange,
        .reason = fmt::format (
          "index must be at most {}, the number of plugins in the group", count)
      };
    }
  return std::nullopt;
}

/**
 * Why @p group cannot take @p incoming plugins of its kind, or no
 * value when it can. An instrument group holds one plugin; the
 * plugins with the UUIDs @p leaving leave the group before the new
 * ones enter.
 */
std::optional<Refusal>
capacity_refusal_of (
  const PluginGroup     &group,
  std::size_t            incoming,
  std::span<const QUuid> leaving = {})
{
  if (group.type () != PluginGroup::DeviceGroupType::Instrument)
    {
      return std::nullopt;
    }
  std::vector<std::string> holders;
  for (const auto &plugin_ref : group.get_plugins (false))
    {
      if (!std::ranges::contains (leaving, type_safe::get (plugin_ref.id ())))
        {
          holders.push_back (
            std::string (plugin_ref.get ()->get_name ().view ()));
        }
    }
  if (holders.size () + incoming <= 1)
    {
      return std::nullopt;
    }
  if (holders.empty ())
    {
      return Refusal{
        .kind = utils::RefusalKind::Unsupported,
        .reason = "an instrument group holds one plugin"
      };
    }
  return Refusal{
    .kind = utils::RefusalKind::Unsupported,
    .reason = fmt::format (
      "the instrument group already holds the plugin '{}'; an instrument "
      "group holds one plugin",
      holders.front ())
  };
}

/** The plugins a group of the kind @p type takes, for sentences. */
std::string_view
plugins_of (PluginGroup::DeviceGroupType type)
{
  switch (type)
    {
    case PluginGroup::DeviceGroupType::Instrument:
      return "one instrument";
    case PluginGroup::DeviceGroupType::MIDI:
      return "MIDI effects";
    case PluginGroup::DeviceGroupType::Audio:
      return "audio effects";
    case PluginGroup::DeviceGroupType::CV:
      return "modulators";
    }
  std::unreachable ();
}

/** The name of @p status in the results of the plugin queries. */
std::string_view
instantiation_status_name (plugins::Plugin::InstantiationStatus status)
{
  switch (status)
    {
    case plugins::Plugin::InstantiationStatus::Pending:
      return "pending";
    case plugins::Plugin::InstantiationStatus::Successful:
      return "successful";
    case plugins::Plugin::InstantiationStatus::Failed:
      return "failed";
    }
  std::unreachable ();
}

/** The name of @p plugin in the messages of reports. */
std::string
name_of (const plugins::Plugin &plugin)
{
  return std::string (plugin.get_name ().view ());
}

/** The name of @p track in the messages of reports. */
std::string
name_of (const Track &track)
{
  return std::string (track.get_name ().view ());
}

/** @p uuids in the string form the results of reports carry. */
std::vector<std::string>
uuid_strings_of (std::span<const QUuid> uuids)
{
  return uuids | std::views::transform ([] (const QUuid &uuid) {
           return uuid_to_string (uuid);
         })
         | std::ranges::to<std::vector> ();
}

/** The UUIDs of @p plugins. */
std::vector<QUuid>
uuids_of (std::span<const plugins::Plugin * const> plugins)
{
  return plugins | std::views::transform ([] (const plugins::Plugin * plugin) {
           return type_safe::get (plugin->get_uuid ());
         })
         | std::ranges::to<std::vector> ();
}

/**
 * The position of the plugin with the UUID @p plugin_id in @p
 * group_plugins, which hold it, counting from 0.
 */
int
position_of (
  const std::vector<plugins::PluginUuidReference> &group_plugins,
  const QUuid                                     &plugin_id)
{
  const auto position = std::ranges::find (
    group_plugins, plugin_id, [] (const plugins::PluginUuidReference &ref) {
      return type_safe::get (ref.id ());
    });
  assert (position != group_plugins.end ());
  return static_cast<int> (
    std::ranges::distance (group_plugins.begin (), position));
}

/** The report of a plugin that failed to instantiate. */
std::string
instantiation_failure_of (
  std::string_view            plugin_name,
  const InstantiationOutcome &outcome,
  const plugins::Plugin *     plugin = nullptr)
{
  const auto error =
    plugin != nullptr ? plugin->instantiationError () : outcome.error;
  if (error.isEmpty ())
    {
      return fmt::format ("the plugin '{}' failed to instantiate", plugin_name);
    }
  return fmt::format (
    "the plugin '{}' failed to instantiate: {}", plugin_name,
    utils::Utf8String::from_qstring (error).view ());
}

/**
 * The group that holds @p plugin and the track that holds the group,
 * or the refusal when no group holds the plugin.
 */
std::expected<structure::tracks::PluginOwner, Refusal>
owner_of (OperationContext &ctx, const plugins::Plugin &plugin)
{
  auto      &env = ctx.environment ();
  auto *     global_rack = env.plugins ().global_modulators ();
  const auto owner = structure::tracks::find_plugin_owner (
    env.track_collection (), env.singleton_tracks (),
    global_rack != nullptr ? std::optional (std::ref (*global_rack)) : std::nullopt,
    type_safe::get (plugin.get_uuid ()));
  if (!owner.has_value ())
    {
      return std::unexpected (
        Refusal{
          .kind = utils::RefusalKind::NotFound,
          .reason = fmt::format (
            "the plugin '{}' is in no plugin group", name_of (plugin)) });
    }
  return *owner;
}

/** A plugin with the group that holds it and the track that holds the group. */
struct LocatedPlugin
{
  plugins::Plugin *              plugin{};
  structure::tracks::PluginOwner owner;
};

/**
 * The plugins @p plugins, each with the group that holds it and the
 * track that holds the group, or the refusal when the list names a
 * plugin twice (InvalidParameter) or a plugin that is in no plugin
 * group (NotFound).
 */
std::expected<std::vector<LocatedPlugin>, Refusal>
locate (OperationContext &ctx, std::span<plugins::Plugin * const> plugins)
{
  auto      &env = ctx.environment ();
  auto *     global_rack = env.plugins ().global_modulators ();
  const auto owners = structure::tracks::find_all_plugin_owners (
    env.track_collection (), env.singleton_tracks (),
    global_rack != nullptr
      ? std::optional (std::ref (*global_rack))
      : std::nullopt);
  std::vector<LocatedPlugin> located;
  located.reserve (plugins.size ());
  for (auto * plugin : plugins)
    {
      if (std::ranges::contains (located, plugin, &LocatedPlugin::plugin))
        {
          return std::unexpected (
            Refusal{
              .kind = utils::RefusalKind::InvalidParameter,
              .reason = fmt::format (
                "the plugin '{}' is named twice", name_of (*plugin)) });
        }
      const auto owner = owners.find (type_safe::get (plugin->get_uuid ()));
      if (owner == owners.end ())
        {
          return std::unexpected (
            Refusal{
              .kind = utils::RefusalKind::NotFound,
              .reason = fmt::format (
                "the plugin '{}' is in no plugin group", name_of (*plugin)) });
        }
      located.push_back (
        LocatedPlugin{ .plugin = plugin, .owner = owner->second });
    }
  return located;
}

/** The group that takes plugins, and the track that holds it. */
struct PluginTarget
{
  /** The group that takes the plugins. */
  PluginGroup &group;
  /** The track that holds the group, or no value for the rack of the
   * modulators that belong to no track. */
  std::optional<std::reference_wrapper<Track>> track;
};

/**
 * The target of an edit that puts plugins somewhere: the group of the
 * kind @p group_type of @p track, or, without a track, the rack of the
 * modulators that belong to no track. @p plugin_name names the plugin
 * the target is for in the message of a refusal; empty names none.
 */
std::expected<PluginTarget, Refusal>
target_of (
  OperationContext                     &ctx,
  std::optional<Track *>                track,
  plugins::PluginGroup::DeviceGroupType group_type,
  std::string_view                      plugin_name)
{
  auto &env = ctx.environment ();
  if (track.has_value ())
    {
      auto  &track_ref = **track;
      auto * group = group_for (track_ref, group_type);
      if (group == nullptr || !track_ref.can_host_plugin_of_type (group_type))
        {
          const auto what =
            plugin_name.empty ()
              ? fmt::format ("plugins of the {} kind", to_string (group_type))
              : fmt::format ("the plugin '{}'", plugin_name);
          return std::unexpected (
            Refusal{
              .kind = utils::RefusalKind::Unsupported,
              .reason = fmt::format (
                "the track '{}' cannot host {}", name_of (track_ref), what) });
        }
      return PluginTarget{ .group = *group, .track = std::ref (track_ref) };
    }
  if (group_type != PluginGroup::DeviceGroupType::CV)
    {
      return std::unexpected (
        Refusal{
          .kind = utils::RefusalKind::Unsupported,
          .reason = fmt::format (
            "without a track the target is the rack of the modulators that "
            "belong to no track, which takes {} only",
            plugins_of (PluginGroup::DeviceGroupType::CV)) });
    }
  auto * rack = env.plugins ().global_modulators ();
  if (rack == nullptr)
    {
      return std::unexpected (
        Refusal{
          .kind = utils::RefusalKind::Unavailable,
          .reason =
            "this session has no rack for the modulators that belong to no "
            "track" });
    }
  return PluginTarget{ .group = *rack, .track = std::nullopt };
}

/**
 * The kind of group @p plugin fits: the one its descriptor puts it in,
 * or, for a plugin that is not installed, the kind of the group that
 * holds it.
 */
PluginGroup::DeviceGroupType
kind_of (const LocatedPlugin &located)
{
  const auto * descriptor = located.plugin->configuration ()->descriptor ();
  return descriptor != nullptr
           ? PluginGroup::group_type_for_descriptor (*descriptor)
           : located.owner.group.type ();
}

/**
 * The group of the kind @p group_type of the track with the UUID @p
 * track_id, as it is after an instantiation ended, or the message of
 * the error that stops the edit. Without a track the group is the
 * rack of the modulators that belong to no track. @p what names the
 * plugins in the message.
 */
std::expected<PluginGroup *, std::string>
group_after_instantiation (
  OperationContext                     &ctx,
  std::optional<QUuid>                  track_id,
  plugins::PluginGroup::DeviceGroupType group_type,
  std::string_view                      what)
{
  auto &env = ctx.environment ();
  if (!track_id.has_value ())
    {
      auto * rack = env.plugins ().global_modulators ();
      if (rack == nullptr)
        {
          return std::unexpected (
            "this session has no rack for the modulators that belong to no "
            "track");
        }
      return rack;
    }
  auto * track = env.find_track (*track_id);
  if (track == nullptr)
    {
      return std::unexpected (
        fmt::format (
          "the track that was to hold {} was removed during the instantiation",
          what));
    }
  auto * group = group_for (*track, group_type);
  if (group == nullptr)
    {
      return std::unexpected (
        fmt::format (
          "the track '{}' can no longer hold {}", name_of (*track), what));
    }
  return group;
}

/**
 * Creates the plugin of @p descriptor through the factory of @p
 * support. The plugin stays registered as long as the result lives,
 * and the work of the result ends when the instantiation ended.
 *
 * @return The plugin, or the message of the error that stopped its
 * creation.
 */
std::expected<StartedPluginInstantiation, std::string>
start_instantiation (
  const PluginSupport             &support,
  const plugins::PluginDescriptor &descriptor)
{
  // The work ends when the factory reports the end of the instantiation
  // to its handler, on the thread of the session
  const auto end = std::make_shared<QPromise<void>> ();
  end->start ();
  const auto outcome = std::make_shared<InstantiationOutcome> ();
  try
    {
      auto plugin_ref = support.plugin_factory ()->create_plugin_from_setting (
        *plugins::PluginConfiguration::create_new_for_descriptor (descriptor),
        plugins::PluginFactory::InstantiationFinishOptions{
          .handler_ =
            [end, outcome] (
              plugins::PluginUuidReference, bool successful,
              const QString &error) mutable {
              outcome->successful = successful;
              outcome->error = error;
              end->finish ();
            },
          .handler_context_ = nullptr });
      return StartedPluginInstantiation{
        .plugin_ref = std::move (plugin_ref),
        .end = end->future (),
        .outcome = outcome
      };
    }
  catch (const std::exception &e)
    {
      return std::unexpected (
        utils::Utf8String::from_utf8_encoded_string (e.what ()).str ());
    }
}

/**
 * The descriptor of the installed copy @p requested names, or the
 * refusal when no installed plugin matches.
 */
std::expected<std::unique_ptr<plugins::PluginDescriptor>, Refusal>
resolve_descriptor (
  const plugins::discovery::PluginCatalog &catalog,
  const PluginDescriptorRef               &requested)
{
  const auto &identity = requested.identity;
  const auto  format = plugins::Protocol::to_string (identity.protocol_);
  auto        descriptor =
    requested.path_or_id.empty ()
      ? catalog.descriptor_for_identity (identity)
      : catalog.descriptor_for_identity_at (identity, requested.path_or_id);
  if (descriptor != nullptr)
    {
      return descriptor;
    }
  if (requested.path_or_id.empty ())
    {
      return std::unexpected (
        Refusal{
          .kind = utils::RefusalKind::NotFound,
          .reason = fmt::format (
            "no installed {} plugin has the identifier '{}'", format,
            identity.unique_id_.view ()) });
    }
  return std::unexpected (
    Refusal{
      .kind = utils::RefusalKind::NotFound,
      .reason = fmt::format (
        "no {} plugin with the identifier '{}' is installed at '{}'", format,
        identity.unique_id_.view (), requested.path_or_id.view ()) });
}

/**
 * Puts @p plugin_ref, whose instantiation ended with @p outcome, in the
 * group of the kind @p group_type of the track @p track_id, at @p
 * index. A plugin without a track gets its track after it
 * instantiated, and a modulator without a track goes to the rack of
 * the modulators that belong to no track.
 */
OperationReport
attach_plugin (
  OperationContext                     &ctx,
  const plugins::PluginUuidReference   &plugin_ref,
  const InstantiationOutcome           &outcome,
  std::optional<QUuid>                  track_id,
  std::optional<int>                    index,
  plugins::PluginGroup::DeviceGroupType group_type,
  std::string_view                      plugin_name)
{
  if (!outcome.successful)
    {
      return ctx.error (instantiation_failure_of (plugin_name, outcome));
    }

  auto          &env = ctx.environment ();
  PluginGroup *  group{};
  nlohmann::json track_json = nullptr;
  if (track_id.has_value () || group_type == PluginGroup::DeviceGroupType::CV)
    {
      auto ended_group = group_after_instantiation (
        ctx, track_id, group_type, fmt::format ("the plugin '{}'", plugin_name));
      if (!ended_group.has_value ())
        {
          return ctx.error (ended_group.error ());
        }
      group = *ended_group;
      if (track_id.has_value ())
        {
          track_json = uuid_to_string (*track_id);
        }
    }
  if (group != nullptr)
    {
      if (const auto refusal = index_refusal_of (*group, index))
        {
          return ctx.error (refusal->reason);
        }
      if (const auto refusal = capacity_refusal_of (*group, 1))
        {
          return ctx.error (refusal->reason);
        }
    }

  const auto name = utils::Utf8String::from_utf8_encoded_string (plugin_name);
  {
    undo::UndoStack::ScopedMacro macro (
      env.undo_stack (), QObject::tr ("Import %1").arg (name.to_qstring ()));
    if (group == nullptr)
      {
        const auto track =
          detail::add_empty_track (ctx, track_type_for (group_type));
        if (!track.has_value ())
          {
            return ctx.error (
              fmt::format (
                "the track for the plugin '{}' could not be added: {}",
                plugin_name, track.error ().reason));
          }
        if (!track->has_value ())
          {
            // the dispatcher reports the refused push as an error
            return ctx.applied ();
          }
        auto * added_track = **track;
        group = group_for (*added_track, group_type);
        // a new track of the type track_type_for() picks has the group
        assert (group != nullptr);
        track_json = uuid_to_string (*added_track);
      }
    if (
      ctx.push_command (
        std::make_unique<commands::AddPluginCommand> (*group, plugin_ref, index)))
      {
        ctx.note_affected (
          uuid_to_string (type_safe::get (plugin_ref.id ())), "plugin");
      }
  }
  const auto plugin_json = uuid_to_string (type_safe::get (plugin_ref.id ()));
  return ctx.applied (
    nlohmann::json{
      { "plugin", plugin_json                          },
      { "track",  std::move (track_json)               },
      { "group",  std::string (to_string (group_type)) },
  });
}

/**
 * The plugins of a clipboard payload after their import: filtered for
 * this project, with fresh UUIDs and registered in the project
 * registry, waiting to join a group.
 */
struct ImportedPlugins
{
  /** The payload the plugins were imported from. */
  structure::project::ClipboardPayload payload;
  /** The plugins that will be attached, in the order of the payload. */
  std::vector<QUuid> roots;
  /** Every object the import registered. */
  std::vector<QUuid> imported_ids;
};

/**
 * Why a plugin of @p imported cannot join @p target, or no value when
 * every plugin can.
 */
std::optional<Refusal>
intake_refusal_of (
  const ImportedPlugins        &imported,
  const PluginTarget           &target,
  const utils::IObjectRegistry &registry)
{
  std::size_t instruments = 0;
  for (const auto &root_id : imported.roots)
    {
      auto * plugin =
        qobject_cast<plugins::Plugin *> (registry.find_by_raw_uuid (root_id));
      if (plugin == nullptr)
        {
          return Refusal{
            .kind = utils::RefusalKind::InvalidState,
            .reason = "the clipboard holds an object that is not a plugin"
          };
        }
      const auto * descriptor = plugin->configuration ()->descriptor ();
      if (descriptor == nullptr)
        {
          return Refusal{
            .kind = utils::RefusalKind::NotFound,
            .reason = fmt::format (
              "the plugin '{}' is not installed; scan for plugins and paste "
              "again",
              name_of (*plugin))
          };
        }
      const auto kind = PluginGroup::group_type_for_descriptor (*descriptor);
      if (kind != target.group.type ())
        {
          return Refusal{
            .kind = utils::RefusalKind::Unsupported,
            .reason = fmt::format (
              "the plugin '{}' cannot join the {} group, which takes {}",
              name_of (*plugin), to_string (target.group.type ()),
              plugins_of (target.group.type ()))
          };
        }
      if (kind == PluginGroup::DeviceGroupType::Instrument)
        {
          ++instruments;
        }
    }
  return capacity_refusal_of (target.group, instruments);
}

/** The error report of an import that cannot be attached; the import is swept. */
OperationReport
fail_import (
  OperationContext      &ctx,
  const ImportedPlugins &imported,
  std::string            message)
{
  imported.payload.cleanup_failed_import (
    *ctx.environment ().project_registry (), imported.imported_ids);
  return ctx.error (std::move (message));
}

/**
 * Imports @p payload into the project registry of the session of @p
 * ctx for @p target. Refuses, and sweeps what the import registered,
 * when a plugin of the payload cannot join the target.
 */
std::expected<std::shared_ptr<ImportedPlugins>, Refusal>
import_for_target (
  OperationContext                    &ctx,
  structure::project::ClipboardPayload payload,
  const PluginTarget                  &target)
{
  auto  &env = ctx.environment ();
  auto * registry = env.project_registry ();
  auto   imported = std::make_shared<ImportedPlugins> ();
  try
    {
      auto filtered = payload.filtered_for_target (*registry);
      if (!filtered.payload.has_value ())
        {
          return std::unexpected (
            Refusal{
              .kind = utils::RefusalKind::InvalidState,
              .reason =
                "the clipboard contents cannot be pasted into this "
                "project" });
        }
      imported->payload = structure::project::ClipboardPayload::
        with_regenerated_uuids (std::move (*filtered.payload));
      imported->roots.assign (
        imported->payload.roots ().begin (), imported->payload.roots ().end ());
      imported->imported_ids = imported->payload.import_into (*registry);
    }
  catch (const std::exception &e)
    {
      z_warning ("Failed to import plugins from a payload: {}", e.what ());
      return std::unexpected (
        Refusal{
          .kind = utils::RefusalKind::InvalidState,
          .reason = "the plugins could not be imported" });
    }
  if (
    const auto refusal =
      intake_refusal_of (*imported, target, env.project_object_registry ()))
    {
      z_warning ("Refusing to attach imported plugins: {}", refusal->reason);
      imported->payload.cleanup_failed_import (
        *registry, imported->imported_ids);
      return std::unexpected (*refusal);
    }
  return imported;
}

/** The UUID of @p track, or no value without a track. */
std::optional<QUuid>
uuid_of (std::optional<std::reference_wrapper<Track>> track)
{
  return track.has_value ()
           ? std::optional (type_safe::get (track->get ().get_uuid ()))
           : std::nullopt;
}

/**
 * The result of an edit that puts the plugins @p uuids in @p group of
 * the track with the UUID @p track_id: the UUIDs of the plugins in
 * `plugins`, the UUID of the track in `track` (null for the rack of
 * the modulators that belong to no track) and the name of the group in
 * `group`.
 */
nlohmann::json
placement_result (
  std::span<const QUuid> uuids,
  const PluginGroup     &group,
  std::optional<QUuid>   track_id)
{
  return nlohmann::json{
    { "plugins", uuid_strings_of (uuids)                 },
    { "track",
     track_id.has_value ()
        ? nlohmann::json (uuid_to_string (*track_id))
        : nlohmann::json (nullptr)                       },
    { "group",   std::string (to_string (group.type ())) },
  };
}

/**
 * Puts the imported plugins of @p imported in @p group, which the
 * track with the UUID @p track_id holds, at @p index and after, in one
 * undo step named @p label. A plugin that failed to instantiate, or
 * that is still instantiating, fails the edit, and the import is
 * swept. The report says where the plugins went (see
 * placement_result()).
 */
OperationReport
attach_imported (
  OperationContext                       &ctx,
  const std::shared_ptr<ImportedPlugins> &imported,
  PluginGroup                            &group,
  std::optional<QUuid>                    track_id,
  std::optional<int>                      index,
  const QString                          &label)
{
  auto  &env = ctx.environment ();
  auto * registry = env.project_registry ();
  for (const auto &root_id : imported->roots)
    {
      const auto * plugin =
        qobject_cast<plugins::Plugin *> (registry->find_by_raw_uuid (root_id));
      if (plugin == nullptr)
        {
          return fail_import (
            ctx, *imported, "an imported plugin is no longer registered");
        }
      const auto status = plugin->instantiationStatus ();
      if (status == plugins::Plugin::InstantiationStatus::Pending)
        {
          return fail_import (
            ctx, *imported,
            fmt::format (
              "the plugin '{}' was still instantiating after {} seconds",
              name_of (*plugin),
              std::chrono::duration_cast<std::chrono::seconds> (kInstantiationWait)
                .count ()));
        }
      if (status == plugins::Plugin::InstantiationStatus::Failed)
        {
          return fail_import (
            ctx, *imported,
            instantiation_failure_of (name_of (*plugin), {}, plugin));
        }
    }
  if (const auto refusal = index_refusal_of (group, index))
    {
      return fail_import (
        ctx, *imported,
        fmt::format (
          "the group changed while the plugins instantiated: {}",
          refusal->reason));
    }
  if (const auto refusal = capacity_refusal_of (group, imported->roots.size ()))
    {
      return fail_import (
        ctx, *imported,
        fmt::format (
          "the group changed while the plugins instantiated: {}",
          refusal->reason));
    }

  // Sweep the imports the attached plugins do not need
  imported->payload.discard_imports_except (
    *registry, imported->imported_ids, imported->roots);
  {
    undo::UndoStack::ScopedMacro macro (env.undo_stack (), label);
    std::vector<QUuid>           attached_roots;
    attached_roots.reserve (imported->roots.size ());
    for (const auto [i, root_id] : utils::views::enumerate (imported->roots))
      {
        plugins::PluginUuidReference plugin_ref{
          plugins::Plugin::Uuid (root_id), env.project_object_registry ()
        };
        const auto position =
          index.has_value ()
            ? std::optional<int> (*index + static_cast<int> (i))
            : std::nullopt;
        if (
          !ctx.push_command (
            std::make_unique<commands::AddPluginCommand> (
              group, std::move (plugin_ref), position)))
          {
            imported->payload.discard_imports_except (
              *registry, imported->imported_ids, attached_roots);
            return ctx.applied ();
          }
        attached_roots.push_back (root_id);
        ctx.note_affected (uuid_to_string (root_id), "plugin");
      }
  }
  return ctx.applied (placement_result (imported->roots, group, track_id));
}

/**
 * The report of an edit whose imported plugins join the group of the
 * kind @p group_type of the track with the UUID @p track_id when they
 * instantiated: through the job of the work that ends then. @p label
 * names the undo step and @p result is the result of the report.
 */
OperationReport
attach_when_instantiated (
  OperationContext                     &ctx,
  std::shared_ptr<ImportedPlugins>      imported,
  std::optional<QUuid>                  track_id,
  plugins::PluginGroup::DeviceGroupType group_type,
  std::optional<int>                    index,
  QString                               label,
  nlohmann::json                        result)
{
  auto work = plugins::wait_for_plugin_instantiations_async (
    ctx.environment ().project_object_registry (), imported->roots,
    ctx.environment ().jobs (), kInstantiationWait);
  OperationCompletion complete =
    [imported_plugins = std::move (imported), track_id, group_type, index,
     undo_label = std::move (label)] (OperationContext &completion_ctx)
    -> OperationReport {
    auto group = group_after_instantiation (
      completion_ctx, track_id, group_type, "the imported plugins");
    if (!group.has_value ())
      {
        return fail_import (completion_ctx, *imported_plugins, group.error ());
      }
    return attach_imported (
      completion_ctx, imported_plugins, **group, track_id, index, undo_label);
  };
  return ctx.job_started (
    std::move (work), std::move (result), std::move (complete));
}

/**
 * The payload of @p plugins for the clipboard, encoded and checked
 * against the size limit of the clipboard.
 */
std::expected<services::Clipboard::PreparedPayload, Refusal>
prepare_payload_of (
  OperationContext                  &ctx,
  std::span<plugins::Plugin * const> plugins)
{
  try
    {
      auto payload = structure::project::ClipboardPayload::create (
        *ctx.environment ().project_registry (),
        structure::project::ClipboardPayload::Type::Plugins, uuids_of (plugins),
        ctx.environment ().project_id ());
      auto prepared = services::Clipboard::prepare_payload (std::move (payload));
      if (!prepared.has_value ())
        {
          return std::unexpected (
            Refusal{
              .kind = utils::RefusalKind::OutOfRange,
              .reason = "the copied plugins exceed the clipboard size limit" });
        }
      return std::move (*prepared);
    }
  catch (const std::exception &e)
    {
      z_warning (
        "Failed to serialize the plugins for the clipboard: {}", e.what ());
      return std::unexpected (
        Refusal{
          .kind = utils::RefusalKind::InvalidState,
          .reason = "the plugins could not be copied to the clipboard" });
    }
}

/**
 * Pushes one command that removes @p plugins from their groups through
 * @p ctx and notes each as an object the call changed.
 *
 * @return False when the stack refused the command.
 */
bool
push_removal_of (OperationContext &ctx, std::span<const LocatedPlugin> plugins)
{
  auto &env = ctx.environment ();
  std::vector<commands::RemovePluginsCommand::PluginRemoveInfo> infos;
  infos.reserve (plugins.size ());
  for (const auto &located : plugins)
    {
      infos.push_back (
        commands::RemovePluginsCommand::PluginRemoveInfo{
          .plugin_ref = plugins::PluginUuidReference (
            located.plugin->get_uuid (), env.project_object_registry ()),
          .source_group = &located.owner.group,
          .source_atl = automation_tracklist_of (located.owner.track) });
    }
  if (
    !ctx.push_command (
      std::make_unique<commands::RemovePluginsCommand> (
        std::move (infos), env.port_connections_manager (),
        env.project_object_registry ())))
    {
      return false;
    }
  for (const auto &located : plugins)
    {
      ctx.note_affected (uuid_to_string (*located.plugin), "plugin");
    }
  return true;
}

} // namespace

namespace detail
{

nlohmann::json
describe_plugins (const plugins::PluginGroup * group)
{
  if (group == nullptr)
    {
      return nlohmann::json::array ();
    }
  return group->get_plugins (false)
         | std::views::transform ([] (const plugins::PluginUuidReference &ref) {
             return nlohmann::json{
               { "uuid", uuid_to_string (type_safe::get (ref.id ()))   },
               { "name", std::string (ref.get ()->get_name ().view ()) }
             };
           })
         | std::ranges::to<std::vector> ();
}

OperationReport
add_plugin (
  OperationContext          &ctx,
  const PluginDescriptorRef &requested,
  std::optional<Track *>     track,
  std::optional<int>         index)
{
  auto       &env = ctx.environment ();
  const auto &support = env.plugins ();
  if (support.catalog () == nullptr || support.plugin_factory () == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable,
        "this session cannot instantiate plugins");
    }
  auto descriptor = resolve_descriptor (*support.catalog (), requested);
  if (!descriptor.has_value ())
    {
      return ctx.refused (descriptor.error ().kind, descriptor.error ().reason);
    }
  const auto &plugin_descriptor = **descriptor;
  const auto  group_type =
    plugins::PluginGroup::group_type_for_descriptor (plugin_descriptor);
  const auto plugin_name = std::string (plugin_descriptor.name_.str ());

  // The target is kept as plain data: the completion runs after this
  // call returned
  std::optional<QUuid> track_id;
  PluginGroup *        target_group{};
  if (track.has_value ())
    {
      auto target = target_of (ctx, track, group_type, plugin_name);
      if (!target.has_value ())
        {
          return ctx.refused (target.error ().kind, target.error ().reason);
        }
      target_group = &target->group;
      track_id = uuid_of (target->track);
    }
  else if (group_type == PluginGroup::DeviceGroupType::CV)
    {
      if (support.global_modulators () == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable,
            "this session has no rack for the modulators that belong to no "
            "track");
        }
      target_group = support.global_modulators ();
    }
  else if (index.value_or (0) != 0)
    {
      return ctx.refused (
        utils::RefusalKind::OutOfRange,
        "index must be 0 when the plugin gets a new track");
    }
  if (target_group != nullptr)
    {
      if (const auto refusal = index_refusal_of (*target_group, index))
        {
          return ctx.refused (refusal->kind, refusal->reason);
        }
      if (const auto refusal = capacity_refusal_of (*target_group, 1))
        {
          return ctx.refused (refusal->kind, refusal->reason);
        }
    }

  auto started = start_instantiation (support, plugin_descriptor);
  if (!started.has_value ())
    {
      return ctx.error (
        fmt::format (
          "the plugin '{}' could not be created: {}", plugin_name,
          started.error ()));
    }

  OperationCompletion complete =
    [plugin_ref = started->plugin_ref, outcome = started->outcome, track_id,
     index, group_type,
     plugin_name] (OperationContext &completion_ctx) -> OperationReport {
    return attach_plugin (
      completion_ctx, plugin_ref, *outcome, track_id, index, group_type,
      plugin_name);
  };
  return ctx.job_started (
    std::move (started->end),
    nlohmann::json{
      { "plugin", uuid_to_string (type_safe::get (started->plugin_ref.id ())) },
      { "track",
       track_id.has_value ()
          ? nlohmann::json (uuid_to_string (*track_id))
          : nlohmann::json (nullptr)                                          },
      { "group",  std::string (to_string (group_type))                        },
  },
    std::move (complete));
}

OperationReport
describe_plugin (OperationContext &ctx, const plugins::Plugin &plugin)
{
  const auto owner = owner_of (ctx, plugin);
  if (!owner.has_value ())
    {
      return ctx.refused (owner.error ().kind, owner.error ().reason);
    }
  const auto * configuration = plugin.configuration ();
  const auto   identity = configuration->identity ();
  const auto   group_plugins = owner->group.get_plugins (false);
  auto         parameters =
    plugin.get_parameters ()
    | std::views::transform (
      [] (const dsp::ProcessorParameterUuidReference &parameter_ref) {
        const auto &parameter = *parameter_ref.get ();
        return nlohmann::json{
          { "uuid",  uuid_to_string (parameter)                                  },
          { "label", utils::Utf8String::from_qstring (parameter.label ()).str () }
        };
      })
    | std::ranges::to<std::vector> ();
  return ctx.applied (
    nlohmann::json{
      { "uuid", uuid_to_string (plugin) },
      { "name", name_of (plugin) },
      { "identity",
       { { "protocol", plugins::Protocol::to_string (identity.protocol_) },
          { "unique_id", identity.unique_id_.str () } } },
      { "category",
       utils::Utf8String::from_qstring (configuration->category ()).str () },
      { "track",
       owner->track.has_value ()
          ? nlohmann::json (uuid_to_string (owner->track->get ()))
          : nlohmann::json (nullptr) },
      { "group", std::string (to_string (owner->group.type ())) },
      { "index",
       position_of (group_plugins, type_safe::get (plugin.get_uuid ())) },
      { "bypassed", plugin.bypassed () },
      { "instantiation_status",
       std::string (instantiation_status_name (plugin.instantiationStatus ())) },
      { "parameters", std::move (parameters) },
  });
}

OperationReport
remove_plugins (OperationContext &ctx, std::span<plugins::Plugin * const> plugins)
{
  auto located = locate (ctx, plugins);
  if (!located.has_value ())
    {
      return ctx.refused (located.error ().kind, located.error ().reason);
    }
  if (!push_removal_of (ctx, *located))
    {
      // the dispatcher reports the refused push as an error
      return ctx.applied ();
    }
  return ctx.applied (
    nlohmann::json{
      { "plugins", uuid_strings_of (uuids_of (plugins)) }
  });
}

OperationReport
move_plugins (
  OperationContext                     &ctx,
  std::span<plugins::Plugin * const>    plugins,
  std::optional<Track *>                track,
  plugins::PluginGroup::DeviceGroupType group_type,
  std::optional<int>                    index)
{
  auto located = locate (ctx, plugins);
  if (!located.has_value ())
    {
      return ctx.refused (located.error ().kind, located.error ().reason);
    }
  auto target = target_of (ctx, track, group_type, {});
  if (!target.has_value ())
    {
      return ctx.refused (target.error ().kind, target.error ().reason);
    }
  for (const auto &located_plugin : *located)
    {
      if (kind_of (located_plugin) != target->group.type ())
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported,
            fmt::format (
              "the plugin '{}' cannot join the {} group, which takes {}",
              name_of (*located_plugin.plugin), to_string (target->group.type ()),
              plugins_of (target->group.type ())));
        }
    }
  // The plugins that are in the target group now leave it and enter
  // it again, so they do not count as the plugins the group keeps
  std::vector<QUuid> reentering;
  for (const auto &located_plugin : *located)
    {
      if (&located_plugin.owner.group == &target->group)
        {
          reentering.push_back (
            type_safe::get (located_plugin.plugin->get_uuid ()));
        }
    }
  if (
    const auto refusal =
      capacity_refusal_of (target->group, located->size (), reentering))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  if (const auto refusal = index_refusal_of (target->group, index))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  auto &env = ctx.environment ();
  using PluginLocation = commands::MovePluginsCommand::PluginLocation;
  std::vector<commands::MovePluginsCommand::PluginMoveInfo> infos;
  infos.reserve (located->size ());
  for (const auto &located_plugin : *located)
    {
      infos.push_back (
        commands::MovePluginsCommand::PluginMoveInfo{
          .plugin_ref = plugins::PluginUuidReference (
            located_plugin.plugin->get_uuid (), env.project_object_registry ()),
          .source_location = PluginLocation{
                                            &located_plugin.owner.group,
                                            automation_tracklist_of (located_plugin.owner.track) }
      });
    }
  std::unique_ptr<commands::MovePluginsCommand> command;
  try
    {
      command = std::make_unique<commands::MovePluginsCommand> (
        std::move (infos),
        PluginLocation{ &target->group, automation_tracklist_of (target->track) },
        index);
    }
  catch (const std::exception &e)
    {
      return ctx.error (
        fmt::format ("the plugins could not be moved: {}", e.what ()));
    }
  if (ctx.push_command (std::move (command)))
    {
      for (const auto &located_plugin : *located)
        {
          ctx.note_affected (uuid_to_string (*located_plugin.plugin), "plugin");
        }
    }
  return ctx.applied (placement_result (
    uuids_of (plugins), target->group, uuid_of (target->track)));
}

OperationReport
copy_plugins (OperationContext &ctx, std::span<plugins::Plugin * const> plugins)
{
  auto &env = ctx.environment ();
  if (env.clipboard () == nullptr || env.project_registry () == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable, "this session has no clipboard");
    }
  auto located = locate (ctx, plugins);
  if (!located.has_value ())
    {
      return ctx.refused (located.error ().kind, located.error ().reason);
    }
  auto prepared = prepare_payload_of (ctx, plugins);
  if (!prepared.has_value ())
    {
      return ctx.refused (prepared.error ().kind, prepared.error ().reason);
    }
  try
    {
      env.clipboard ()->set_prepared_payload (std::move (*prepared));
    }
  catch (const std::exception &e)
    {
      z_warning ("Failed to store copied plugins: {}", e.what ());
      return ctx.refused (
        utils::RefusalKind::InvalidState,
        "the plugins could not be copied to the clipboard");
    }
  return ctx.applied (
    nlohmann::json{
      { "plugins", uuid_strings_of (uuids_of (plugins)) }
  });
}

OperationReport
cut_plugins (OperationContext &ctx, std::span<plugins::Plugin * const> plugins)
{
  auto &env = ctx.environment ();
  if (env.clipboard () == nullptr || env.project_registry () == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable, "this session has no clipboard");
    }
  auto located = locate (ctx, plugins);
  if (!located.has_value ())
    {
      return ctx.refused (located.error ().kind, located.error ().reason);
    }
  // The payload is built before anything is removed
  auto prepared = prepare_payload_of (ctx, plugins);
  if (!prepared.has_value ())
    {
      return ctx.refused (prepared.error ().kind, prepared.error ().reason);
    }
  {
    undo::UndoStack::ScopedMacro macro (
      env.undo_stack (),
      QObject::tr ("Cut %1 Plugins").arg (static_cast<int> (located->size ())));
    push_removal_of (ctx, *located);
  }
  if (ctx.failed_push_count () > 0)
    {
      // the dispatcher reports the refused push as an error
      return ctx.applied ();
    }
  try
    {
      env.clipboard ()->set_prepared_payload (std::move (*prepared));
    }
  catch (const std::exception &e)
    {
      z_error ("Failed to store cut plugins on the clipboard: {}", e.what ());
      return ctx.error (
        "the plugins were removed, but updating the clipboard failed");
    }
  return ctx.applied (
    nlohmann::json{
      { "plugins", uuid_strings_of (uuids_of (plugins)) }
  });
}

OperationReport
paste_plugins (
  OperationContext                     &ctx,
  std::optional<Track *>                track,
  plugins::PluginGroup::DeviceGroupType group_type,
  std::optional<int>                    index)
{
  auto &env = ctx.environment ();
  if (env.clipboard () == nullptr || env.project_registry () == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable, "this session has no clipboard");
    }
  const auto &payload = env.clipboard ()->payload ();
  if (!payload.has_value ())
    {
      return ctx.refused (
        utils::RefusalKind::InvalidState, "the clipboard is empty");
    }
  if (payload->type () != structure::project::ClipboardPayload::Type::Plugins)
    {
      return ctx.refused (
        utils::RefusalKind::InvalidState, "the clipboard does not hold plugins");
    }
  {
    const auto &registry_json = payload->registry_json ();
    for (
      const auto bucket_key :
      { structure::project::ProjectRegistry::kTracksKey,
        structure::project::ProjectRegistry::kArrangerObjectsKey })
      {
        const auto bucket = registry_json.find (bucket_key);
        if (bucket != registry_json.end () && !bucket->empty ())
          {
            z_warning (
              "The clipboard payload holds {} and cannot be pasted as plugins",
              bucket_key);
            return ctx.refused (
              utils::RefusalKind::InvalidState,
              "the clipboard payload cannot be pasted as plugins");
          }
      }
  }

  auto target = target_of (ctx, track, group_type, {});
  if (!target.has_value ())
    {
      return ctx.refused (target.error ().kind, target.error ().reason);
    }
  if (const auto refusal = index_refusal_of (target->group, index))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  auto imported = import_for_target (ctx, *payload, *target);
  if (!imported.has_value ())
    {
      return ctx.refused (imported.error ().kind, imported.error ().reason);
    }
  const auto count = static_cast<int> ((*imported)->roots.size ());
  auto       result = placement_result (
    (*imported)->roots, target->group, uuid_of (target->track));
  return attach_when_instantiated (
    ctx, std::move (*imported), uuid_of (target->track), group_type, index,
    QObject::tr ("Paste %1 Plugins").arg (count), std::move (result));
}

OperationReport
duplicate_plugins (
  OperationContext                  &ctx,
  std::span<plugins::Plugin * const> plugins)
{
  auto &env = ctx.environment ();
  if (env.project_registry () == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable, "this session cannot import plugins");
    }
  auto located = locate (ctx, plugins);
  if (!located.has_value ())
    {
      return ctx.refused (located.error ().kind, located.error ().reason);
    }
  const auto &first = located->front ().owner;
  if (
    std::ranges::any_of (*located, [&first] (const LocatedPlugin &located_plugin) {
      return &located_plugin.owner.group != &first.group;
    }))
    {
      return ctx.refused (
        utils::RefusalKind::InvalidParameter,
        "the plugins must be in one group to be duplicated");
    }
  // The copies go right after the last of the plugins
  std::optional<int> index;
  for (
    const auto [i, plugin_ref] :
    utils::views::enumerate (first.group.get_plugins (false)))
    {
      const bool is_source = std::ranges::any_of (
        *located,
        [id = type_safe::get (plugin_ref.id ())] (
          const LocatedPlugin &located_plugin) {
          return type_safe::get (located_plugin.plugin->get_uuid ()) == id;
        });
      if (is_source)
        {
          index = static_cast<int> (i) + 1;
        }
    }

  std::optional<structure::project::ClipboardPayload> payload;
  try
    {
      payload.emplace (
        structure::project::ClipboardPayload::create (
          *env.project_registry (),
          structure::project::ClipboardPayload::Type::Plugins,
          uuids_of (plugins), env.project_id ()));
    }
  catch (const std::exception &e)
    {
      z_warning (
        "Failed to serialize the plugins for duplication: {}", e.what ());
      return ctx.refused (
        utils::RefusalKind::InvalidState, "the plugins could not be duplicated");
    }
  const PluginTarget target{ .group = first.group, .track = first.track };
  auto imported = import_for_target (ctx, std::move (*payload), target);
  if (!imported.has_value ())
    {
      return ctx.refused (imported.error ().kind, imported.error ().reason);
    }
  const auto count = static_cast<int> ((*imported)->roots.size ());
  auto       result =
    placement_result ((*imported)->roots, target.group, uuid_of (target.track));
  return attach_when_instantiated (
    ctx, std::move (*imported), uuid_of (target.track), first.group.type (),
    index, QObject::tr ("Duplicate %1 Plugins").arg (count), std::move (result));
}

namespace
{

/**
 * The result of a replacement: the new plugin with the UUID @p
 * plugin_id, the old plugin with the UUID @p old_id, and where the
 * new one is.
 */
nlohmann::json
replacement_result (
  const QUuid                          &plugin_id,
  const QUuid                          &old_id,
  std::optional<QUuid>                  track_id,
  plugins::PluginGroup::DeviceGroupType group_type,
  int                                   index)
{
  return nlohmann::json{
    { "plugin",   uuid_to_string (plugin_id)           },
    { "replaced", uuid_to_string (old_id)              },
    { "track",
     track_id.has_value ()
        ? nlohmann::json (uuid_to_string (*track_id))
        : nlohmann::json (nullptr)                     },
    { "group",    std::string (to_string (group_type)) },
    { "index",    index                                },
  };
}

/**
 * Removes the plugin with the UUID @p old_id from its group and puts
 * @p plugin_ref, whose instantiation ended with @p outcome, in its
 * place, in one undo step. The old plugin must still be in its group.
 */
OperationReport
finish_replacement (
  OperationContext                     &ctx,
  const plugins::PluginUuidReference   &plugin_ref,
  const InstantiationOutcome           &outcome,
  const QUuid                          &old_id,
  std::optional<QUuid>                  track_id,
  plugins::PluginGroup::DeviceGroupType group_type,
  std::string_view                      old_name,
  std::string_view                      new_name)
{
  if (!outcome.successful)
    {
      return ctx.error (instantiation_failure_of (new_name, outcome));
    }
  auto group = group_after_instantiation (
    ctx, track_id, group_type, fmt::format ("the plugin '{}'", new_name));
  if (!group.has_value ())
    {
      return ctx.error (group.error ());
    }
  auto &env = ctx.environment ();
  auto &registry = env.project_object_registry ();
  // The old plugin may have changed its position while the new one
  // instantiated: the new one takes the position it has now
  const auto group_plugins = (*group)->get_plugins (false);
  const auto old_position = std::ranges::find (
    group_plugins, old_id, [] (const plugins::PluginUuidReference &ref) {
      return type_safe::get (ref.id ());
    });
  if (old_position == group_plugins.end ())
    {
      return ctx.error (
        fmt::format (
          "the plugin '{}' was removed while the plugin '{}' instantiated",
          old_name, new_name));
    }
  const auto index = static_cast<int> (
    std::ranges::distance (group_plugins.begin (), old_position));
  {
    undo::UndoStack::ScopedMacro macro (
      env.undo_stack (),
      QObject::tr ("Replace %1")
        .arg (
          utils::Utf8String::from_utf8_encoded_string (old_name).to_qstring ()));
    auto * track = track_id.has_value () ? env.find_track (*track_id) : nullptr;
    const auto track_ref =
      track != nullptr ? std::optional (std::ref (*track)) : std::nullopt;
    try
      {
        if (
          !ctx.push_command (
            std::make_unique<commands::RemovePluginsCommand> (
              std::vector{
                commands::RemovePluginsCommand::PluginRemoveInfo{
                                                                 .plugin_ref = plugins::PluginUuidReference (
                    plugins::Plugin::Uuid (old_id), registry),
                                                                 .source_group = *group,
                                                                 .source_atl = automation_tracklist_of (track_ref) }
        },
              env.port_connections_manager (), registry)))
          {
            return ctx.applied ();
          }
        ctx.note_affected (uuid_to_string (old_id), "plugin");
        if (
          !ctx.push_command (
            std::make_unique<commands::AddPluginCommand> (
              **group, plugin_ref, index)))
          {
            return ctx.applied ();
          }
        ctx.note_affected (
          uuid_to_string (type_safe::get (plugin_ref.id ())), "plugin");
      }
    catch (const std::exception &e)
      {
        return ctx.error (
          fmt::format (
            "the plugin '{}' could not be replaced: {}", old_name, e.what ()));
      }
  }
  return ctx.applied (replacement_result (
    type_safe::get (plugin_ref.id ()), old_id, track_id, group_type, index));
}

} // namespace

OperationReport
replace_plugin (
  OperationContext          &ctx,
  plugins::Plugin           &plugin,
  const PluginDescriptorRef &requested)
{
  auto       &env = ctx.environment ();
  const auto &support = env.plugins ();
  if (support.catalog () == nullptr || support.plugin_factory () == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable,
        "this session cannot instantiate plugins");
    }
  auto old = owner_of (ctx, plugin);
  if (!old.has_value ())
    {
      return ctx.refused (old.error ().kind, old.error ().reason);
    }
  auto descriptor = resolve_descriptor (*support.catalog (), requested);
  if (!descriptor.has_value ())
    {
      return ctx.refused (descriptor.error ().kind, descriptor.error ().reason);
    }
  const auto &plugin_descriptor = **descriptor;
  const auto  new_kind =
    plugins::PluginGroup::group_type_for_descriptor (plugin_descriptor);
  const auto old_name = name_of (plugin);
  const auto new_name = std::string (plugin_descriptor.name_.str ());
  if (new_kind != old->group.type ())
    {
      return ctx.refused (
        utils::RefusalKind::Unsupported,
        fmt::format (
          "the plugin '{}' cannot replace the plugin '{}': the {} group takes {}",
          new_name, old_name, to_string (old->group.type ()),
          plugins_of (old->group.type ())));
    }
  const auto old_id = type_safe::get (plugin.get_uuid ());
  if (
    const auto refusal =
      capacity_refusal_of (old->group, 1, std::array{ old_id }))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  const auto index = position_of (old->group.get_plugins (false), old_id);

  auto started = start_instantiation (support, plugin_descriptor);
  if (!started.has_value ())
    {
      return ctx.error (
        fmt::format (
          "the plugin '{}' could not be created: {}", new_name,
          started.error ()));
    }

  const auto track_id = uuid_of (old->track);
  const auto group_type = old->group.type ();
  auto       result = replacement_result (
    type_safe::get (started->plugin_ref.id ()), old_id, track_id, group_type,
    index);
  OperationCompletion complete =
    [plugin_ref = started->plugin_ref, outcome = started->outcome, old_id,
     track_id, group_type, old_name,
     new_name] (OperationContext &completion_ctx) -> OperationReport {
    return finish_replacement (
      completion_ctx, plugin_ref, *outcome, old_id, track_id, group_type,
      old_name, new_name);
  };
  return ctx.job_started (
    std::move (started->end), std::move (result), std::move (complete));
}

} // namespace detail

std::vector<Operation>
make_plugin_operations ()
{
  return {
    Operation{ plugin_list_operation () },
    Operation{ plugin_get_operation () },
    Operation{ plugin_add_operation () },
    Operation{ plugin_remove_operation () },
    Operation{ plugin_move_operation () },
    Operation{ plugin_copy_operation () },
    Operation{ plugin_cut_operation () },
    Operation{ plugin_paste_operation () },
    Operation{ plugin_duplicate_operation () },
    Operation{ plugin_replace_operation () },
    Operation{ modulator_list_operation () },
  };
}

} // namespace zrythm::operations
