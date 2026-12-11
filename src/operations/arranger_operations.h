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
#include "dsp/tick_types.h"
#include "structure/arrangement/arranger_object_fwd.h"
#include "utils/units.h"

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"

namespace zrythm::operations
{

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
 * marker of the song (Unsupported), or names an object that no track,
 * no tempo object manager and no clip holds (InvalidState), for
 * example a clip held by a clip slot. The report lists each removed
 * object as an object the call changed.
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
    [] (OperationContext &ctx, ArrangerObjectsParam objects, TickDeltaParam ticks)
      -> OperationReport {
      return detail::move_objects (ctx, objects.value (), ticks.value ());
    });
  return operation;
}

/** The operations of the "arranger" group. */
std::vector<Operation>
make_arranger_operations ();

} // namespace zrythm::operations
