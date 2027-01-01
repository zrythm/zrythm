// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "commands/move_arranger_objects_command.h"
#include "commands/resize_arranger_objects_command.h"
#include "dsp/tick_types.h"
#include "structure/arrangement/arranger_object_fwd.h"
#include "structure/tracks/automation_track.h"
#include "structure/tracks/track.h"
#include "utils/units.h"

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"

namespace zrythm::operations
{

/** The edge of an arranger object that a resize moves. */
enum class ResizeEdge
{
  Start,
  End
};

namespace detail
{

/**
 * Removes @p objects from their owners under the contract of
 * arranger_remove_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
remove_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects);

/**
 * Moves @p objects by @p delta ticks under the contract of
 * arranger_move_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
move_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  units::precise_tick_t                                     delta);

/**
 * Resizes @p objects under the contract of arranger_resize_operation()
 * and returns the report of the call.
 */
[[nodiscard]] OperationReport
resize_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  ResizeEdge                                                edge,
  units::precise_tick_t                                     ticks);

/**
 * Returns whether @p object can be split at timeline tick @p cut_pos.
 *
 * A clip can be split when @p cut_pos falls strictly inside its
 * timeline span and leaves each half at least 1 tick long. A MIDI note
 * or a chord object inside a clip is cut at the content position its
 * clip plays at @p cut_pos. It can be split when @p cut_pos falls
 * strictly inside the timeline span of its clip and that content
 * position falls strictly inside the object; each half of a MIDI note
 * must also be at least 1 content tick long. The span of a chord object
 * runs from its position until the next chord or the end of the content
 * the clip plays.
 */
[[nodiscard]] bool
can_split_at (
  const structure::arrangement::ArrangerObject &object,
  dsp::TimelineTick                             cut_pos);

/**
 * Splits @p objects at timeline tick @p cut_pos under the contract of
 * arranger_split_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
split_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  dsp::TimelineTick                                         cut_pos);

/**
 * Splits every clip on the timeline spanning @p cut_pos under the
 * contract of arranger_split_timeline_operation() and returns the
 * report of the call.
 */
[[nodiscard]] OperationReport
split_timeline (OperationContext &ctx, dsp::TimelineTick cut_pos);

/**
 * Splits every splittable child inside @p clip spanning content tick
 * @p cut_pos under the contract of clip_split_contents_operation() and
 * returns the report of the call.
 */
[[nodiscard]] OperationReport
split_clip_contents (
  OperationContext              &ctx,
  SplittableClipParam::ValueType clip,
  dsp::ContentTick               cut_pos);

/**
 * Duplicates @p objects under the contract of
 * arranger_duplicate_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
duplicate_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  std::optional<units::precise_tick_t>                      ticks);

/**
 * Copies @p objects to the session clipboard under the contract of
 * arranger_copy_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
copy_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects);

/**
 * Cuts @p objects to the session clipboard under the contract of
 * arranger_cut_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
cut_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects);

/**
 * Pastes the clipboard's arranger objects onto the timeline at @p position
 * under the contract of arranger_paste_operation() and returns the report of
 * the call.
 */
[[nodiscard]] OperationReport
paste_on_timeline (
  OperationContext                    &ctx,
  dsp::TimelineTick                    position,
  structure::tracks::Track *           target_track,
  structure::tracks::AutomationTrack * target_automation_track);

/**
 * Pastes the clipboard's arranger objects into @p clip at @p position under
 * the contract of clip_paste_contents_operation() and returns the report of
 * the call.
 */
[[nodiscard]] OperationReport
paste_clip_contents (
  OperationContext             &ctx,
  PasteableClipParam::ValueType clip,
  dsp::ContentTick              position);

/**
 * Returns whether every object in @p objects shares one position space:
 * all timeline objects, or all clip-content objects with the same parent
 * object.
 */
[[nodiscard]] bool
share_position_space (
  std::span<structure::arrangement::ArrangerObject * const> objects);

/**
 * Returns why @p object cannot change its length by @p ticks at @p
 * edge, or no value when it can: its kind has no length
 * (InvalidParameter), or it would be shorter than 1 tick, start
 * before the start of the timeline or end past the tick bound
 * (OutOfRange). A positive @p ticks makes the object longer.
 */
[[nodiscard]] std::optional<Refusal>
bounds_resize_refusal_of (
  structure::arrangement::ArrangerObject * object,
  ResizeEdge                               edge,
  units::precise_tick_t                    ticks);

/**
 * @p object as the reasons of refusals name it: its kind and its
 * UUID.
 */
[[nodiscard]] std::string
name_of (const structure::arrangement::ArrangerObject &object);

/**
 * Returns whether @p object starts where its kind must start after it
 * moves by @p delta ticks: a time signature event on a bar. Every
 * other object can start anywhere.
 */
[[nodiscard]] bool
time_signature_lands_on_bar (
  const structure::arrangement::ArrangerObject &object,
  dsp::TimelineTick                             delta);

/**
 * Returns why @p objects cannot be the objects of one call, or no
 * value: the list @p parameter names an object twice
 * (InvalidParameter), or holds an object that no track, no tempo
 * object manager and no clip holds (InvalidState).
 */
[[nodiscard]] std::optional<Refusal>
object_list_refusal (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  std::string_view                                          parameter);

/**
 * Returns whether @p object has an owner in the project: a track, a
 * tempo object manager, a clip, or (for a clip) a clip slot in a scene.
 */
[[nodiscard]] bool
has_project_owner (
  OperationContext                             &ctx,
  const structure::arrangement::ArrangerObject &object);

/**
 * Returns why @p objects cannot be edited in place in one call, or no
 * value: the list @p parameter names an object twice
 * (InvalidParameter), or holds an object that no track, no tempo
 * object manager, no clip and no clip slot holds (InvalidState).
 */
[[nodiscard]] std::optional<Refusal>
project_object_list_refusal (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  std::string_view                                          parameter);

/**
 * Sets the muted state of @p objects under the contract of
 * arranger_mute_operation() and arranger_unmute_operation() and
 * returns the report of the call.
 */
[[nodiscard]] OperationReport
set_objects_muted (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  bool                                                      muted);

/** The amount a call moves arranger objects by. */
struct MoveAmount
{
  /** The number of ticks each object moves by. */
  units::precise_tick_t ticks{};
  /**
   * The number of semitones each MIDI note moves by, or the number
   * the value of each automation point changes by.
   */
  double vertical{};
  /** What @p vertical changes. */
  commands::MoveArrangerObjectsCommand::VerticalChangeType change{
    commands::MoveArrangerObjectsCommand::VerticalChangeType::Pitch
  };
};

/**
 * Applies the move of @p objects by @p amount and returns the applied
 * report. A move by nothing pushes no command. Any other move pushes
 * one "Move Objects" command, which pauses the engine when the list
 * holds a tempo event or a time signature event. The report lists each
 * moved object as an object the call changed.
 *
 * @pre @p objects passes object_list_refusal(), and the positions of
 * its objects after the move lie within their bounds.
 */
[[nodiscard]] OperationReport
apply_move (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  const MoveAmount                                         &amount);

/**
 * Applies a resize of @p objects by @p ticks at @p edge with the
 * resize command of @p type and returns the applied report. A
 * positive @p ticks makes each object longer at either edge. A
 * resize by nothing pushes no command. Any other resize pushes one
 * "Resize Objects" command. The report lists each object as an
 * object the call changed.
 *
 * @pre @p objects passes object_list_refusal(), and each of its
 * objects can take the resize.
 */
[[nodiscard]] OperationReport
apply_resize (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  commands::ResizeType                                      type,
  ResizeEdge                                                edge,
  units::precise_tick_t                                     ticks);

} // namespace detail

/**
 * Removes arranger objects. Edit; takes the objects (at least one,
 * each named once) and removes each from its owner: a clip from its
 * lane, its automation track or its track, a tempo event or a time
 * signature event from the tempo object manager, and an object inside
 * a clip from the clip. One call is one undo step, "Delete N
 * Object(s)". After the removals every affected lane list ends with a
 * single empty lane.
 *
 * Refuses the whole call, and removes nothing, when the list names an
 * object twice (InvalidParameter), names the start marker or the end
 * marker of the song or an audio source object (Unsupported), or names
 * an object that no track, no tempo object manager and no clip holds
 * (InvalidState), for example a clip held by a clip slot. The report
 * lists each removed object as an object the call changed.
 */
inline const auto &
arranger_remove_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "arranger", "remove" },
    "Remove one or more arranger objects",
    std::array<ParamSpec, 1>{
      { { "objects",
          "UUIDs of the arranger objects to remove "
          "(1 to 100000)" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, ArrangerObjectsParam objects) -> OperationReport {
      return detail::remove_objects (ctx, objects.value ());
    });
  return operation;
}

/**
 * Moves arranger objects in time. Edit; takes the objects (at least
 * one, each named once) and a number of ticks, positive or negative (a
 * quarter note is 960 ticks), and moves each object by that number in
 * its own space: a clip, a marker, a scale object, a tempo event or a
 * time signature event on the timeline, and an object inside a clip
 * within that clip. An object inside a clip may start before the
 * start of its clip. One call is one undo step, "Move Objects"; a
 * move merges with the move of the same objects that changes the same
 * property before it when it follows within a second. A move by zero
 * ticks is applied and pushes no command. The report lists each moved
 * object as an object the call changed.
 *
 * Refuses the whole call, and moves nothing, when the list names an
 * object twice (InvalidParameter), names an object that no track, no
 * tempo object manager and no clip holds (InvalidState), or when an
 * object would start before the start of the timeline or end past the
 * tick bound on the timeline, or when a time signature event would not
 * start on a bar (OutOfRange). The start marker and the end marker of
 * the song move like any other marker.
 */
inline const auto &
arranger_move_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "arranger", "move"
  },
    "Move arranger objects in time",
    std::array<ParamSpec, 2>{
      { { "objects", "UUIDs of the arranger objects to move (1 to 100000)" },
        { "ticks",
          "Number of ticks to move each object by, positive or negative; "
          "960 ticks per quarter note" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, ArrangerObjectsParam objects, TickDeltaParam ticks)
      -> OperationReport {
      return detail::move_objects (ctx, objects.value (), ticks.value ());
    });
  return operation;
}

/**
 * Makes clips and MIDI notes longer or shorter at one edge. Edit;
 * takes the objects (at least one, each named once), the edge and a
 * number of ticks; a positive number makes each object longer and a
 * negative number shorter. An object inside a clip changes in the
 * space of its clip, and the loop range of a clip that is not looped
 * follows the clip. One call is one undo step, "Resize Objects", and
 * merges with a resize of the same objects at the same edge that
 * follows within a second. A resize by zero ticks is applied and
 * pushes no command. The report lists each object as an object the
 * call changed.
 *
 * Refuses the whole call, and changes nothing, when the list names an
 * object twice or an object of a kind that has no length
 * (InvalidParameter), an object that no track, no tempo object
 * manager and no clip holds (InvalidState), or when an object would
 * be shorter than 1 tick, start before the timeline or end past the
 * tick bound (OutOfRange).
 */
inline const auto &
arranger_resize_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "arranger", "resize"
  },
    "Make arranger objects longer or shorter",
    std::array<ParamSpec, 3>{
      { { "objects", "UUIDs of the clips or MIDI notes to resize (1 to 100000)" },
        { "edge", "The edge that moves: Start or End" },
        { "ticks",
          "Number of ticks to make each object longer by; a negative "
          "number makes it shorter; 960 ticks per quarter note" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, ArrangerObjectsParam objects,
      EnumParam<ResizeEdge> edge, TickDeltaParam ticks) -> OperationReport {
      return detail::resize_objects (
        ctx, objects.value (), edge.value (), ticks.value ());
    });
  return operation;
}

/**
 * Splits arranger objects at a timeline position. Edit; takes the
 * objects (at least one, each named once) and a timeline position in
 * ticks (a quarter note is 960 ticks). Clips and MIDI notes are
 * shortened to end at the cut position and paired with a clone starting
 * at the cut position; on audio clips each outer fade stays on its half
 * clamped to that half's length and the two cut edges get zero fade.
 * Chord objects get a clone at the cut position without modifying the
 * original. A MIDI note and a chord object are cut at the content
 * position their clip plays at the timeline position. One call is one
 * undo step, "Split N Object(s)". Returns
 * result.splits as an array of { left, right } UUID pairs in input
 * order.
 *
 * Refuses the whole call, and changes nothing, when the list names an
 * object twice, names both a clip and one of its children, or names an
 * object of a kind that cannot be split (InvalidParameter), an object
 * that no track, no tempo object manager and no clip holds
 * (InvalidState), or when an object does not strictly span ticks or a
 * bounded half would be shorter than 1 tick (OutOfRange).
 */
inline const auto &
arranger_split_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "arranger", "split"
  },
    "Split arranger objects at a timeline position",
    std::array<ParamSpec, 2>{
      { { "objects",
          "UUIDs of the clips, MIDI notes or chord objects to split "
          "(1 to 100000)" },
        { "ticks",
          "Timeline position to split at, in ticks; 960 ticks per quarter "
          "note" } } },
    "Returns `splits` as an array of objects with `left` and `right`, "
    "the UUID of the original object and the UUID of its new right "
    "half, in input order.",
    [] (
      OperationContext &ctx, ArrangerObjectsParam objects,
      TimelineTicksParam ticks) -> OperationReport {
      return detail::split_objects (ctx, objects.value (), ticks.value ());
    });
  return operation;
}

/**
 * Splits every clip on the timeline that spans a timeline position.
 * Edit; takes the timeline position in ticks (a quarter note is 960
 * ticks). Splits MIDI, audio, chord and automation clips across all
 * tracks without splitting notes or chords inside clips; skips any clip
 * where a half would be shorter than 1 tick. One call is one undo step,
 * "Split N Object(s)". Returns result.splits as an array of
 * { left, right } UUID pairs. When no clip can be split at ticks,
 * returns applied with an empty result.splits array and pushes no
 * command.
 */
inline const auto &
arranger_split_timeline_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "arranger", "split_timeline" },
    "Split every clip on the timeline at a position",
    std::array<ParamSpec, 1>{
      { { "ticks",
          "Timeline position to split at, in ticks; 960 ticks per quarter "
          "note" } } },
    "Returns `splits` as an array of objects with `left` and `right`, "
    "the UUID of each split original and the UUID of its new right "
    "half; the array is empty when no clip can be split.",
    [] (OperationContext &ctx, TimelineTicksParam ticks) -> OperationReport {
      return detail::split_timeline (ctx, ticks.value ());
    });
  return operation;
}

/**
 * Duplicates arranger objects into their owners. Edit; takes the
 * objects (at least one, each named once) and an optional tick offset
 * (a quarter note is 960 ticks). When ticks is absent, shifts every
 * duplicate by the group's span (or by one bar at the earliest object's
 * timeline position when the span is zero) and requires all objects to
 * share one position space (all timeline objects, or all clip-content
 * objects belonging to the same clip). When ticks is given (including 0
 * for in-place cloning, or any signed tick delta), shifts each duplicate
 * by ticks in its own position space. An object inside a clip may start
 * before the start of its clip. One call is one undo step, "Duplicate N
 * Object(s)". Returns result.duplicates as an array of the new objects'
 * UUIDs in input order.
 *
 * Refuses the whole call, and changes nothing, when the list names an
 * object twice, names both a clip and one of its children, or mixes
 * timeline objects with clip-content objects or clip-content objects
 * from different clips while ticks is absent (InvalidParameter); when an
 * object cannot be duplicated, such as the start or end marker of the
 * song or an audio source object (Unsupported); when an object has no
 * owner (InvalidState); or when a duplicate would start before the start
 * of the timeline, end past the tick bound on the timeline, or place a
 * time signature off a bar boundary (OutOfRange).
 */
inline const auto &
arranger_duplicate_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "arranger", "duplicate"
  },
    "Duplicate arranger objects",
    std::array<ParamSpec, 2>{
      { { "objects", "UUIDs of the arranger objects to duplicate (1 to 100000)" },
        { "ticks",
          "Optional tick offset for the duplicates; 960 ticks per quarter "
          "note. When absent, shifts by the group's span (or one bar when "
          "zero span) and requires all objects to share one position space "
          "(the timeline, or the same clip)" } } },
    "Returns `duplicates` as an array of the new objects' UUIDs in "
    "input order.",
    [] (
      OperationContext &ctx, ArrangerObjectsParam objects,
      OptionalParam<TickDeltaParam> ticks) -> OperationReport {
      return detail::duplicate_objects (ctx, objects.value (), ticks.value ());
    });
  return operation;
}

/**
 * Copies arranger objects to the session clipboard. Control; takes the
 * objects (at least one, each named once) sharing one position space (all
 * timeline objects, or all clip-content objects belonging to the same clip).
 * Records the group's earliest position as the paste anchor and, for lane
 * clips, each clip's source lane index. Pushes no undo step. Returns
 * result.copied with the count of copied objects.
 *
 * Refuses the whole call, and leaves the clipboard unchanged, when this
 * session has no clipboard (Unavailable); when the list names an object
 * twice, names both a clip and one of its children, or spans different
 * position spaces or clips (InvalidParameter); when an object cannot be
 * copied, such as the start or end marker of the song or an audio source
 * object (Unsupported); when an object has no owner or serialization fails
 * (InvalidState); or when the encoded payload exceeds the clipboard size
 * limit (OutOfRange).
 */
inline const auto &
arranger_copy_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, { "arranger", "copy" },
    "Copy arranger objects to the clipboard",
    std::array<ParamSpec, 1>{
      { { "objects", "UUIDs of the arranger objects to copy (1 to 100000)" } } },
    "Returns `copied`, the number of objects copied, as an integer.",
    [] (OperationContext &ctx, ArrangerObjectsParam objects) -> OperationReport {
      return detail::copy_objects (ctx, objects.value ());
    });
  return operation;
}

/**
 * Cuts arranger objects to the session clipboard and removes them from their
 * owners. Edit; takes the objects (at least one, each named once) sharing one
 * position space (all timeline objects, or all clip-content objects belonging
 * to the same clip). One call is one undo step, "Cut N Object(s)". Returns
 * result.cut with the count of cut objects and lists each removed object as
 * affected.
 *
 * Refuses the whole call, leaving both the project and the clipboard
 * unchanged, for the same reasons as arranger_copy_operation() or when an
 * object cannot be removed (Unsupported) or the removal commands cannot be
 * built (InvalidState). If the undo stack refuses a command, the clipboard is
 * left unchanged.
 */
inline const auto &
arranger_cut_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "arranger", "cut" },
    "Cut arranger objects to the clipboard",
    std::array<ParamSpec, 1>{
      { { "objects", "UUIDs of the arranger objects to cut (1 to 100000)" } } },
    "Returns `cut`, the number of objects cut, as an integer.",
    [] (OperationContext &ctx, ArrangerObjectsParam objects) -> OperationReport {
      return detail::cut_objects (ctx, objects.value ());
    });
  return operation;
}

/**
 * Pastes arranger objects from the session clipboard onto the timeline. Edit;
 * takes the timeline position in ticks (a quarter note is 960 ticks) where
 * the copied group's anchor lands, an optional target track for MIDI and
 * audio clips, and an optional target automation track for automation clips.
 * Markers attach to the marker track, scale objects and chord clips to the
 * chord track, and tempo and time signature events to the tempo object
 * manager. Objects incompatible with the destination are skipped and swept;
 * one call is one undo step, "Paste N Object(s)". Returns result.objects as
 * an array of the pasted objects' UUIDs, plus result.warnings (an array of
 * plain warning strings) only when audio content had to be skipped because
 * its audio file is absent from this project.
 *
 * Refuses the whole call, leaving the project unchanged, when this session
 * has no clipboard (Unavailable); when the clipboard is empty, holds another
 * object family, carries duplicate roots or unsupported buckets, has no
 * content resolvable in this project, a target track or automation track is
 * not live in this project, or an owner is not registered in the project
 * registry (InvalidState); when the target automation track has no parameter
 * or none of the clipboard objects can attach to the destination
 * (Unsupported); or when any pasted object would start before timeline tick
 * 0, end past the tick bound, or place a time signature off a bar boundary
 * (OutOfRange).
 */
inline const auto &
arranger_paste_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "arranger", "paste"
  },
    "Paste arranger objects from the clipboard onto the timeline",
    std::array<ParamSpec, 3>{
      { { "ticks",
          "Timeline position where the copied group's earliest object lands, "
          "in ticks; 960 ticks per quarter note" },
        { "track", "Optional UUID of the target track for MIDI or audio clips" },
        { "automation_track",
          "Optional UUID of the target automation track for automation "
          "clips" } } },
    "Returns `objects` as an array of the pasted objects' UUIDs; when "
    "audio content was skipped because its audio file is absent from "
    "the project, the result also holds `warnings` as an array of "
    "warning strings.",
    [] (
      OperationContext &ctx, TimelineTicksParam ticks,
      OptionalParam<TrackParam>           track,
      OptionalParam<AutomationTrackParam> automation_track) -> OperationReport {
      return detail::paste_on_timeline (
        ctx, ticks.value (), track.value ().value_or (nullptr),
        automation_track.value ().value_or (nullptr));
    });
  return operation;
}

/**
 * Mutes arranger objects. Edit; takes the objects (at least one, each
 * named once) and mutes every object that is not already muted. Applies
 * to clips, MIDI notes, chord objects and scale objects, including
 * clips held by clip slots. One call is one undo step, "Mute N
 * Object(s)". When every object is already muted, returns applied
 * without pushing a command. The report lists each object whose muted
 * state changed.
 *
 * Refuses the whole call, and changes nothing, when the list names an
 * object twice or names an object of a kind that cannot be muted
 * (InvalidParameter), or names an object that no track, no tempo
 * object manager, no clip and no clip slot holds (InvalidState).
 */
inline const auto &
arranger_mute_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "arranger", "mute" },
    "Mute one or more arranger objects",
    std::array<ParamSpec, 1>{
      { { "objects", "UUIDs of the arranger objects to mute (1 to 100000)" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, ArrangerObjectsParam objects) -> OperationReport {
      return detail::set_objects_muted (ctx, objects.value (), true);
    });
  return operation;
}

/**
 * Unmutes arranger objects. Edit; takes the objects (at least one, each
 * named once) and unmutes every object that is muted. Applies to clips,
 * MIDI notes, chord objects and scale objects, including clips held by
 * clip slots. One call is one undo step, "Unmute N Object(s)". When
 * every object is already unmuted, returns applied without pushing a
 * command. The report lists each object whose muted state changed.
 *
 * Refuses the whole call, and changes nothing, when the list names an
 * object twice or names an object of a kind that cannot be muted
 * (InvalidParameter), or names an object that no track, no tempo
 * object manager, no clip and no clip slot holds (InvalidState).
 */
inline const auto &
arranger_unmute_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "arranger", "unmute" },
    "Unmute one or more arranger objects",
    std::array<ParamSpec, 1>{
      { { "objects", "UUIDs of the arranger objects to unmute (1 to 100000)" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, ArrangerObjectsParam objects) -> OperationReport {
      return detail::set_objects_muted (ctx, objects.value (), false);
    });
  return operation;
}

/** The operations of the "arranger" group. */
std::vector<Operation>
make_arranger_operations ();

} // namespace zrythm::operations
