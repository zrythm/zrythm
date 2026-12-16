// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <expected>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "commands/add_track_command.h"
#include "commands/route_track_command.h"
#include "dsp/parameter.h"
#include "plugins/plugin_group.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/scenes/scene.h"
#include "structure/tracks/automation_track.h"
#include "structure/tracks/automation_tracklist.h"
#include "undo/undo_stack.h"
#include "utils/enum_utils.h"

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

  return nlohmann::json{
    { "track",
     { { "uuid", uuid_to_string (track) },
        { "name", utf8_of (track.name ()) },
        { "type", track.type () } }                       },
    { "lanes",             std::move (lanes)              },
    { "clip_slots",        std::move (clip_slots)         },
    { "automation_tracks", std::move (automation_tracks)  },
    { "plugins",           std::move (plugins)            },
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
