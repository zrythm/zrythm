// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <span>
#include <vector>

#include "structure/arrangement/arranger_object_fwd.h"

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

/** The operations of the "arranger" group. */
std::vector<Operation>
make_arranger_operations ();

} // namespace zrythm::operations
