// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <expected>
#include <memory>
#include <ranges>
#include <string>
#include <utility>

#include "commands/arranger_object_owner_ref.h"
#include "commands/remove_arranger_object_command.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_owner_variant.h"
#include "structure/arrangement/marker.h"
#include "structure/tracks/arranger_object_owner_lookup.h"
#include "undo/undo_stack.h"
#include "utils/logger.h"
#include "utils/traits.h"
#include "utils/variant_helpers.h"

#include <QObject>

#include "operations/arranger_object_kinds.h"
#include "operations/arranger_operations.h"
#include <fmt/format.h>

namespace zrythm::operations::detail
{

namespace
{

/** An object to remove and the owner it is removed from. */
struct RemovalTarget
{
  structure::arrangement::ArrangerObjectPtrVariant      object;
  structure::arrangement::ArrangerObjectOwnerPtrVariant owner;
};

/**
 * The reason an object that is_arranger_object_deletable() refuses
 * cannot be removed.
 */
std::string
undeletable_reason_of (const structure::arrangement::ArrangerObject &object)
{
  using structure::arrangement::Marker;
  if (
    const auto * marker = qobject_cast<const Marker *> (&object);
    marker != nullptr)
    {
      const bool is_start = marker->markerType () == Marker::MarkerType::Start;
      return fmt::format (
        "the {} marker of the song cannot be removed",
        is_start ? "start" : "end");
    }
  return fmt::format ("the {} cannot be removed", kind_of (object.type ()));
}

/** The owner of @p object, or no value with the reason when @p object
 * cannot be removed. */
std::expected<RemovalTarget, Refusal>
removal_target_of (
  const structure::tracks::TrackCollection   &tracks,
  const structure::tracks::SingletonTracks   &singleton_tracks,
  structure::arrangement::TempoObjectManager &tempo_object_manager,
  structure::arrangement::ArrangerObject *    object)
{
  auto object_var = utils::convert_to_variant_qobj<
    structure::arrangement::ArrangerObjectPtrVariant> (object);
  const bool deletable = std::visit (
    [] (const auto * candidate) {
      return structure::arrangement::is_arranger_object_deletable (*candidate);
    },
    object_var);
  if (!deletable)
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::Unsupported, undeletable_reason_of (*object) });
    }
  const auto owner = structure::tracks::find_arranger_object_owner (
    tracks, singleton_tracks, tempo_object_manager, object_var);
  const bool owned = std::visit (
    [] (const auto * candidate) { return candidate != nullptr; }, owner);
  if (!owned)
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::InvalidState,
          fmt::format (
            "the {} with UUID {} has no owner", kind_of (object->type ()),
            uuid_to_string (*object)) });
    }
  return RemovalTarget{ .object = std::move (object_var), .owner = owner };
}

} // namespace

OperationReport
remove_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects)
{
  auto &env = ctx.environment ();
  auto &registry = env.project_object_registry ();

  // The same object named twice resolves to the same pointer twice
  auto sorted = objects | std::ranges::to<std::vector> ();
  std::ranges::sort (sorted, std::less{});
  if (std::ranges::adjacent_find (sorted) != sorted.end ())
    {
      return ctx.refused (
        utils::RefusalKind::InvalidParameter, "objects names an object twice");
    }

  std::vector<RemovalTarget> targets;
  targets.reserve (objects.size ());
  for (auto * object : objects)
    {
      auto target = removal_target_of (
        env.track_collection (), env.singleton_tracks (),
        env.tempo_object_manager (), object);
      if (!target.has_value ())
        {
          return ctx.refused (target.error ().kind, target.error ().reason);
        }
      targets.push_back (std::move (*target));
    }

  // Every command is built before the first one is pushed: a command
  // that throws refuses the call, and the history stays unchanged
  std::vector<std::unique_ptr<commands::Command>> removals;
  removals.reserve (targets.size ());
  try
    {
      for (const auto &target : targets)
        {
          std::visit (
            [&] (auto * object) {
              using ObjectT = utils::base_type<decltype (object)>;
              removals.push_back (
                std::make_unique<commands::RemoveArrangerObjectCommand<ObjectT>> (
                  commands::to_owner_ref (target.owner, registry),
                  structure::arrangement::ArrangerObjectUuidReference (
                    object->get_uuid (), registry)));
            },
            target.object);
        }
    }
  catch (const std::exception &e)
    {
      z_error ("Failed to build the removal commands: {}", e.what ());
      return ctx.refused (
        utils::RefusalKind::InvalidState, "the objects could not be removed");
    }

  for (auto * object : objects)
    {
      ctx.note_affected (
        uuid_to_string (*object), std::string (kind_of (object->type ())));
    }

  {
    undo::UndoStack::ScopedMacro macro (
      env.undo_stack (),
      QObject::tr (
        "Delete %n Object(s)", "", static_cast<int> (objects.size ())));
    for (auto &removal : removals)
      {
        ctx.push_command (std::move (removal));
      }
  }
  return ctx.applied ();
}

} // namespace zrythm::operations::detail

namespace zrythm::operations
{

std::vector<Operation>
make_arranger_operations ()
{
  return {
    Operation{ arranger_remove_operation () },
  };
}

} // namespace zrythm::operations
