// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <chrono>
#include <expected>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

#include "commands/add_track_command.h"
#include "commands/change_parameter_value_command.h"
#include "commands/delete_lane_command.h"
#include "commands/delete_tracks_command.h"
#include "commands/move_tracks_command.h"
#include "commands/route_track_command.h"
#include "commands/set_folder_parent_command.h"
#include "dsp/fader.h"
#include "dsp/parameter.h"
#include "plugins/plugin.h"
#include "plugins/plugin_group.h"
#include "plugins/plugin_instantiation.h"
#include "services/clipboard.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/project/clipboard_payload.h"
#include "structure/project/project_registry.h"
#include "structure/scenes/scene.h"
#include "structure/tracks/automation_track.h"
#include "structure/tracks/automation_tracklist.h"
#include "structure/tracks/channel.h"
#include "structure/tracks/track_lane_list.h"
#include "undo/undo_stack.h"
#include "utils/enum_utils.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include <QObject>
#include <QString>
#include <QUuid>

#include "operations/arranger_object_queries.h"
#include "operations/plugin_operations.h"
#include "operations/track_operations.h"

namespace zrythm::operations::detail
{

nlohmann::json
describe_track (
  const structure::tracks::Track           &track,
  const structure::scenes::SceneList       &scenes,
  const structure::tracks::TrackCollection &tracks)
{
  using structure::arrangement::ArrangerObjectOwner;
  using structure::arrangement::AudioClip;
  using structure::arrangement::MidiClip;

  nlohmann::json lanes = nlohmann::json::array ();
  if (const auto * lane_list = track.lanes (); lane_list != nullptr)
    {
      const auto describe_lane =
        [&] (const structure::tracks::TrackLaneUuidReference &lane_ref) {
          const auto &lane = *lane_ref.get ();
          auto        clips = clips_of (
            static_cast<const ArrangerObjectOwner<MidiClip> &> (lane));
          clips.append_range (clips_of (
            static_cast<const ArrangerObjectOwner<AudioClip> &> (lane)));
          return nlohmann::json{
            { "uuid",  uuid_to_string (lane)  },
            { "name",  utf8_of (lane.name ()) },
            { "clips", std::move (clips)      },
          };
        };
      lanes =
        lane_list->lanes () | std::views::transform (describe_lane)
        | std::ranges::to<std::vector> ();
    }

  // a scene holds one clip slot per track, in tracklist order
  const auto track_index =
    static_cast<std::size_t> (tracks.get_track_index (track.get_uuid ()));
  assert (track_index < tracks.track_count ());
  const auto describe_slot = [&] (const auto &scene) {
    assert (track_index < scene->clipSlots ()->clip_slots ().size ());
    const auto &slot =
      *scene->clipSlots ()->clip_slots ().at (track_index).get ();
    nlohmann::json described{
      { "scene_name", utf8_of (scene->name ()) },
      { "uuid",       uuid_to_string (slot)    },
    };
    const auto * clip = slot.clip ();
    described["clip"] =
      clip != nullptr
        ? nlohmann::json (uuid_to_string (*clip))
        : nlohmann::json (nullptr);
    return described;
  };
  const auto clip_slots =
    scenes.scenes () | std::views::transform (describe_slot)
    | std::ranges::to<std::vector> ();

  const auto describe_automation_track =
    [&] (const structure::tracks::AutomationTrack * automation_track) {
      nlohmann::json described{
        { "uuid",  uuid_to_string (*automation_track) },
        { "clips", clips_of (*automation_track)       },
      };
      if (
        const auto * parameter = automation_track->parameter ();
        parameter != nullptr)
        {
          described["label"] = utf8_of (parameter->label ());
          described["parameter"] = uuid_to_string (*parameter);
        }
      return described;
    };
  std::vector<nlohmann::json> automation_tracks;
  if (const auto * list = track.automationTracklist (); list != nullptr)
    {
      automation_tracks =
        list->automation_tracks ()
        | std::views::transform (describe_automation_track)
        | std::ranges::to<std::vector> ();
    }

  // a track has one plugin group per category, and each list is in
  // group order
  const auto *   channel = track.channel ();
  nlohmann::json plugins = nlohmann::json::object ();
  using GroupType = plugins::PluginGroup::DeviceGroupType;
  plugins[std::string (to_string (GroupType::Instrument))] =
    describe_plugins (channel != nullptr ? channel->instruments () : nullptr);
  plugins[std::string (to_string (GroupType::MIDI))] =
    describe_plugins (channel != nullptr ? channel->midiFx () : nullptr);
  plugins[std::string (to_string (GroupType::Audio))] =
    describe_plugins (channel != nullptr ? channel->inserts () : nullptr);
  plugins[std::string (to_string (GroupType::CV))] =
    describe_plugins (track.modulators ());

  nlohmann::json folder_parent = nullptr;
  if (
    const auto parent = tracks.get_folder_parent (track.get_uuid ());
    parent.has_value ())
    {
      folder_parent = uuid_to_string (type_safe::get (parent.value ()));
    }

  nlohmann::json fader_parameters = nullptr;
  if (channel != nullptr)
    {
      if (const auto * fader = channel->fader (); fader != nullptr)
        {
          fader_parameters = nlohmann::json{
            { "mute",   uuid_to_string (fader->get_mute_param ())   },
            { "solo",   uuid_to_string (fader->get_solo_param ())   },
            { "listen", uuid_to_string (fader->get_listen_param ()) },
          };
        }
    }

  return nlohmann::json{
    { "track",
     { { "uuid", uuid_to_string (track) },
        { "name", utf8_of (track.name ()) },
        { "type", track.type () },
        { "folder_parent", std::move (folder_parent) } }  },
    { "lanes",             std::move (lanes)              },
    { "clip_slots",        std::move (clip_slots)         },
    { "automation_tracks", std::move (automation_tracks)  },
    { "plugins",           std::move (plugins)            },
    { "fader_parameters",  std::move (fader_parameters)   },
    { "objects",           owned_objects_of_track (track) },
  };
}

std::expected<std::optional<structure::tracks::Track *>, Refusal>
add_empty_track (OperationContext &ctx, structure::tracks::Track::Type type)
{
  using Track = structure::tracks::Track;
  if (!Track::type_is_deletable (type))
    {
      return std::unexpected (
        Refusal{
          .kind = utils::RefusalKind::Unsupported,
          .reason = fmt::format (
            "track type '{}' is a singleton and cannot be added",
            ENUM_NAME (type)) });
    }

  auto &env = ctx.environment ();
  auto  track_ref = env.track_factory ().create_empty_track (type);
  track_ref.get ()->setName (
    env.track_collection ()
      .get_unique_name_for_track (track_ref.id (), track_ref.get ()->get_name ())
      .to_qstring ());
  const auto routes_to_master =
    track_ref.get ()->output_signal_type () == dsp::PortType::Audio;
  if (routes_to_master && env.singleton_tracks ().masterTrack () == nullptr)
    {
      return std::unexpected (
        Refusal{
          .kind = utils::RefusalKind::Unavailable,
          .reason = "this session has no master track to route to" });
    }

  const bool added = [&] {
    undo::UndoStack::ScopedMacro macro (
      env.undo_stack (), QObject::tr ("Add Track"));
    const bool pushed = ctx.push_command (
      std::make_unique<commands::AddEmptyTrackCommand> (
        env.track_collection (), track_ref));
    if (pushed)
      {
        ctx.note_affected (
          uuid_to_string (type_safe::get (track_ref.id ())), "track");
        if (routes_to_master)
          {
            // a refused push turns the report into an error report
            std::ignore = ctx.push_command (
              std::make_unique<commands::RouteTrackCommand> (
                env.track_routing (), track_ref.id (),
                env.singleton_tracks ().masterTrack ()->get_uuid ()));
          }
      }
    return pushed;
  }();
  // The track lives as long as track_ref holds its reference: the
  // caller gets the track only when the stack accepted the command
  return added ? std::optional (track_ref.get ()) : std::nullopt;
}

namespace
{

/** The name of @p track in the messages of reports. */
std::string
name_of (const structure::tracks::Track &track)
{
  return std::string (track.get_name ().view ());
}

/**
 * Why @p tracks may not be handled as one list, or no value when they
 * may. A track that appears twice would be moved, removed or copied
 * twice.
 */
std::optional<Refusal>
duplicate_track_refusal (
  std::span<const structure::tracks::Track * const> tracks)
{
  std::unordered_set<structure::tracks::Track::Uuid> seen;
  for (const auto * track : tracks)
    {
      if (!seen.insert (track->get_uuid ()).second)
        {
          return Refusal{
            .kind = utils::RefusalKind::InvalidParameter,
            .reason =
              fmt::format ("the track '{}' is named twice", name_of (*track))
          };
        }
    }
  return std::nullopt;
}

/**
 * References to @p tracks in their current order, followed by the
 * descendants of each foldable track that is not already included.
 */
std::vector<structure::tracks::TrackUuidReference>
track_refs_with_descendants (
  const OperationEnvironment                 &env,
  std::span<structure::tracks::Track * const> tracks)
{
  const auto &collection = env.track_collection ();
  auto       &registry = env.project_object_registry ();
  auto        refs =
    tracks | std::views::transform ([&] (structure::tracks::Track * track) {
      return structure::tracks::TrackUuidReference{
        track->get_uuid (), registry
      };
    })
    | std::ranges::to<std::vector> ();
  auto seen =
    refs | std::views::transform (&structure::tracks::TrackUuidReference::id)
    | std::ranges::to<std::unordered_set> ();
  for (auto * track : tracks)
    {
      if (!collection.is_track_foldable (track->get_uuid ()))
        {
          continue;
        }
      for (
        const auto &descendant_id :
        collection.get_all_descendants (track->get_uuid ()))
        {
          if (seen.insert (descendant_id).second)
            {
              refs.emplace_back (descendant_id, registry);
            }
        }
    }
  return refs;
}

} // namespace

OperationReport
move_tracks (
  OperationContext                           &ctx,
  std::span<structure::tracks::Track * const> tracks,
  int                                         target_position,
  std::optional<structure::tracks::Track *>   target_folder)
{
  auto &env = ctx.environment ();
  auto &collection = env.track_collection ();
  if (const auto refusal = duplicate_track_refusal (tracks))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  const auto track_count = static_cast<int> (collection.track_count ());
  if (target_position > track_count)
    {
      return ctx.refused (
        utils::RefusalKind::OutOfRange,
        fmt::format (
          "target_position must be at most {}, the number of tracks",
          track_count));
    }

  std::optional<structure::tracks::Track::Uuid> target_folder_uuid;
  if (target_folder.has_value ())
    {
      const auto * folder = target_folder.value ();
      if (!structure::tracks::Track::type_is_foldable (folder->type ()))
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported,
            fmt::format (
              "the track '{}' is not a folder track", name_of (*folder)));
        }
      target_folder_uuid = folder->get_uuid ();
    }
  else if (
    const auto enclosing =
      collection.get_enclosing_folder (static_cast<size_t> (target_position));
    enclosing.has_value ())
    {
      target_folder_uuid = enclosing;
    }

  auto refs = track_refs_with_descendants (env, tracks);
  auto moved =
    refs | std::views::transform ([] (const auto &ref) {
      return uuid_to_string (type_safe::get (ref.id ()));
    })
    | std::ranges::to<std::vector> ();
  try
    {
      auto command = std::make_unique<commands::MoveTracksCommand> (
        collection, std::move (refs), target_position, target_folder_uuid);
      if (ctx.push_command (std::move (command)))
        {
          for (const auto &uuid : moved)
            {
              ctx.note_affected (uuid, "track");
            }
        }
    }
  catch (const std::exception &e)
    {
      return ctx.error (
        fmt::format ("the tracks could not be moved: {}", e.what ()));
    }
  return ctx.applied (
    nlohmann::json{
      { "tracks", std::move (moved) }
  });
}

OperationReport
remove_tracks (
  OperationContext                           &ctx,
  std::span<structure::tracks::Track * const> tracks)
{
  auto &env = ctx.environment ();
  auto &collection = env.track_collection ();
  if (const auto refusal = duplicate_track_refusal (tracks))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  for (const auto * track : tracks)
    {
      if (!structure::tracks::Track::type_is_deletable (track->type ()))
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported,
            fmt::format (
              "the track '{}' is a singleton and cannot be removed",
              name_of (*track)));
        }
    }

  auto refs = track_refs_with_descendants (env, tracks);
  auto removed =
    refs | std::views::transform ([] (const auto &ref) {
      return uuid_to_string (type_safe::get (ref.id ()));
    })
    | std::ranges::to<std::vector> ();
  try
    {
      auto command = std::make_unique<commands::DeleteTracksCommand> (
        collection, env.track_routing (), std::move (refs));
      if (ctx.push_command (std::move (command)))
        {
          for (const auto &uuid : removed)
            {
              ctx.note_affected (uuid, "track");
            }
        }
    }
  catch (const std::exception &e)
    {
      return ctx.error (
        fmt::format ("the tracks could not be removed: {}", e.what ()));
    }
  return ctx.applied (
    nlohmann::json{
      { "tracks", std::move (removed) }
  });
}

OperationReport
remove_track_lane (OperationContext &ctx, structure::tracks::TrackLane &lane)
{
  auto          &env = ctx.environment ();
  auto *         list = lane.owner_list ();
  const auto *   track = list != nullptr ? list->track () : nullptr;
  const auto     lane_uuid = uuid_to_string (lane);
  nlohmann::json result{
    { "lane",  lane_uuid           },
    { "track",
     track != nullptr
        ? nlohmann::json (uuid_to_string (*track))
        : nlohmann::json (nullptr) },
  };
  if (list == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::InvalidState, "the lane is not attached to a track");
    }
  try
    {
      auto command = std::make_unique<commands::DeleteLaneCommand> (
        *list,
        structure::tracks::TrackLaneUuidReference{
          lane.get_uuid (), env.project_object_registry () });
      if (ctx.push_command (std::move (command)))
        {
          ctx.note_affected (lane_uuid, "lane");
          if (track != nullptr)
            {
              ctx.note_affected (uuid_to_string (*track), "track");
            }
        }
    }
  catch (const std::invalid_argument &e)
    {
      return ctx.refused (utils::RefusalKind::InvalidState, e.what ());
    }
  catch (const std::exception &e)
    {
      return ctx.error (
        fmt::format ("the lane could not be deleted: {}", e.what ()));
    }
  return ctx.applied (std::move (result));
}

OperationReport
clear_fader_toggle (OperationContext &ctx, FaderToggle toggle)
{
  auto      &env = ctx.environment ();
  auto      &collection = env.track_collection ();
  auto      &registry = env.project_object_registry ();
  const auto parameter_of =
    [] (dsp::Fader &fader, FaderToggle which) -> dsp::ProcessorParameter & {
    switch (which)
      {
      case FaderToggle::Solo:
        return fader.get_solo_param ();
      case FaderToggle::Mute:
        return fader.get_mute_param ();
      case FaderToggle::Listen:
        return fader.get_listen_param ();
      }
    std::unreachable ();
  };
  const auto enabled = [&] (const structure::tracks::TrackUuidReference &ref) {
    const auto * track = ref.get ();
    if (track == nullptr)
      {
        return false;
      }
    const auto * channel = track->channel ();
    if (channel == nullptr)
      {
        return false;
      }
    auto * fader = channel->fader ();
    if (fader == nullptr)
      {
        return false;
      }
    const auto &parameter = parameter_of (*fader, toggle);
    return parameter.range ().isToggled (parameter.baseValue ());
  };
  const auto label = [toggle] () -> QString {
    switch (toggle)
      {
      case FaderToggle::Solo:
        return QObject::tr ("Unsolo All Tracks");
      case FaderToggle::Mute:
        return QObject::tr ("Unmute All Tracks");
      case FaderToggle::Listen:
        return QObject::tr ("Unlisten All Tracks");
      }
    std::unreachable ();
  };

  std::vector<std::string> changed;
  if (std::ranges::none_of (collection.tracks (), enabled))
    {
      return ctx.applied (
        nlohmann::json{
          { "parameters", changed }
      });
    }
  {
    undo::UndoStack::ScopedMacro macro (env.undo_stack (), label ());
    for (const auto &track_ref : collection.tracks ())
      {
        if (!enabled (track_ref))
          {
            continue;
          }
        auto &parameter =
          parameter_of (*track_ref.get ()->channel ()->fader (), toggle);
        if (
          ctx.push_command (
            std::make_unique<commands::ChangeParameterValueCommand> (
              parameter, registry, 0.f)))
          {
            auto uuid = uuid_to_string (parameter);
            ctx.note_affected (uuid, "parameter");
            changed.push_back (std::move (uuid));
          }
      }
  }
  return ctx.applied (
    nlohmann::json{
      { "parameters", std::move (changed) }
  });
}

namespace
{

using structure::project::ClipboardPayload;
using structure::project::ProjectRegistry;

/** How long track clipboard edits wait for plugin instantiations. */
constexpr int  kTrackInstantiationWaitSeconds = 30;
constexpr auto kTrackInstantiationWait =
  std::chrono::seconds (kTrackInstantiationWaitSeconds);

/** The UUIDs @p uuids in the string form reports carry. */
std::vector<std::string>
uuid_strings_of (std::span<const QUuid> uuids)
{
  return uuids | std::views::transform ([] (const QUuid &uuid) {
           return uuid_to_string (uuid);
         })
         | std::ranges::to<std::vector> ();
}

/** @p uuid without braces, in the form clipboard metadata stores UUIDs. */
std::string
metadata_uuid_string (const QUuid &uuid)
{
  return utils::Utf8String::from_qstring (uuid.toString (QUuid::WithoutBraces))
    .str ();
}

/** A track payload and the UUIDs of its root tracks. */
struct PreparedTrackCopy
{
  ClipboardPayload   payload;
  std::vector<QUuid> root_ids;
};

/** A folder parent entry of the copy metadata. */
struct FolderParentEntry
{
  QUuid child;
  QUuid parent;
};

/** An output routing entry of the copy metadata. */
struct TrackRoutingEntry
{
  QUuid                source;
  std::optional<QUuid> target;
};

/**
 * The tracks of a clipboard payload after their import: filtered for
 * this project, with fresh UUIDs and registered in the project
 * registry, waiting to join the collection.
 */
struct ImportedTracks
{
  ClipboardPayload               payload;
  std::vector<QUuid>             roots;
  std::vector<QUuid>             imported_ids;
  std::vector<QUuid>             plugin_ids;
  std::vector<FolderParentEntry> folder_parents;
  std::vector<TrackRoutingEntry> routing_entries;
  std::size_t                    dropped_audio_objects = 0;
  std::size_t                    severed_references = 0;
  bool                           cross_project = false;
};

/**
 * Builds the clipboard payload of @p tracks, expanded to include the
 * descendants of foldable tracks and canonicalized to collection order.
 */
std::expected<PreparedTrackCopy, Refusal>
build_tracks_payload (
  OperationEnvironment                       &env,
  std::span<structure::tracks::Track * const> tracks)
{
  if (const auto refusal = duplicate_track_refusal (tracks))
    {
      return std::unexpected (*refusal);
    }
  for (const auto * track : tracks)
    {
      if (!track->is_copyable ())
        {
          return std::unexpected (
            Refusal{
              .kind = utils::RefusalKind::Unsupported,
              .reason = fmt::format (
                "the track '{}' cannot be copied", name_of (*track)) });
        }
    }

  // Folders carry their descendants, which are not JSON children of the
  // folder track
  auto        refs = track_refs_with_descendants (env, tracks);
  const auto &collection = env.track_collection ();
  std::ranges::sort (refs, [&collection] (const auto &a, const auto &b) {
    return collection.get_track_index (a.id ())
           < collection.get_track_index (b.id ());
  });
  const auto unique_range = std::ranges::unique (
    refs, [] (const auto &a, const auto &b) { return a.id () == b.id (); });
  refs.erase (unique_range.begin (), unique_range.end ());
  const auto root_ids =
    refs | std::views::transform ([] (const auto &ref) {
      return type_safe::get (ref.id ());
    })
    | std::ranges::to<std::vector> ();

  // Routing lives outside track JSON: capture each root's output target
  // as metadata so a paste can restore in-set routes and keep or default
  // out-of-set ones
  nlohmann::json routing_entries = nlohmann::json::array ();
  for (const auto &ref : refs)
    {
      if (auto target = env.track_routing ().get_output_track (ref.id ()))
        {
          routing_entries.push_back (
            {
              { std::string (ClipboardPayload::kRoutingSourceMetadataKey),
               metadata_uuid_string (type_safe::get (ref.id ()))     },
              { std::string (ClipboardPayload::kRoutingTargetMetadataKey),
               metadata_uuid_string (type_safe::get (target->id ())) }
          });
        }
    }

  // Folder nesting is collection-level state keyed by UUID: capture the
  // parent of each root whose parent is also a root
  nlohmann::json folder_parents = nlohmann::json::object ();
  for (const auto &ref : refs)
    {
      const auto parent = collection.get_folder_parent (ref.id ());
      if (
        parent.has_value ()
        && std::ranges::contains (root_ids, type_safe::get (parent.value ())))
        {
          folder_parents[metadata_uuid_string (type_safe::get (ref.id ()))] =
            metadata_uuid_string (type_safe::get (parent.value ()));
        }
    }

  nlohmann::json metadata = nlohmann::json::object ();
  if (!routing_entries.empty ())
    {
      metadata[std::string (ClipboardPayload::kRoutingMetadataKey)] =
        std::move (routing_entries);
    }
  if (!folder_parents.empty ())
    {
      metadata[std::string (ClipboardPayload::kFolderParentsMetadataKey)] =
        std::move (folder_parents);
    }

  try
    {
      auto payload = ClipboardPayload::create (
        *env.project_registry (), ClipboardPayload::Type::Tracks, root_ids,
        env.project_id (), std::move (metadata));
      return PreparedTrackCopy{ std::move (payload), root_ids };
    }
  catch (const std::exception &e)
    {
      z_warning ("Failed to serialize the tracks: {}", e.what ());
      return std::unexpected (
        Refusal{
          .kind = utils::RefusalKind::InvalidState,
          .reason = "the tracks could not be copied to the clipboard" });
    }
}

/**
 * Parses the folder parent metadata of @p payload. Refuses with
 * InvalidState when an entry names a track outside @p root_ids, orders a
 * parent after its child, or names a parent that is not a foldable track.
 */
std::expected<std::vector<FolderParentEntry>, Refusal>
parse_folder_parents (
  const ClipboardPayload &payload,
  std::span<const QUuid>  root_ids,
  utils::IObjectRegistry &project_registry)
{
  std::vector<FolderParentEntry> entries;
  try
    {
      const auto &metadata = payload.metadata ();
      const auto  it = metadata.find (
        std::string (ClipboardPayload::kFolderParentsMetadataKey));
      if (it == metadata.end () || !it->is_object ())
        {
          return entries;
        }
      const auto root_position =
        [&root_ids] (const QUuid &id) -> std::optional<std::size_t> {
        const auto pos = std::ranges::find (root_ids, id);
        if (pos == root_ids.end ())
          {
            return std::nullopt;
          }
        return static_cast<std::size_t> (pos - root_ids.begin ());
      };
      for (const auto &[child_text, parent_json] : it->items ())
        {
          const auto child_id = QUuid::fromString (
            utils::Utf8String::from_utf8_encoded_string (child_text)
              .to_qstring ());
          const auto parent_id = QUuid::fromString (
            utils::Utf8String::from_utf8_encoded_string (
              parent_json.get<std::string> ())
              .to_qstring ());
          const auto   child_pos = root_position (child_id);
          const auto   parent_pos = root_position (parent_id);
          const auto * parent = qobject_cast<structure::tracks::Track *> (
            project_registry.find_by_raw_uuid (parent_id));
          if (
            !child_pos.has_value () || !parent_pos.has_value ()
            || *parent_pos >= *child_pos || parent == nullptr
            || !structure::tracks::Track::type_is_foldable (parent->type ()))
            {
              z_warning (
                "Clipboard: invalid folder nesting {} -> {} refused",
                uuid_to_string (child_id), uuid_to_string (parent_id));
              return std::unexpected (
                Refusal{
                  .kind = utils::RefusalKind::InvalidState,
                  .reason =
                    "the clipboard tracks contain invalid folder nesting" });
            }
          entries.push_back (FolderParentEntry{ child_id, parent_id });
        }
    }
  catch (const std::exception &e)
    {
      // Payloads set in-process bypass decode-time schema validation
      z_warning ("Clipboard: malformed folder nesting refused: {}", e.what ());
      return std::unexpected (
        Refusal{
          .kind = utils::RefusalKind::InvalidState,
          .reason = "the clipboard tracks contain invalid folder nesting" });
    }
  return entries;
}

/**
 * Parses the output routing metadata of @p payload. Refuses with
 * InvalidState when the metadata is malformed.
 */
std::expected<std::vector<TrackRoutingEntry>, Refusal>
parse_routing_entries (const ClipboardPayload &payload)
{
  std::vector<TrackRoutingEntry> entries;
  try
    {
      const auto &metadata = payload.metadata ();
      const auto  it =
        metadata.find (std::string (ClipboardPayload::kRoutingMetadataKey));
      if (it == metadata.end ())
        {
          return entries;
        }
      if (!it->is_array ())
        {
          return std::unexpected (
            Refusal{
              .kind = utils::RefusalKind::InvalidState,
              .reason =
                "the clipboard tracks contain invalid routing metadata" });
        }
      for (const auto &entry : *it)
        {
          if (!entry.is_object ())
            {
              throw std::runtime_error ("a routing entry is not an object");
            }
          const auto source_id = QUuid::fromString (
            utils::Utf8String::from_utf8_encoded_string (
              entry
                .at (std::string (ClipboardPayload::kRoutingSourceMetadataKey))
                .get<std::string> ())
              .to_qstring ());
          std::optional<QUuid> target_id;
          const auto           target_it = entry.find (
            std::string (ClipboardPayload::kRoutingTargetMetadataKey));
          if (
            target_it != entry.end () && !target_it->is_null ()
            && target_it->is_string ())
            {
              target_id = QUuid::fromString (
                utils::Utf8String::from_utf8_encoded_string (
                  target_it->get<std::string> ())
                  .to_qstring ());
            }
          entries.push_back (TrackRoutingEntry{ source_id, target_id });
        }
    }
  catch (const std::exception &e)
    {
      z_warning ("Clipboard: malformed routing metadata refused: {}", e.what ());
      return std::unexpected (
        Refusal{
          .kind = utils::RefusalKind::InvalidState,
          .reason = "the clipboard tracks contain invalid routing metadata" });
    }
  return entries;
}

/**
 * The UUIDs of the plugins in the registry JSON of @p payload, or a
 * refusal when the payload holds malformed plugin data.
 */
std::expected<std::vector<QUuid>, Refusal>
plugin_ids_of_payload (const ClipboardPayload &payload)
{
  std::vector<QUuid> plugin_ids;
  try
    {
      const auto &registry_json = payload.registry_json ();
      const auto  bucket_it =
        registry_json.find (std::string (ProjectRegistry::kPluginsKey));
      if (bucket_it != registry_json.end ())
        {
          for (const auto &entry : *bucket_it)
            {
              plugin_ids.push_back (
                QUuid::fromString (
                  utils::Utf8String::from_utf8_encoded_string (
                    entry.at ("id").get<std::string> ())
                    .to_qstring ()));
            }
        }
    }
  catch (const std::exception &e)
    {
      z_warning ("Clipboard: malformed plugin data refused: {}", e.what ());
      return std::unexpected (
        Refusal{
          .kind = utils::RefusalKind::InvalidState,
          .reason = "the clipboard tracks carry malformed plugin data" });
    }
  return plugin_ids;
}

/**
 * Imports @p source into the project registry of the session of @p ctx,
 * filtered for the project and with fresh UUIDs.
 */
std::expected<std::shared_ptr<ImportedTracks>, Refusal>
import_track_payload (OperationContext &ctx, const ClipboardPayload &source)
{
  auto  &env = ctx.environment ();
  auto * registry = env.project_registry ();
  auto   imported = std::make_shared<ImportedTracks> ();
  imported->cross_project =
    !env.project_id ().isEmpty ()
    && source.source_project_id () != env.project_id ();
  try
    {
      auto filtered = source.filtered_for_target (*registry);
      if (!filtered.payload.has_value ())
        {
          return std::unexpected (
            Refusal{
              .kind = utils::RefusalKind::InvalidState,
              .reason =
                "the clipboard contents cannot be pasted into this project" });
        }
      imported->payload = ClipboardPayload::with_regenerated_uuids (
        std::move (*filtered.payload));
      imported->roots.assign (
        imported->payload.roots ().begin (), imported->payload.roots ().end ());
      imported->imported_ids = imported->payload.import_into (*registry);
      imported->dropped_audio_objects = filtered.dropped_audio_objects;
      imported->severed_references = filtered.severed_references;
    }
  catch (const std::exception &e)
    {
      z_warning (
        "Failed to prepare the clipboard contents for pasting: {}", e.what ());
      return std::unexpected (
        Refusal{
          .kind = utils::RefusalKind::InvalidState,
          .reason = "the clipboard contents could not be pasted" });
    }
  return imported;
}

/**
 * Validates the imported tracks of @p imported. Returns the refusal
 * when the payload holds no tracks, an imported track is missing, or
 * its folder nesting or routing metadata is invalid.
 */
std::optional<Refusal>
validate_imported_tracks (OperationContext &ctx, ImportedTracks &imported)
{
  if (imported.roots.empty ())
    {
      return Refusal{
        .kind = utils::RefusalKind::InvalidState,
        .reason = "the clipboard holds no tracks"
      };
    }
  auto folder_parents = parse_folder_parents (
    imported.payload, imported.roots,
    ctx.environment ().project_object_registry ());
  if (!folder_parents.has_value ())
    {
      return folder_parents.error ();
    }
  imported.folder_parents = std::move (*folder_parents);
  auto routing_entries = parse_routing_entries (imported.payload);
  if (!routing_entries.has_value ())
    {
      return routing_entries.error ();
    }
  imported.routing_entries = std::move (*routing_entries);
  auto plugin_ids = plugin_ids_of_payload (imported.payload);
  if (!plugin_ids.has_value ())
    {
      return plugin_ids.error ();
    }
  imported.plugin_ids = std::move (*plugin_ids);
  for (const auto &root_id : imported.roots)
    {
      if (!ctx.environment ().project_object_registry ().contains (root_id))
        {
          return Refusal{
            .kind = utils::RefusalKind::InvalidState,
            .reason = "an imported track is no longer registered"
          };
        }
    }
  return std::nullopt;
}

/** Deletes the objects an imported track payload registered. */
void
cleanup_imported_tracks (OperationContext &ctx, const ImportedTracks &imported)
{
  auto * registry = ctx.environment ().project_registry ();
  if (registry != nullptr)
    {
      imported.payload.cleanup_failed_import (*registry, imported.imported_ids);
    }
}

/** The error report of an import that cannot be attached. */
OperationReport
fail_track_import (
  OperationContext     &ctx,
  const ImportedTracks &imported,
  std::string           message)
{
  cleanup_imported_tracks (ctx, imported);
  return ctx.error (std::move (message));
}

/** The refusal report of an import that cannot be attached. */
OperationReport
refuse_track_import (
  OperationContext     &ctx,
  const ImportedTracks &imported,
  Refusal               refusal)
{
  cleanup_imported_tracks (ctx, imported);
  return ctx.refused (refusal.kind, refusal.reason);
}

/** The result of a paste or a duplication, with the counts of the paste. */
nlohmann::json
track_placement_result (const ImportedTracks &imported)
{
  return nlohmann::json{
    { "tracks",                uuid_strings_of (imported.roots) },
    { "dropped_audio_objects", imported.dropped_audio_objects   },
    { "severed_references",    imported.severed_references      },
    { "cross_project",         imported.cross_project           },
  };
}

/** Why the imported plugins of @p imported are not ready to attach, or
 * no value when they all instantiated successfully. */
std::optional<std::string>
instantiation_problem (OperationContext &ctx, const ImportedTracks &imported)
{
  auto &registry = ctx.environment ().project_object_registry ();
  for (const auto &plugin_id : imported.plugin_ids)
    {
      auto * plugin =
        qobject_cast<plugins::Plugin *> (registry.find_by_raw_uuid (plugin_id));
      if (plugin == nullptr)
        {
          return "an imported plugin is no longer registered";
        }
      const auto name = std::string (plugin->get_name ().view ());
      switch (plugin->instantiationStatus ())
        {
        case plugins::Plugin::InstantiationStatus::Successful:
          break;
        case plugins::Plugin::InstantiationStatus::Pending:
          return fmt::format (
            "the plugin '{}' was still instantiating after {} seconds", name,
            kTrackInstantiationWaitSeconds);
        case plugins::Plugin::InstantiationStatus::Failed:
          return fmt::format ("the plugin '{}' failed to instantiate", name);
        }
    }
  return std::nullopt;
}

/**
 * Attaches the imported tracks of @p imported to the collection in one
 * undo step named @p label, at @p target_position and into
 * @p explicit_target_folder when given.
 */
OperationReport
attach_imported_tracks (
  OperationContext                             &ctx,
  const std::shared_ptr<ImportedTracks>        &imported,
  std::optional<int>                            target_position,
  std::optional<structure::tracks::Track::Uuid> explicit_target_folder,
  const QString                                &label)
{
  using structure::tracks::Track;
  using structure::tracks::TrackUuidReference;

  auto  &env = ctx.environment ();
  auto * registry = env.project_registry ();
  if (const auto problem = instantiation_problem (ctx, *imported))
    {
      return fail_track_import (ctx, *imported, *problem);
    }
  auto &collection = env.track_collection ();
  if (target_position.has_value ())
    {
      const auto track_count = static_cast<int> (collection.track_count ());
      if (*target_position > track_count)
        {
          return fail_track_import (
            ctx, *imported,
            fmt::format (
              "target_position must be at most {}, the number of tracks",
              track_count));
        }
    }

  std::vector<TrackUuidReference> root_refs;
  root_refs.reserve (imported->roots.size ());
  for (const auto &root_id : imported->roots)
    {
      TrackUuidReference root_ref{
        Track::Uuid (root_id), env.project_object_registry ()
      };
      if (root_ref.get () == nullptr)
        {
          return fail_track_import (
            ctx, *imported, "an imported track is no longer registered");
        }
      root_refs.push_back (std::move (root_ref));
    }
  if (root_refs.empty ())
    {
      return fail_track_import (ctx, *imported, "the clipboard holds no tracks");
    }

  imported->payload.discard_imports_except (
    *registry, imported->imported_ids, imported->roots);

  {
    undo::UndoStack::ScopedMacro macro (env.undo_stack (), label);
    std::vector<QUuid>           attached_ids;
    attached_ids.reserve (root_refs.size ());
    for (const auto &root_ref : root_refs)
      {
        auto * track = root_ref.get ();
        track->setName (
          collection
            .get_unique_name_for_track (root_ref.id (), track->get_name ())
            .to_qstring ());
        if (
          !ctx.push_command (
            std::make_unique<commands::AddEmptyTrackCommand> (
              collection, root_ref)))
          {
            imported->payload.discard_imports_except (
              *registry, imported->imported_ids, attached_ids);
            return ctx.applied ();
          }
        attached_ids.push_back (type_safe::get (root_ref.id ()));
        ctx.note_affected (
          uuid_to_string (type_safe::get (root_ref.id ())), "track");
      }

    const auto pasted_count = static_cast<int> (root_refs.size ());
    const auto collection_end =
      static_cast<int> (collection.track_count ()) - pasted_count;
    std::optional<Track::Uuid> target_folder = explicit_target_folder;
    if (!target_folder.has_value () && target_position.has_value ())
      {
        target_folder = collection.get_enclosing_folder (
          static_cast<size_t> (*target_position));
      }
    if (
      target_position.has_value ()
      && ((*target_position < collection_end)
          || (*target_position == collection_end
              && target_folder.has_value ())))
      {
        std::ignore = ctx.push_command (
          std::make_unique<commands::MoveTracksCommand> (
            collection, std::move (root_refs), *target_position, target_folder));
      }

    for (const auto &[child_id, parent_id] : imported->folder_parents)
      {
        std::ignore = ctx.push_command (
          std::make_unique<commands::SetFolderParentCommand> (
            collection, Track::Uuid (child_id), Track::Uuid (parent_id)));
      }

    for (const auto &entry : imported->routing_entries)
      {
        if (!std::ranges::contains (imported->roots, entry.source))
          {
            z_warning (
              "Clipboard: routing entry for unknown track {} skipped",
              uuid_to_string (entry.source));
            continue;
          }
        std::optional<Track::Uuid> target_id;
        if (entry.target.has_value ())
          {
            const auto stored_target = entry.target.value ();
            const bool resolves_to_track =
              std::ranges::contains (imported->roots, stored_target)
              || qobject_cast<Track *> (
                   env.project_object_registry ().find_by_raw_uuid (stored_target))
                   != nullptr;
            if (resolves_to_track)
              {
                target_id = Track::Uuid (stored_target);
              }
          }
        if (!target_id.has_value ())
          {
            const auto * source_track = qobject_cast<Track *> (
              env.project_object_registry ().find_by_raw_uuid (entry.source));
            if (
              source_track != nullptr
              && source_track->output_signal_type () == dsp::PortType::Audio
              && env.singleton_tracks ().masterTrack () != nullptr)
              {
                target_id = env.singleton_tracks ().masterTrack ()->get_uuid ();
              }
          }
        if (target_id.has_value ())
          {
            std::ignore = ctx.push_command (
              std::make_unique<commands::RouteTrackCommand> (
                env.track_routing (), Track::Uuid (entry.source), target_id));
          }
      }
  }
  return ctx.applied (track_placement_result (*imported));
}

/** Whether @p payload is the track clipboard payload of @p ctx. */
std::optional<Refusal>
clipboard_payload_refusal (
  OperationContext        &ctx,
  const ClipboardPayload * payload)
{
  const auto * clipboard = ctx.environment ().clipboard ();
  if (clipboard == nullptr || ctx.environment ().project_registry () == nullptr)
    {
      return Refusal{
        .kind = utils::RefusalKind::Unavailable,
        .reason = "this session has no clipboard"
      };
    }
  if (payload == nullptr)
    {
      return Refusal{
        .kind = utils::RefusalKind::InvalidState,
        .reason = "the clipboard is empty"
      };
    }
  if (payload->type () != ClipboardPayload::Type::Tracks)
    {
      return Refusal{
        .kind = utils::RefusalKind::InvalidState,
        .reason = "the clipboard does not hold tracks"
      };
    }
  return std::nullopt;
}

} // namespace

OperationReport
copy_tracks (
  OperationContext                           &ctx,
  std::span<structure::tracks::Track * const> tracks)
{
  auto &env = ctx.environment ();
  if (env.clipboard () == nullptr || env.project_registry () == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable, "this session has no clipboard");
    }
  auto copy = build_tracks_payload (env, tracks);
  if (!copy.has_value ())
    {
      return ctx.refused (copy.error ().kind, copy.error ().reason);
    }
  auto prepared =
    services::Clipboard::prepare_payload (std::move (copy->payload));
  if (!prepared.has_value ())
    {
      return ctx.refused (
        utils::RefusalKind::OutOfRange,
        "the copied tracks exceed the clipboard size limit");
    }
  try
    {
      env.clipboard ()->set_prepared_payload (std::move (*prepared));
    }
  catch (const std::exception &e)
    {
      z_warning ("Failed to store copied tracks: {}", e.what ());
      return ctx.refused (
        utils::RefusalKind::InvalidState,
        "the tracks could not be copied to the clipboard");
    }
  return ctx.applied (
    nlohmann::json{
      { "tracks", uuid_strings_of (copy->root_ids) }
  });
}

OperationReport
cut_tracks (
  OperationContext                           &ctx,
  std::span<structure::tracks::Track * const> tracks)
{
  auto &env = ctx.environment ();
  if (env.clipboard () == nullptr || env.project_registry () == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable, "this session has no clipboard");
    }
  auto copy = build_tracks_payload (env, tracks);
  if (!copy.has_value ())
    {
      return ctx.refused (copy.error ().kind, copy.error ().reason);
    }
  auto prepared =
    services::Clipboard::prepare_payload (std::move (copy->payload));
  if (!prepared.has_value ())
    {
      return ctx.refused (
        utils::RefusalKind::OutOfRange,
        "the copied tracks exceed the clipboard size limit");
    }

  const auto root_ids = copy->root_ids;
  auto       root_refs =
    root_ids | std::views::transform ([&] (const QUuid &id) {
      return structure::tracks::TrackUuidReference{
        structure::tracks::Track::Uuid (id), env.project_object_registry ()
      };
    })
    | std::ranges::to<std::vector> ();
  auto &collection = env.track_collection ();
  {
    undo::UndoStack::ScopedMacro macro (
      env.undo_stack (),
      QObject::tr ("Cut %1 Tracks").arg (static_cast<int> (root_refs.size ())));
    if (
      !ctx.push_command (
        std::make_unique<commands::DeleteTracksCommand> (
          collection, env.track_routing (), std::move (root_refs))))
      {
        // the dispatcher reports the refused push as an error; the
        // clipboard stays unchanged
        return ctx.applied ();
      }
    for (const auto &id : root_ids)
      {
        ctx.note_affected (uuid_to_string (id), "track");
      }
  }
  try
    {
      env.clipboard ()->set_prepared_payload (std::move (*prepared));
    }
  catch (const std::exception &e)
    {
      z_error ("Failed to store cut tracks on the clipboard: {}", e.what ());
      return ctx.error (
        "the tracks were removed, but updating the clipboard failed");
    }
  return ctx.applied (
    nlohmann::json{
      { "tracks", uuid_strings_of (root_ids) }
  });
}

OperationReport
paste_tracks (OperationContext &ctx, std::optional<int> target_position)
{
  auto &env = ctx.environment ();
  if (env.clipboard () == nullptr || env.project_registry () == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable, "this session has no clipboard");
    }
  const auto  &clipboard_payload = env.clipboard ()->payload ();
  const auto * source =
    clipboard_payload.has_value () ? &*clipboard_payload : nullptr;
  if (const auto refusal = clipboard_payload_refusal (ctx, source))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  const auto track_count =
    static_cast<int> (env.track_collection ().track_count ());
  if (target_position.has_value () && *target_position > track_count)
    {
      return ctx.refused (
        utils::RefusalKind::OutOfRange,
        fmt::format (
          "target_position must be at most {}, the number of tracks",
          track_count));
    }

  auto imported = import_track_payload (ctx, *source);
  if (!imported.has_value ())
    {
      return ctx.refused (imported.error ().kind, imported.error ().reason);
    }
  auto imported_tracks = std::move (*imported);
  if (const auto refusal = validate_imported_tracks (ctx, *imported_tracks))
    {
      return refuse_track_import (ctx, *imported_tracks, *refusal);
    }

  auto work = plugins::wait_for_plugin_instantiations_async (
    env.project_object_registry (), imported_tracks->plugin_ids, env.jobs (),
    kTrackInstantiationWait);
  const auto label =
    QObject::tr ("Paste %1 Tracks")
      .arg (static_cast<int> (imported_tracks->roots.size ()));
  auto result = track_placement_result (*imported_tracks);
  operations::OperationCompletion complete =
    [imported_tracks, target_position, label] (OperationContext &completion_ctx)
    -> OperationReport {
    return attach_imported_tracks (
      completion_ctx, imported_tracks, target_position, std::nullopt, label);
  };
  return ctx.job_started (
    std::move (work), std::move (result), std::move (complete));
}

OperationReport
duplicate_tracks (
  OperationContext                           &ctx,
  std::span<structure::tracks::Track * const> tracks)
{
  auto &env = ctx.environment ();
  if (env.project_registry () == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable, "this session cannot import tracks");
    }
  auto copy = build_tracks_payload (env, tracks);
  if (!copy.has_value ())
    {
      return ctx.refused (copy.error ().kind, copy.error ().reason);
    }

  // Insert right after the last duplicated track still in the collection,
  // including the descendants a folder pulls in; if none of the sources
  // is in the collection anymore, append. A track nested under a copied
  // folder comes along with it; the duplicate keeps the copied roots'
  // folder when they all share one, and otherwise lands by its position,
  // like a drag of the same selection
  const auto &collection = env.track_collection ();
  const auto  payload_ids =
    copy->root_ids | std::views::transform ([] (const QUuid &id) {
      return structure::tracks::Track::Uuid (id);
    })
    | std::ranges::to<std::unordered_set> ();
  int                                           insert_position = -1;
  bool                                          have_shared_parent = false;
  bool                                          parents_differ = false;
  std::optional<structure::tracks::Track::Uuid> shared_parent;
  for (const auto &root_id : copy->root_ids)
    {
      const auto root_uuid = structure::tracks::Track::Uuid (root_id);
      if (!collection.contains (root_uuid))
        {
          continue;
        }
      insert_position =
        (std::max) (insert_position,
                    static_cast<int> (collection.get_track_index (root_uuid)) + 1);
      const auto parent = collection.get_folder_parent (root_uuid);
      if (parent.has_value () && payload_ids.contains (parent.value ()))
        {
          continue;
        }
      if (!have_shared_parent)
        {
          shared_parent = parent;
          have_shared_parent = true;
        }
      else if (shared_parent != parent)
        {
          parents_differ = true;
        }
    }
  const std::optional<structure::tracks::Track::Uuid> duplicate_target_folder =
    have_shared_parent && !parents_differ ? shared_parent : std::nullopt;

  auto imported = import_track_payload (ctx, copy->payload);
  if (!imported.has_value ())
    {
      return ctx.refused (imported.error ().kind, imported.error ().reason);
    }
  auto imported_tracks = std::move (*imported);
  if (const auto refusal = validate_imported_tracks (ctx, *imported_tracks))
    {
      return refuse_track_import (ctx, *imported_tracks, *refusal);
    }

  auto work = plugins::wait_for_plugin_instantiations_async (
    env.project_object_registry (), imported_tracks->plugin_ids, env.jobs (),
    kTrackInstantiationWait);
  const auto label =
    QObject::tr ("Duplicate %1 Tracks")
      .arg (static_cast<int> (imported_tracks->roots.size ()));
  const std::optional<int> target_position =
    insert_position >= 0 ? std::optional<int> (insert_position) : std::nullopt;
  auto result = track_placement_result (*imported_tracks);
  operations::OperationCompletion complete =
    [imported_tracks, target_position, duplicate_target_folder,
     label] (OperationContext &completion_ctx) -> OperationReport {
    return attach_imported_tracks (
      completion_ctx, imported_tracks, target_position, duplicate_target_folder,
      label);
  };
  return ctx.job_started (
    std::move (work), std::move (result), std::move (complete));
}

} // namespace zrythm::operations::detail

namespace zrythm::operations
{

std::vector<Operation>
make_track_operations ()
{
  return {
    Operation{ track_set_name_operation () },
    Operation{ track_set_color_operation () },
    Operation{ track_unset_color_operation () },
    Operation{ track_set_comment_operation () },
    Operation{ track_set_timebase_operation () },
    Operation{ track_route_operation () },
    Operation{ track_unroute_operation () },
    Operation{ track_move_operation () },
    Operation{ track_remove_operation () },
    Operation{ track_remove_lane_operation () },
    Operation{ track_unsolo_all_operation () },
    Operation{ track_unmute_all_operation () },
    Operation{ track_unlisten_all_operation () },
    Operation{ track_copy_operation () },
    Operation{ track_cut_operation () },
    Operation{ track_paste_operation () },
    Operation{ track_duplicate_operation () },
    Operation{ track_add_send_operation () },
    Operation{ track_remove_send_operation () },
    Operation{ track_set_send_prefader_operation () },
    Operation{ track_set_send_target_track_operation () },
    Operation{ track_set_send_target_port_operation () },
    Operation{ track_clear_send_target_operation () },
    Operation{ track_add_operation () },
    Operation{ track_list_operation () },
    Operation{ track_get_operation () },
  };
}

} // namespace zrythm::operations
