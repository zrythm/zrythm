// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "commands/add_plugin_command.h"
#include "plugins/plugin.h"
#include "plugins/plugin_catalog.h"
#include "plugins/plugin_configuration.h"
#include "plugins/plugin_factory.h"
#include "plugins/plugin_identity.h"
#include "structure/tracks/channel.h"
#include "structure/tracks/track.h"
#include "undo/undo_stack.h"
#include "utils/utf8_string.h"

#include <QPromise>
#include <QString>
#include <QUuid>

#include "operations/plugin_operations.h"
#include "operations/track_operations.h"
#include <fmt/format.h>

namespace zrythm::operations
{

namespace
{

using plugins::PluginGroup;
using structure::tracks::Track;

/** What the instantiation of a plugin ended with. */
struct InstantiationOutcome
{
  bool    successful = false;
  QString error;
};

/** The name of the groups of the kind @p type in the results. */
std::string_view
group_name (PluginGroup::DeviceGroupType type)
{
  switch (type)
    {
    case PluginGroup::DeviceGroupType::Instrument:
      return "instruments";
    case PluginGroup::DeviceGroupType::MIDI:
      return "midi_fx";
    case PluginGroup::DeviceGroupType::CV:
      return "modulators";
    case PluginGroup::DeviceGroupType::Audio:
      return "inserts";
    }
  std::unreachable ();
}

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
      const auto error = utils::Utf8String::from_qstring (outcome.error);
      return ctx.error (
        error.view ().empty ()
          ? fmt::format ("the plugin '{}' failed to instantiate", plugin_name)
          : fmt::format (
              "the plugin '{}' failed to instantiate: {}", plugin_name,
              error.view ()));
    }

  auto          &env = ctx.environment ();
  PluginGroup *  group{};
  nlohmann::json track_json = nullptr;
  if (track_id.has_value ())
    {
      auto * track = env.find_track (*track_id);
      if (track == nullptr)
        {
          return ctx.error (
            fmt::format (
              "the track that was to hold the plugin '{}' was removed while "
              "the plugin instantiated",
              plugin_name));
        }
      group = group_for (*track, group_type);
      if (group == nullptr)
        {
          return ctx.error (
            fmt::format (
              "the track '{}' can no longer hold the plugin '{}'",
              std::string (track->get_name ().view ()), plugin_name));
        }
      track_json = uuid_to_string (*track_id);
    }
  else if (group_type == PluginGroup::DeviceGroupType::CV)
    {
      group = env.plugins ().global_modulators ();
      if (group == nullptr)
        {
          return ctx.error (
            "this session has no rack for the modulators that belong to no "
            "track");
        }
    }
  if (group != nullptr)
    {
      if (const auto refusal = index_refusal_of (*group, index))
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
      { "plugin", plugin_json                           },
      { "track",  std::move (track_json)                },
      { "group",  std::string (group_name (group_type)) },
  });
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
  if (track.has_value ())
    {
      auto * target_group = group_for (**track, group_type);
      if (
        target_group == nullptr || !(*track)->canHostPlugin (&plugin_descriptor))
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported,
            fmt::format (
              "the track '{}' cannot host the plugin '{}': it has no plugin "
              "group for its category",
              std::string ((*track)->get_name ().view ()), plugin_name));
        }
      if (const auto refusal = index_refusal_of (*target_group, index))
        {
          return ctx.refused (refusal->kind, refusal->reason);
        }
      track_id = type_safe::get ((*track)->get_uuid ());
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
      if (
        const auto refusal =
          index_refusal_of (*support.global_modulators (), index))
        {
          return ctx.refused (refusal->kind, refusal->reason);
        }
    }
  else if (index.value_or (0) != 0)
    {
      return ctx.refused (
        utils::RefusalKind::OutOfRange,
        "index must be 0 when the plugin gets a new track");
    }

  // The work ends when the factory reports the end of the instantiation
  // to its handler, on the thread of the session
  const auto end = std::make_shared<QPromise<void>> ();
  end->start ();
  auto       work = end->future ();
  const auto outcome = std::make_shared<InstantiationOutcome> ();
  const auto created =
    [&] () -> std::expected<plugins::PluginUuidReference, std::string> {
    try
      {
        return support.plugin_factory ()->create_plugin_from_setting (
          *plugins::PluginConfiguration::create_new_for_descriptor (
            plugin_descriptor),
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
      }
    catch (const std::exception &e)
      {
        return std::unexpected (
          utils::Utf8String::from_utf8_encoded_string (e.what ()).str ());
      }
  }();
  if (!created.has_value ())
    {
      return ctx.error (
        fmt::format (
          "the plugin '{}' could not be created: {}", plugin_name, *created));
    }

  OperationCompletion complete =
    [plugin_ref = *created, outcome, track_id, index, group_type,
     plugin_name] (OperationContext &completion_ctx) -> OperationReport {
    return attach_plugin (
      completion_ctx, plugin_ref, *outcome, track_id, index, group_type,
      plugin_name);
  };
  return ctx.job_started (
    std::move (work),
    nlohmann::json{
      { "plugin", uuid_to_string (type_safe::get (created->id ())) },
      { "track",
       track_id.has_value ()
          ? nlohmann::json (uuid_to_string (*track_id))
          : nlohmann::json (nullptr)                               },
      { "group",  std::string (group_name (group_type))            },
  },
    std::move (complete));
}

} // namespace detail

std::vector<Operation>
make_plugin_operations ()
{
  return {
    Operation{ plugin_list_operation () },
    Operation{ plugin_add_operation () },
  };
}

} // namespace zrythm::operations
