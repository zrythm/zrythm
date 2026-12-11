// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <expected>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "commands/arranger_object_owner_ref.h"
#include "commands/move_arranger_objects_command.h"
#include "commands/remove_arranger_object_command.h"
#include "dsp/tempo_map.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_owner_variant.h"
#include "structure/arrangement/marker.h"
#include "structure/tracks/arranger_object_owner_lookup.h"
#include "undo/undo_stack.h"
#include "utils/logger.h"
#include "utils/traits.h"
#include "utils/units.h"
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

/**
 * The InvalidParameter refusal of a list @p parameter that names an
 * object twice, or no value.
 */
std::optional<Refusal>
named_twice_refusal (
  std::span<structure::arrangement::ArrangerObject * const> objects,
  std::string_view                                          parameter)
{
  // The same object named twice resolves to the same pointer twice
  auto sorted = objects | std::ranges::to<std::vector> ();
  std::ranges::sort (sorted, std::less{});
  if (std::ranges::adjacent_find (sorted) == sorted.end ())
    {
      return std::nullopt;
    }
  return Refusal{
    utils::RefusalKind::InvalidParameter,
    fmt::format ("{} names an object twice", parameter)
  };
}

/**
 * The owner of @p object, or no value with the reason when no track,
 * no tempo object manager and no clip holds it.
 */
std::expected<structure::arrangement::ArrangerObjectOwnerPtrVariant, Refusal>
owned_by (
  OperationContext                             &ctx,
  const structure::arrangement::ArrangerObject &object)
{
  auto      &env = ctx.environment ();
  const auto owner = structure::tracks::find_arranger_object_owner (
    env.track_collection (), env.singleton_tracks (),
    env.tempo_object_manager (),
    utils::convert_to_variant_qobj<
      structure::arrangement::ArrangerObjectPtrVariant> (&object));
  const bool owned = std::visit (
    [] (const auto * candidate) { return candidate != nullptr; }, owner);
  if (!owned)
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::InvalidState,
          fmt::format ("the {} has no owner", name_of (object)) });
    }
  return owner;
}

/**
 * The owner of @p object that @p object is removed from, or no value
 * with the reason when @p object cannot be removed.
 */
std::expected<RemovalTarget, Refusal>
removal_target_of (
  OperationContext                        &ctx,
  structure::arrangement::ArrangerObject * object)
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
  auto owner = owned_by (ctx, *object);
  if (!owner.has_value ())
    {
      return std::unexpected (owner.error ());
    }
  return RemovalTarget{
    .object = std::move (object_var), .owner = std::move (*owner)
  };
}

/**
 * The reason @p object cannot move by @p delta ticks, or no value
 * when it can.
 */
std::optional<Refusal>
move_refusal_of (
  const structure::arrangement::ArrangerObject &object,
  units::precise_tick_t                         delta)
{
  const dsp::TimelineTick shift{ delta };
  const auto new_start = structure::arrangement::timeline_ticks (object) + shift;
  if (new_start < dsp::TimelineTick{})
    {
      return Refusal{
        utils::RefusalKind::OutOfRange,
        fmt::format (
          "the start of the {} would be before the start of the timeline",
          name_of (object))
      };
    }
  const auto new_end =
    structure::arrangement::timeline_end_ticks (object) + shift;
  if (
    auto checked = check_end (new_end.asQuantity (), name_of (object));
    !checked.has_value ())
    {
      return checked.error ();
    }
  if (!time_signature_lands_on_bar (object, shift))
    {
      return Refusal{
        utils::RefusalKind::OutOfRange,
        fmt::format ("the {} would not start on a bar", name_of (object))
      };
    }
  return std::nullopt;
}

} // namespace

std::string
name_of (const structure::arrangement::ArrangerObject &object)
{
  return fmt::format (
    "{} with UUID {}", kind_of (object.type ()), uuid_to_string (object));
}

bool
time_signature_lands_on_bar (
  const structure::arrangement::ArrangerObject &object,
  dsp::TimelineTick                             delta)
{
  const auto * time_signature =
    qobject_cast<const structure::arrangement::TimeSignatureObject *> (&object);
  if (time_signature == nullptr)
    {
      return true;
    }
  const auto new_start = structure::arrangement::timeline_ticks (object) + delta;
  const auto &tempo_map = time_signature->get_tempo_map ();
  const auto  musical_pos = tempo_map.tick_to_musical_position (
    au::round_as<int64_t> (units::ticks, new_start.asQuantity ()));
  return musical_pos.beat == 1 && musical_pos.sixteenth == 1
         && musical_pos.tick == 0;
}

std::optional<Refusal>
object_list_refusal (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  std::string_view                                          parameter)
{
  if (auto refusal = named_twice_refusal (objects, parameter))
    {
      return refusal;
    }
  for (const auto * object : objects)
    {
      if (auto owner = owned_by (ctx, *object); !owner.has_value ())
        {
          return owner.error ();
        }
    }
  return std::nullopt;
}

OperationReport
remove_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects)
{
  auto &env = ctx.environment ();
  auto &registry = env.project_object_registry ();

  if (const auto refusal = named_twice_refusal (objects, "objects"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  std::vector<RemovalTarget> targets;
  targets.reserve (objects.size ());
  for (auto * object : objects)
    {
      auto target = removal_target_of (ctx, object);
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

OperationReport
move_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  units::precise_tick_t                                     delta)
{
  if (const auto refusal = object_list_refusal (ctx, objects, "objects"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  for (const auto * object : objects)
    {
      if (auto refusal = move_refusal_of (*object, delta))
        {
          return ctx.refused (refusal->kind, refusal->reason);
        }
    }
  return apply_move (ctx, objects, { .ticks = delta });
}

OperationReport
apply_move (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  const MoveAmount                                         &amount)
{
  if (amount.ticks == units::precise_tick_t{} && amount.vertical == 0.0)
    {
      return ctx.applied ();
    }

  auto &registry = ctx.environment ().project_object_registry ();
  auto  references =
    objects | std::views::transform ([&registry] (const auto * object) {
      return structure::arrangement::ArrangerObjectUuidReference (
        object->get_uuid (), registry);
    })
    | std::ranges::to<std::vector> ();
  ctx.push_command (
    std::make_unique<commands::MoveArrangerObjectsCommand> (
      std::move (references), amount.ticks, amount.vertical, amount.change));
  for (const auto * object : objects)
    {
      ctx.note_affected (
        uuid_to_string (*object), std::string (kind_of (object->type ())));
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
    Operation{ arranger_move_operation () },
  };
}

} // namespace zrythm::operations
