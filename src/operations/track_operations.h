// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <expected>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "commands/add_track_command.h"
#include "commands/change_timebase_override_command.h"
#include "commands/change_track_color_command.h"
#include "commands/change_track_comment_command.h"
#include "commands/change_uuid_identifiable_object_property_command.h"
#include "commands/channel_send_commands.h"
#include "commands/rename_track_command.h"
#include "commands/route_channel_send_command.h"
#include "commands/route_track_command.h"
#include "dsp/port_fwd.h"
#include "dsp/timebase.h"
#include "structure/tracks/channel_send_routing.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/track_lane.h"
#include "structure/tracks/track_routing.h"
#include "structure/tracks/tracklist.h"
#include "utils/enum_utils.h"
#include "utils/refusal.h"
#include "utils/utf8_string.h"

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/pagination.h"
#include "operations/param_types.h"
#include <nlohmann/json_fwd.hpp>
#include <type_safe/strong_typedef.hpp>

namespace zrythm::structure::scenes
{
class SceneList;
}

namespace zrythm::operations
{

namespace detail
{
/**
 * Creates an empty track of @p type, with a unique name, and adds it to
 * the project through @p ctx in one undo step. A track that outputs
 * audio is routed to the master track.
 *
 * Returns the track; no value when the stack refused to add the track
 * (the dispatcher then reports the refused push as an error, and the
 * track no longer exists); or the refusal: Unsupported when the type is
 * a singleton, and Unavailable when the session has no master track to
 * route an audio track to.
 */
[[nodiscard]] std::expected<std::optional<structure::tracks::Track *>, Refusal>
add_empty_track (OperationContext &ctx, structure::tracks::Track::Type type);

/**
 * Moves @p tracks to @p target_position, into @p target_folder when
 * given and otherwise into the folder enclosing the position, under the
 * contract of track_move_operation().
 */
[[nodiscard]] OperationReport
move_tracks (
  OperationContext                           &ctx,
  std::span<structure::tracks::Track * const> tracks,
  int                                         target_position,
  std::optional<structure::tracks::Track *>   target_folder);

/**
 * Removes @p tracks and their descendants under the contract of
 * track_remove_operation().
 */
[[nodiscard]] OperationReport
remove_tracks (
  OperationContext                           &ctx,
  std::span<structure::tracks::Track * const> tracks);

/**
 * Deletes @p lane under the contract of track_remove_lane_operation().
 */
[[nodiscard]] OperationReport
remove_track_lane (OperationContext &ctx, structure::tracks::TrackLane &lane);

/** The fader parameter that a bulk reset clears. */
enum class FaderToggle
{
  Solo,
  Mute,
  Listen,
};

/**
 * Clears the fader parameter of @p toggle on every track that has it
 * toggled, in one undo step, under the contract of
 * track_unsolo_all_operation(), track_unmute_all_operation() and
 * track_unlisten_all_operation().
 */
[[nodiscard]] OperationReport
clear_fader_toggle (OperationContext &ctx, FaderToggle toggle);

/**
 * Copies @p tracks to the clipboard under the contract of
 * track_copy_operation().
 */
[[nodiscard]] OperationReport
copy_tracks (
  OperationContext                           &ctx,
  std::span<structure::tracks::Track * const> tracks);

/**
 * Cuts @p tracks to the clipboard under the contract of
 * track_cut_operation().
 */
[[nodiscard]] OperationReport
cut_tracks (
  OperationContext                           &ctx,
  std::span<structure::tracks::Track * const> tracks);

/**
 * Pastes the tracks of the clipboard at @p target_position under the
 * contract of track_paste_operation(); an absent position appends them.
 */
[[nodiscard]] OperationReport
paste_tracks (OperationContext &ctx, std::optional<int> target_position);

/**
 * Duplicates @p tracks under the contract of track_duplicate_operation().
 */
[[nodiscard]] OperationReport
duplicate_tracks (
  OperationContext                           &ctx,
  std::span<structure::tracks::Track * const> tracks);
} // namespace detail

/**
 * Renames a track. Edit; takes the track and the new name (1 to 128
 * bytes).
 */
inline const auto &
track_set_name_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      "track", "set_name"
  },
    "Rename a track",
    std::array<ParamSpec, 2>{
      { { "track", "UUID of the track to rename" },
        { "new_name", "New track name (1 to 128 bytes)" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, TrackParam track, StringParam<1, 128> new_name)
      -> OperationReport {
      if (
        ctx.push_command (
          std::make_unique<commands::RenameTrackCommand> (
            *track.value (), new_name.value ().to_qstring ())))
        {
          ctx.note_affected (track.uuid_string (), "track");
        }
      return ctx.applied ();
    });
  return operation;
}

/**
 * Sets a track's color. Edit; takes the track and the color as a hex
 * string.
 */
inline const auto &
track_set_color_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      "track", "set_color"
  },
    "Set a track's color",
    std::array<ParamSpec, 2>{
      { { "track", "UUID of the track" },
        { "color", "New color as a hex string, e.g. \"#ff5588\"" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, TrackParam track, HexColorParam color)
      -> OperationReport {
      const utils::Color current (track.value ()->color ());
      if (track.value ()->useColor () && current.is_same (color.value ()))
        {
          return ctx.applied ();
        }
      if (
        ctx.push_command (
          std::make_unique<commands::ChangeTrackColorCommand> (
            *track.value (), std::optional{ color.value () })))
        {
          ctx.note_affected (track.uuid_string (), "track");
        }
      return ctx.applied ();
    });
  return operation;
}

/**
 * Resets a track's color to its type-derived default. Edit; takes the
 * track.
 */
inline const auto &
track_unset_color_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "track", "unset_color" },
    "Reset a track's color to its type-derived default",
    std::array<ParamSpec, 1>{ { { "track", "UUID of the track" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, TrackParam track) -> OperationReport {
      if (!track.value ()->useColor ())
        {
          return ctx.applied ();
        }
      if (
        ctx.push_command (
          std::make_unique<commands::ChangeTrackColorCommand> (
            *track.value (), std::nullopt)))
        {
          ctx.note_affected (track.uuid_string (), "track");
        }
      return ctx.applied ();
    });
  return operation;
}

/** Longest comment accepted by track.set_comment, in bytes. */
inline constexpr std::size_t kMaxTrackCommentBytes = 4096;

/**
 * Sets a track's comment. Edit; takes the track and the comment (an
 * empty comment clears it).
 */
inline const auto &
track_set_comment_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      "track", "set_comment"
  },
    "Set a track's comment",
    std::array<ParamSpec, 2>{
      { { "track", "UUID of the track" },
        { "comment",
          "New comment (0 to 4096 bytes); an empty string clears it" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, TrackParam track,
      StringParam<0, kMaxTrackCommentBytes> comment) -> OperationReport {
      if (
        utils::Utf8String::from_qstring (track.value ()->comment ())
        == comment.value ())
        {
          return ctx.applied ();
        }
      if (
        ctx.push_command (
          std::make_unique<commands::ChangeTrackCommentCommand> (
            *track.value (), comment.value ().to_qstring ())))
        {
          ctx.note_affected (track.uuid_string (), "track");
        }
      return ctx.applied ();
    });
  return operation;
}

/**
 * Sets a track's timebase override. Edit; takes the track and the new
 * timebase.
 */
inline const auto &
track_set_timebase_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      "track", "set_timebase"
  },
    "Set a track's timebase override",
    std::array<ParamSpec, 2>{
      { { "track", "UUID of the track" },
        { "timebase", "New timebase override" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, TrackParam track,
      EnumParam<dsp::Timebase> timebase) -> OperationReport {
      auto * provider = track.value ()->timebaseProvider ();
      if (provider->overrideValue () == timebase.value ())
        {
          return ctx.applied ();
        }
      if (
        ctx.push_command (
          std::make_unique<commands::ChangeTimebaseOverrideCommand> (
            *track.value (), *provider,
            ctx.environment ().project_object_registry (), timebase.value ())))
        {
          ctx.note_affected (track.uuid_string (), "track");
        }
      return ctx.applied ();
    });
  return operation;
}

/**
 * Routes a track to another track. Edit; takes the track and the
 * routing target. Refuses a target that would create a routing cycle
 * or that takes a different signal type.
 */
inline const auto &
track_route_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      "track", "route"
  },
    "Route a track to another track",
    std::array<ParamSpec, 2>{
      { { "track", "UUID of the track to route" },
        { "target", "UUID of the routing target" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, TrackParam track, TrackParam target)
      -> OperationReport {
      auto      &routing = ctx.environment ().track_routing ();
      const auto refusal =
        routing.route_refusal_reason (track.value (), target.value ());
      if (refusal.has_value ())
        {
          return ctx.refused (*refusal);
        }
      const auto current_target =
        routing.get_output_track (track.value ()->get_uuid ());
      if (
        current_target.has_value ()
        && current_target->id () == target.value ()->get_uuid ())
        {
          return ctx.applied ();
        }
      if (
        ctx.push_command (
          std::make_unique<commands::RouteTrackCommand> (
            routing, track.value ()->get_uuid (), target.value ()->get_uuid ())))
        {
          ctx.note_affected (track.uuid_string (), "track");
          ctx.note_affected (target.uuid_string (), "track");
        }
      return ctx.applied ();
    });
  return operation;
}

/**
 * Removes a track's route, leaving it unrouted. Edit; takes the
 * track.
 */
inline const auto &
track_unroute_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "track", "unroute" }, "Remove a track's route",
    std::array<ParamSpec, 1>{ { { "track", "UUID of the track to unroute" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, TrackParam track) -> OperationReport {
      auto &routing = ctx.environment ().track_routing ();
      if (!routing.get_output_track (track.value ()->get_uuid ()).has_value ())
        {
          return ctx.applied ();
        }
      if (
        ctx.push_command (
          std::make_unique<commands::RouteTrackCommand> (
            routing, track.value ()->get_uuid (), std::nullopt)))
        {
          ctx.note_affected (track.uuid_string (), "track");
        }
      return ctx.applied ();
    });
  return operation;
}

/**
 * Moves tracks to a new position in the track list. Edit; takes the
 * tracks (at least one, each named once), the position of the first
 * moved track in the current track list (counting from 0, up to the
 * track count), and optionally the folder track the moved tracks become
 * children of. Without a target folder, a position inside an expanded
 * folder makes the moved tracks children of that folder. A foldable
 * track brings its descendants. One call is one undo step, "Move
 * Tracks". Returns the UUIDs of the moved tracks in `tracks`, including
 * descendants.
 *
 * Refuses the whole call, and moves nothing, when the list names a track
 * twice (InvalidParameter), when the position is past the end of the
 * track list (OutOfRange), or when the target folder is not a folder
 * track (Unsupported).
 */
inline const auto &
track_move_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "track", "move"
  },
    "Move tracks to a new position in the track list",
    std::array<ParamSpec, 3>{
      { { "tracks", "UUIDs of the tracks to move (1 to 1000)" },
        { "target_position",
          "Position of the first moved track in the current track list, "
          "counting from 0" },
        { "target_folder",
          "UUID of the folder track the moved tracks become children of; "
          "absent keeps the enclosing folder of the target position" } } },
    "Returns the UUIDs of the moved tracks, including descendants, "
    "under `tracks` as an array of strings.",
    [] (
      OperationContext &ctx, TracksParam tracks, IndexParam target_position,
      OptionalParam<TrackParam> target_folder) -> OperationReport {
      return detail::move_tracks (
        ctx, tracks.value (), target_position.value (), target_folder.value ());
    });
  return operation;
}

/**
 * Removes tracks from the project. Edit; takes the tracks (at least one,
 * each named once). Foldable tracks bring their descendants. Routes and
 * channel sends that target the removed tracks are severed with them
 * and restored on undo. One call is one undo step, "Delete Track" or
 * "Delete Tracks". Returns the UUIDs of the removed tracks in `tracks`,
 * including descendants.
 *
 * Refuses the whole call, and removes nothing, when the list names a
 * track twice (InvalidParameter) or names a singleton track type such as
 * the master or marker track (Unsupported).
 */
inline const auto &
track_remove_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "track", "remove" }, "Remove tracks from the project",
    std::array<ParamSpec, 1>{
      { { "tracks", "UUIDs of the tracks to remove (1 to 1000)" } } },
    "Returns the UUIDs of the removed tracks, including descendants, "
    "under `tracks` as an array of strings.",
    [] (OperationContext &ctx, TracksParam tracks) -> OperationReport {
      return detail::remove_tracks (ctx, tracks.value ());
    });
  return operation;
}

/**
 * Deletes a track lane. Edit; takes the lane. The lane's clips stay owned
 * by the lane, so undo restores the lane with its contents. One call is
 * one undo step, "Delete Lane". Returns the UUID of the lane under
 * `lane` and the UUID of its track under `track`.
 *
 * Refuses with InvalidState when the lane is not attached to a track,
 * when it is the track's last lane, or when removing it would leave no
 * trailing empty lane.
 */
inline const auto &
track_remove_lane_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "track", "remove_lane" }, "Delete a track lane",
    std::array<ParamSpec, 1>{ { { "lane", "UUID of the track lane" } } },
    "Returns the UUID of the deleted lane under `lane` and the UUID "
    "of its track under `track`.",
    [] (OperationContext &ctx, TrackLaneParam lane) -> OperationReport {
      return detail::remove_track_lane (ctx, *lane.value ());
    });
  return operation;
}

/**
 * Unsoloes every soloed track. Edit; takes no arguments. Clears the solo
 * parameter of each track's fader in one undo step, "Unsolo All
 * Tracks". When no track is soloed, applies without pushing a command.
 * Returns the UUIDs of the changed parameters in `parameters`.
 */
inline const auto &
track_unsolo_all_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "track", "unsolo_all" }, "Unsolo all tracks",
    std::array<ParamSpec, 0>{},
    "Returns the UUIDs of the parameters the call changed, under "
    "`parameters` as an array of strings; the array is empty when no "
    "track is soloed.",
    [] (OperationContext &ctx) -> OperationReport {
      return detail::clear_fader_toggle (ctx, detail::FaderToggle::Solo);
    });
  return operation;
}

/**
 * Unmutes every muted track. Edit; takes no arguments. Clears the mute
 * parameter of each track's fader in one undo step, "Unmute All Tracks".
 * When no track is muted, applies without pushing a command. Returns
 * the UUIDs of the changed parameters in `parameters`.
 */
inline const auto &
track_unmute_all_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "track", "unmute_all" }, "Unmute all tracks",
    std::array<ParamSpec, 0>{},
    "Returns the UUIDs of the parameters the call changed, under "
    "`parameters` as an array of strings; the array is empty when no "
    "track is muted.",
    [] (OperationContext &ctx) -> OperationReport {
      return detail::clear_fader_toggle (ctx, detail::FaderToggle::Mute);
    });
  return operation;
}

/**
 * Unlistens to every listened track. Edit; takes no arguments. Clears
 * the listen parameter of each track's fader in one undo step,
 * "Unlisten All Tracks". When no track is listened to, applies without
 * pushing a command. Returns the UUIDs of the changed parameters in
 * `parameters`.
 */
inline const auto &
track_unlisten_all_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "track", "unlisten_all" }, "Unlisten all tracks",
    std::array<ParamSpec, 0>{},
    "Returns the UUIDs of the parameters the call changed, under "
    "`parameters` as an array of strings; the array is empty when no "
    "track is listened to.",
    [] (OperationContext &ctx) -> OperationReport {
      return detail::clear_fader_toggle (ctx, detail::FaderToggle::Listen);
    });
  return operation;
}

/**
 * Copies tracks to the clipboard. Control; takes the tracks (at least
 * one, each named once). A foldable track brings its descendants. The
 * copied tracks keep their in-set folder nesting and output routing as
 * metadata. Pushes no undo step. Returns the UUIDs of the copied tracks
 * in `tracks`, including descendants, in collection order.
 *
 * Refuses the whole call, and leaves the clipboard unchanged, when this
 * session has no clipboard (Unavailable), when the list names a track
 * twice (InvalidParameter), when a track cannot be copied
 * (Unsupported), when serialization fails (InvalidState), or when the
 * encoded payload exceeds the clipboard size limit (OutOfRange).
 */
inline const auto &
track_copy_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, { "track", "copy" }, "Copy tracks to the clipboard",
    std::array<ParamSpec, 1>{
      { { "tracks", "UUIDs of the tracks to copy (1 to 1000)" } } },
    "Returns the UUIDs of the copied tracks, including descendants, "
    "under `tracks` as an array of strings, in collection order.",
    [] (OperationContext &ctx, TracksParam tracks) -> OperationReport {
      return detail::copy_tracks (ctx, tracks.value ());
    });
  return operation;
}

/**
 * Cuts tracks to the clipboard and removes them from the project. Edit;
 * takes the tracks (at least one, each named once). The call copies them
 * as track.copy does and then removes them as track.remove does. One
 * call is one undo step, "Cut N Tracks". Returns the UUIDs of the cut
 * tracks in `tracks`, including descendants.
 *
 * Refuses the whole call, leaving both the project and the clipboard
 * unchanged, for the reasons track.copy refuses, or when the list names
 * a singleton track type (Unsupported). When the undo stack refuses the
 * removal, the report is an error and the clipboard stays unchanged.
 */
inline const auto &
track_cut_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "track", "cut" },
    "Cut tracks to the clipboard and remove them from the project",
    std::array<ParamSpec, 1>{
      { { "tracks", "UUIDs of the tracks to cut (1 to 1000)" } } },
    "Returns the UUIDs of the cut tracks, including descendants, "
    "under `tracks` as an array of strings.",
    [] (OperationContext &ctx, TracksParam tracks) -> OperationReport {
      return detail::cut_tracks (ctx, tracks.value ());
    });
  return operation;
}

/**
 * Pastes the tracks of the clipboard into the track list. Edit; takes
 * optionally the position the first pasted track lands at, counted from
 * 0 in the current track list; without a position the pasted tracks
 * append at the end. Pasted tracks are named uniquely against the
 * collection, their in-set folder nesting and routing are restored, and
 * tracks routed outside the pasted set keep that route in the same
 * project (audio tracks fall back to the master track otherwise, MIDI
 * tracks get no route). One call is one undo step, "Paste N Tracks".
 *
 * When a track of the clipboard carries a plugin that is still
 * instantiating, the report carries the instantiation as a job. The
 * tracks join the collection and the result carries their UUIDs in
 * `tracks` when the job ends; when every plugin instantiated at once,
 * the tracks join the collection during the call and the report carries
 * no job. The result also carries `dropped_audio_objects` and
 * `severed_references`, the counts of clipboard content discarded by
 * the paste, and `cross_project`, whether the clipboard contents came
 * from another project.
 *
 * Refuses the whole call, and pastes nothing, when this session has no
 * clipboard (Unavailable); when the clipboard is empty or holds another
 * kind of content (InvalidState); when the position is past the end of
 * the track list (OutOfRange); or when the clipboard contents cannot be
 * resolved in this project, their folder nesting or routing metadata is
 * invalid, or the clipboard holds no tracks (InvalidState). A plugin on
 * the clipboard tracks that fails to instantiate, or is still
 * instantiating after 30 seconds, fails the edit and the job, and
 * nothing is pasted.
 */
inline const auto &
track_paste_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "track", "paste" },
    "Paste the tracks of the clipboard into the track list",
    std::array<ParamSpec, 1>{
      { { "target_position",
          "Position of the first pasted track in the current track list, "
          "counting from 0; absent appends the tracks to the end" } } },
    "Returns the UUIDs of the pasted tracks under `tracks` as an "
    "array of strings, the counts of discarded audio objects and "
    "severed references under `dropped_audio_objects` and "
    "`severed_references` as integers, and whether the clipboard came "
    "from another project under `cross_project` as a boolean. The "
    "call starts a job that waits for the pasted tracks' plugins to "
    "instantiate; after the job succeeded, the report of the job "
    "holds the same keys with the same values. When every plugin has "
    "already instantiated inside the call, the tracks join the "
    "collection during the call, the report carries no job, and the "
    "result has the same shape.",
    [] (OperationContext &ctx, OptionalParam<IndexParam> target_position)
      -> OperationReport {
      return detail::paste_tracks (ctx, target_position.value ());
    });
  return operation;
}

/**
 * Duplicates tracks inside the track list. Edit; takes the tracks (at
 * least one, each named once). A copy of each track, with its
 * descendants, lanes, clips, automation, plugins, folder nesting and
 * routing, is inserted after the last duplicated track still in the
 * collection, or appended when none is; the copies keep the sources'
 * folder when they all share one, and otherwise land by their position,
 * like a drag of the same selection. The clipboard stays as it is. The
 * tracks join the collection and the report carries their UUIDs in
 * `tracks` as track.paste describes; one call is one undo step,
 * "Duplicate N Tracks". The result carries the same counts as
 * track.paste.
 *
 * Refuses the whole call, and duplicates nothing, when this session
 * cannot import tracks (Unavailable); when the list names a track twice
 * (InvalidParameter) or a track that cannot be copied (Unsupported); or
 * when the contents cannot be resolved in this project (InvalidState).
 * A copy whose plugin fails to instantiate, or is still instantiating
 * after 30 seconds, fails the edit and the job, and nothing is
 * duplicated.
 */
inline const auto &
track_duplicate_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "track", "duplicate" }, "Duplicate tracks",
    std::array<ParamSpec, 1>{
      { { "tracks", "UUIDs of the tracks to duplicate (1 to 1000)" } } },
    "Returns the UUIDs of the duplicated tracks under `tracks` as an "
    "array of strings, the counts of discarded audio objects and "
    "severed references under `dropped_audio_objects` and "
    "`severed_references` as integers, and whether the source came "
    "from another project under `cross_project` as a boolean. The "
    "call starts a job that waits for the duplicated tracks' plugins "
    "to instantiate; after the job succeeded, the report of the job "
    "holds the same keys with the same values. When every plugin has "
    "already instantiated inside the call, the tracks join the "
    "collection during the call, the report carries no job, and the "
    "result has the same shape.",
    [] (OperationContext &ctx, TracksParam tracks) -> OperationReport {
      return detail::duplicate_tracks (ctx, tracks.value ());
    });
  return operation;
}

/**
 * Returns the send group of the track's channel when the send belongs
 * to it, or the refusal reason otherwise.
 */
inline std::expected<structure::tracks::ChannelSendGroup *, utils::RefusalReason>
send_group_owning (TrackParam track, SendParam send)
{
  if (track.value ()->channel () == nullptr)
    {
      return std::unexpected (
        utils::RefusalReason{
          utils::RefusalKind::Unsupported,
          utils::Utf8String::from_utf8_encoded_string (
            "this track has no channel") });
    }
  auto       &group = *track.value ()->channel ()->sends ();
  const auto &sends = group.get_sends ();
  const auto  owned = std::ranges::find (
    sends, send.value ()->get_uuid (),
    &structure::tracks::ChannelSendUuidReference::id);
  if (owned == sends.end ())
    {
      return std::unexpected (
        utils::RefusalReason{
          utils::RefusalKind::InvalidState,
          utils::Utf8String::from_utf8_encoded_string (
            "the send does not belong to this track") });
    }
  return &group;
}

/**
 * Appends a send to a track's channel. Edit; takes the track and
 * whether the send taps before the fader. Returns the new send's
 * UUID.
 */
inline const auto &
track_add_send_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      "track", "add_send"
  },
    "Add a send to a track's channel",
    std::array<ParamSpec, 2>{
      { { "track", "UUID of the track" },
        { "is_prefader", "Whether the send taps before the fader" } } },
    "Returns the UUID of the new send under `send`.",
    [] (OperationContext &ctx, TrackParam track, BoolParam is_prefader)
      -> OperationReport {
      if (track.value ()->channel () == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported,
            "this track has no channel to add a send to");
        }
      auto &group = *track.value ()->channel ()->sends ();
      if (
        !ctx.push_command (
          std::make_unique<commands::AddChannelSendCommand> (
            group, is_prefader.value ())))
        {
          // The send was not appended, so there is no UUID to report.
          return ctx.applied ();
        }
      ctx.note_affected (track.uuid_string (), "track");
      const auto send_uuid =
        uuid_to_string (type_safe::get (group.get_sends ().back ().id ()));
      ctx.note_affected (send_uuid, "send");
      return ctx.applied (
        nlohmann::json{
          { "send", send_uuid }
      });
    });
  return operation;
}

/**
 * Removes a send from a track's channel. Edit; takes the track and
 * the send; the send must belong to the track.
 */
inline const auto &
track_remove_send_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      "track", "remove_send"
  },
    "Remove a send from a track's channel",
    std::array<ParamSpec, 2>{
      { { "track", "UUID of the track that owns the send" },
        { "send", "UUID of the send" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, TrackParam track, SendParam send)
      -> OperationReport {
      const auto group = send_group_owning (track, send);
      if (!group.has_value ())
        {
          return ctx.refused (group.error ());
        }
      if (
        ctx.push_command (
          std::make_unique<commands::RemoveChannelSendCommand> (
            *group.value (), send.value ()->get_uuid ())))
        {
          ctx.note_affected (track.uuid_string (), "track");
          ctx.note_affected (send.uuid_string (), "send");
        }
      return ctx.applied ();
    });
  return operation;
}

/**
 * Moves a send's tap point before or after the channel fader. Edit;
 * takes the send and the new tap point.
 */
inline const auto &
track_set_send_prefader_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      "track", "set_send_prefader"
  },
    "Move a send's tap point before or after the channel fader",
    std::array<ParamSpec, 2>{
      { { "send", "UUID of the send" },
        { "is_prefader", "Whether the send taps before the fader" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, SendParam send, BoolParam is_prefader)
      -> OperationReport {
      if (send.value ()->isPrefader () == is_prefader.value ())
        {
          return ctx.applied ();
        }
      if (
        ctx.push_command (
          std::make_unique<commands::ChangeUuidIdentifiableObjectPropertyCommand> (
            *send.value (), send.value ()->registry (),
            QStringLiteral ("isPrefader"), is_prefader.value (),
            commands::Command::EngineRequirement::RebuildGraph)))
        {
          ctx.note_affected (send.uuid_string (), "send");
        }
      return ctx.applied ();
    });
  return operation;
}

/**
 * Points a send at a track's input. Edit; takes the track that owns
 * the send, the send and the target track. Refuses a target that
 * takes a different signal type; pointing at the destination the send
 * already has elides.
 */
inline const auto &
track_set_send_target_track_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      "track", "set_send_target_track"
  },
    "Point a channel send at a track",
    std::array<ParamSpec, 3>{
      { { "track", "UUID of the track that owns the send" },
        { "send", "UUID of the send" },
        { "target_track", "UUID of the destination track" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, TrackParam track, SendParam send,
      TrackParam target_track) -> OperationReport {
      const auto group = send_group_owning (track, send);
      if (!group.has_value ())
        {
          return ctx.refused (group.error ());
        }
      auto      &routing = ctx.environment ().channel_send_routing ();
      const auto refusal = routing.send_to_track_refusal_reason (
        *track.value (), *target_track.value ());
      if (refusal.has_value ())
        {
          return ctx.refused (*refusal);
        }
      const auto dest_port =
        routing.destination_port_for_track (*target_track.value ());
      if (!dest_port.has_value ())
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported,
            "the destination track has no input port to send to");
        }
      const auto current = send.value ()->destination_port ();
      if (current.has_value () && current->id () == dest_port->id ())
        {
          return ctx.applied ();
        }
      const auto wiring_refusal =
        ctx.environment ().send_destination_refusal_reason (
          *send.value (), **dest_port);
      if (wiring_refusal.has_value ())
        {
          return ctx.refused (*wiring_refusal);
        }
      if (
        ctx.push_command (
          std::make_unique<commands::RouteChannelSendCommand> (
            structure::tracks::ChannelSendUuidReference{
              send.value ()->get_uuid (), send.value ()->registry () },
            dest_port->id ())))
        {
          ctx.note_affected (track.uuid_string (), "track");
          ctx.note_affected (send.uuid_string (), "send");
        }
      return ctx.applied ();
    });
  return operation;
}

/**
 * Points a send at a plugin sidechain input. Edit; takes the track
 * that owns the send, the send and the target port. Pointing at the
 * destination the send already has elides.
 */
inline const auto &
track_set_send_target_port_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      "track", "set_send_target_port"
  },
    "Point a channel send at a plugin sidechain input",
    std::array<ParamSpec, 3>{
      { { "track", "UUID of the track that owns the send" },
        { "send", "UUID of the send" },
        { "target_port", "UUID of the destination sidechain port" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, TrackParam track, SendParam send,
      AudioPortParam target_port) -> OperationReport {
      const auto group = send_group_owning (track, send);
      if (!group.has_value ())
        {
          return ctx.refused (group.error ());
        }
      auto      &routing = ctx.environment ().channel_send_routing ();
      const auto refusal = routing.send_to_port_refusal_reason (
        *track.value (), *target_port.value ());
      if (refusal.has_value ())
        {
          return ctx.refused (*refusal);
        }
      const auto current = send.value ()->destination_port ();
      if (
        current.has_value ()
        && current->id () == target_port.value ()->get_uuid ())
        {
          return ctx.applied ();
        }
      const auto wiring_refusal =
        ctx.environment ().send_destination_refusal_reason (
          *send.value (), *target_port.value ());
      if (wiring_refusal.has_value ())
        {
          return ctx.refused (*wiring_refusal);
        }
      if (
        ctx.push_command (
          std::make_unique<commands::RouteChannelSendCommand> (
            structure::tracks::ChannelSendUuidReference{
              send.value ()->get_uuid (), send.value ()->registry () },
            target_port.value ()->get_uuid ())))
        {
          ctx.note_affected (track.uuid_string (), "track");
          ctx.note_affected (send.uuid_string (), "send");
        }
      return ctx.applied ();
    });
  return operation;
}

/**
 * Clears a send's destination. Edit; takes the track that owns the
 * send and the send. Clearing a send with no destination elides.
 */
inline const auto &
track_clear_send_target_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      "track", "clear_send_target"
  },
    "Clear a channel send's destination",
    std::array<ParamSpec, 2>{
      { { "track", "UUID of the track that owns the send" },
        { "send", "UUID of the send" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, TrackParam track, SendParam send)
      -> OperationReport {
      const auto group = send_group_owning (track, send);
      if (!group.has_value ())
        {
          return ctx.refused (group.error ());
        }
      if (!send.value ()->has_destination ())
        {
          return ctx.applied ();
        }
      if (
        ctx.push_command (
          std::make_unique<commands::RouteChannelSendCommand> (
            structure::tracks::ChannelSendUuidReference{
              send.value ()->get_uuid (), send.value ()->registry () },
            std::nullopt)))
        {
          ctx.note_affected (track.uuid_string (), "track");
          ctx.note_affected (send.uuid_string (), "send");
        }
      return ctx.applied ();
    });
  return operation;
}

/**
 * Adds a new empty track. Edit; takes the track type. Returns the new
 * track's UUID and name.
 */
inline const auto &
track_add_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "track", "add" }, "Add a new empty track",
    std::array<ParamSpec, 1>{ { { "type", "Type of track to add" } } },
    "Returns the UUID of the new track under `track` and its name "
    "under `name`.",
    [] (OperationContext &ctx, EnumParam<structure::tracks::Track::Type> type)
      -> OperationReport {
      const auto added = detail::add_empty_track (ctx, type.value ());
      if (!added.has_value ())
        {
          return ctx.refused (added.error ().kind, added.error ().reason);
        }
      if (!added->has_value ())
        {
          // the dispatcher reports the refused push as an error
          return ctx.applied ();
        }
      auto * track = **added;
      return ctx.applied (
        nlohmann::json{
          { "track", uuid_to_string (*track)                            },
          { "name",
           std::string (
              utils::Utf8String::from_qstring (track->name ()).view ()) },
      });
    });
  return operation;
}

/**
 * Lists the project's tracks. Query; takes an optional page limit and
 * an opaque cursor from a previous response's next_cursor. Returns one
 * page of track summaries (UUID, name, type) in position order, with
 * the total track count, the cursor to the next page, and whether the
 * project revision moved since the cursor was minted.
 */
inline const auto &
track_list_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query,
    OperationId{
      "track", "list"
  },
    "List the project's tracks",
    std::array<ParamSpec, 2>{
      { { "limit", "Maximum number of tracks to return" },
        { "cursor",
          "Opaque pagination cursor from a previous response's next_cursor" } } },
    "Returns one page of tracks: `items` is an array of objects with "
    "`uuid`, `name` and `type` as strings, where `type` is the track "
    "type's enumerator name; `total_count` is the total number of "
    "tracks; `next_cursor` is the cursor of the next page or null on "
    "the last page; `revision_changed` is true when a cursor was "
    "supplied and the revision moved since it was made.",
    [] (OperationContext &ctx, LimitParam limit, CursorParam cursor)
      -> OperationReport {
      auto       &collection = ctx.environment ().track_collection ();
      PageBuilder page (
        limit, cursor, ctx.environment ().undo_stack ().revision ());
      const auto &tracks = collection.tracks ();
      for (const auto index : std::views::iota (0uz, tracks.size ()))
        {
          const auto  &track_ref = tracks[index];
          const auto * track = track_ref.get ();
          const auto   uuid = uuid_to_string (type_safe::get (track_ref.id ()));
          page.consider (index, uuid, [&uuid, track] {
            return nlohmann::json{
              { "uuid", uuid                                                },
              { "name",
               std::string (
                  utils::Utf8String::from_qstring (track->name ()).view ()) },
              { "type", track->type ()                                      },
            };
          });
        }
      return ctx.applied (page.finish (collection.track_count ()));
    });
  return operation;
}

namespace detail
{

/**
 * Describes @p track: the track (UUID, name, type), its lanes with
 * their clips, its clip slot in every scene of @p scenes, its
 * automation tracks with their clips, and the objects the track owns
 * itself (owned_objects_of_track()). @p tracks holds @p track; the
 * position of @p track in it is the position of its clip slot in a
 * scene.
 */
[[nodiscard]] nlohmann::json
describe_track (
  const structure::tracks::Track           &track,
  const structure::scenes::SceneList       &scenes,
  const structure::tracks::TrackCollection &tracks);

} // namespace detail

/**
 * Describes a track. Query; takes the track. Returns the track (UUID,
 * name, type, UUID of its folder parent or null), its lanes (UUID, name,
 * and the UUID, kind, name, start and length in ticks of each clip), its
 * clip slot in every scene (name of the scene, UUID of the slot, and the
 * UUID of the clip it holds or null), its automation tracks (UUID,
 * label, UUID of the parameter, and the clips of the automation track),
 * the plugins of each of its groups (instrument, midi_fx, inserts and
 * modulators: UUID and name of each plugin), its fader parameters (mute,
 * solo and listen: UUID of each, or null when the track has no channel)
 * and the objects the track owns itself (objects: the markers of a
 * marker track, the chord clips and the scale objects of a chord
 * track). A track without lanes, clip slots, automation tracks, plugins
 * or objects has empty lists.
 */
inline const auto &
track_get_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query, OperationId{ "track", "get" },
    "Describe a track: its lanes, its clip slots, its automation tracks, its plugins, its fader parameters and the objects it owns",
    std::array<ParamSpec, 1>{ { { "track", "UUID of the track" } } },
    "Returns an object describing the track. `track` holds `uuid`, "
    "`name`, `type` and `folder_parent`; `lanes` is an array of "
    "`uuid`, `name` and `clips`; a clip has `uuid`, `kind`, `name`, "
    "`ticks` and `length_ticks`; `clip_slots` is an array of "
    "`scene_name`, `uuid` and `clip` (a UUID or null); "
    "`automation_tracks` is an array of `uuid` and `clips` and, only "
    "when the automation track has a parameter, `label` and "
    "`parameter`; `plugins` holds arrays of `uuid` and `name` under "
    "`instrument`, `midi_fx`, `inserts` and `modulators`; "
    "`fader_parameters` holds the UUIDs of `mute`, `solo` and "
    "`listen` or is null when the track has no channel or fader; "
    "`objects` holds the described markers, scales and chord clips.",
    [] (OperationContext &ctx, TrackParam track) -> OperationReport {
      return ctx.applied (
        detail::describe_track (
          *track.value (), ctx.environment ().scenes (),
          ctx.environment ().track_collection ()));
    });
  return operation;
}

/** The track.* operations. */
std::vector<Operation>
make_track_operations ();

} // namespace zrythm::operations
