// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "dsp/parameter.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/scenes/scene.h"
#include "structure/tracks/automation_tracklist.h"
#include "utils/utf8_string.h"

#include "operations/track_operations.h"

namespace zrythm::operations::detail
{

namespace
{

/** The UUID of @p object in the string form of reports. */
template <typename T>
std::string
uuid_of (const T &object)
{
  return uuid_to_string (type_safe::get (object.get_uuid ()));
}

/** @p text as a string in the string form of reports. */
std::string
utf8_of (const QString &text)
{
  return utils::Utf8String::from_qstring (text).str ();
}

/**
 * The clips of @p owner, each with its UUID, @p kind, and its start
 * and its length in ticks on the timeline.
 */
template <structure::arrangement::LaneOwnedObject ClipT>
std::vector<nlohmann::json>
clips_of (
  const structure::arrangement::ArrangerObjectOwner<ClipT> &owner,
  std::string_view                                          kind)
{
  const auto describe_clip = [&] (const ClipT * clip) {
    return nlohmann::json{
      { "uuid",         uuid_of (*clip)                                            },
      { "kind",         std::string (kind)                                         },
      { "ticks",        structure::arrangement::timeline_ticks (*clip).asDouble () },
      { "length_ticks", clip->length ()->ticks ()                                  },
    };
  };
  return owner.get_sorted_children_view () | std::views::transform (describe_clip)
         | std::ranges::to<std::vector> ();
}

} // namespace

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
            static_cast<const ArrangerObjectOwner<MidiClip> &> (lane),
            "midi_clip");
          clips.append_range (clips_of (
            static_cast<const ArrangerObjectOwner<AudioClip> &> (lane),
            "audio_clip"));
          return nlohmann::json{
            { "uuid",  uuid_of (lane)         },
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
      { "uuid",       uuid_of (slot)           },
    };
    const auto * clip = slot.clip ();
    described["clip"] =
      clip != nullptr
        ? nlohmann::json (uuid_of (*clip))
        : nlohmann::json (nullptr);
    return described;
  };
  const auto clip_slots =
    scenes.scenes () | std::views::transform (describe_slot)
    | std::ranges::to<std::vector> ();

  const auto describe_automation_track =
    [&] (const structure::tracks::AutomationTrack * automation_track) {
      nlohmann::json described{
        { "uuid", uuid_of (*automation_track) }
      };
      if (
        const auto * parameter = automation_track->parameter ();
        parameter != nullptr)
        {
          described["label"] = utf8_of (parameter->label ());
          described["parameter"] = uuid_of (*parameter);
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

  return nlohmann::json{
    { "track",
     { { "uuid", uuid_of (track) },
        { "name", utf8_of (track.name ()) },
        { "type", track.type () } }                      },
    { "lanes",             std::move (lanes)             },
    { "clip_slots",        std::move (clip_slots)        },
    { "automation_tracks", std::move (automation_tracks) },
  };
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
