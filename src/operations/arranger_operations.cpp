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
#include "commands/resize_arranger_objects_command.h"
#include "dsp/tempo_map.h"
#include "dsp/tick_types.h"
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

/** References, in the project registry, to @p objects. */
std::vector<structure::arrangement::ArrangerObjectUuidReference>
references_of (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects)
{
  auto &registry = ctx.environment ().project_object_registry ();
  return objects | std::views::transform ([&registry] (const auto * object) {
           return structure::arrangement::ArrangerObjectUuidReference (
             object->get_uuid (), registry);
         })
         | std::ranges::to<std::vector> ();
}

/** Notes each of @p objects as an object the call changed. */
void
note_changed (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects)
{
  for (const auto * object : objects)
    {
      ctx.note_affected (
        uuid_to_string (*object), std::string (kind_of (object->type ())));
    }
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

  note_changed (ctx, objects);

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

std::optional<Refusal>
bounds_resize_refusal_of (
  structure::arrangement::ArrangerObject * object,
  ResizeEdge                               edge,
  units::precise_tick_t                    ticks)
{
  const auto too_short = [&] {
    return Refusal{
      utils::RefusalKind::OutOfRange,
      fmt::format ("the {} would be shorter than 1 tick", name_of (*object))
    };
  };

  return std::visit (
    [&] (const auto * candidate) -> std::optional<Refusal> {
      using ObjectT = utils::base_type<decltype (candidate)>;
      if constexpr (!structure::arrangement::BoundedObject<ObjectT>)
        {
          return Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format ("the {} has no length to resize", name_of (*object))
          };
        }
      else
        {
          const auto old_tl_start =
            structure::arrangement::timeline_ticks (*candidate);
          const auto old_tl_end =
            structure::arrangement::timeline_end_ticks (*candidate);
          if (edge == ResizeEdge::Start)
            {
              const auto new_start = old_tl_start - dsp::TimelineTick{ ticks };
              if (new_start < dsp::TimelineTick{})
                {
                  return Refusal{
                    utils::RefusalKind::OutOfRange,
                    fmt::format (
                      "the start of the {} would be before the start of the "
                      "timeline",
                      name_of (*object))
                  };
                }
              if constexpr (structure::arrangement::ClipObject<ObjectT>)
                {
                  if (new_start >= old_tl_end)
                    {
                      return too_short ();
                    }
                }
            }
          else
            {
              const auto new_end = old_tl_end + dsp::TimelineTick{ ticks };
              if (
                auto checked =
                  check_end (new_end.asQuantity (), name_of (*object));
                !checked.has_value ())
                {
                  return checked.error ();
                }
              if constexpr (structure::arrangement::ClipObject<ObjectT>)
                {
                  if (new_end <= old_tl_start)
                    {
                      return too_short ();
                    }
                }
            }

          // The start moves back, or the end moves on
          const double new_length =
            [&] {
              if constexpr (structure::arrangement::ClipObject<ObjectT>)
                {
                  const bool at_start = edge == ResizeEdge::Start;
                  const auto content_delta =
                    commands::ResizeArrangerObjectsCommand::content_delta_for (
                      *candidate,
                      at_start
                        ? commands::ResizeDirection::FromStart
                        : commands::ResizeDirection::FromEnd,
                      dsp::TimelineTick{ at_start ? -ticks : ticks });
                  return candidate->length ()->ticks ()
                       + (at_start
                            ? -content_delta.asDouble ()
                            : content_delta.asDouble ());
                }
              else
                {
                  return candidate->length ()->ticks () + ticks.in (units::ticks);
                }
            }();
          if (new_length < 1.0)
            {
              return too_short ();
            }
          return std::nullopt;
        }
    },
    utils::convert_to_variant_qobj<
      structure::arrangement::ArrangerObjectPtrVariant> (object));
}

OperationReport
resize_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  ResizeEdge                                                edge,
  units::precise_tick_t                                     ticks)
{
  if (const auto refusal = object_list_refusal (ctx, objects, "objects"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  for (auto * object : objects)
    {
      if (auto refusal = bounds_resize_refusal_of (object, edge, ticks))
        {
          return ctx.refused (refusal->kind, refusal->reason);
        }
    }
  return apply_resize (ctx, objects, commands::ResizeType::Bounds, edge, ticks);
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

  ctx.push_command (
    std::make_unique<commands::MoveArrangerObjectsCommand> (
      references_of (ctx, objects), amount.ticks, amount.vertical,
      amount.change));
  note_changed (ctx, objects);
  return ctx.applied ();
}

OperationReport
apply_resize (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  commands::ResizeType                                      type,
  ResizeEdge                                                edge,
  units::precise_tick_t                                     ticks)
{
  if (ticks == units::precise_tick_t{})
    {
      return ctx.applied ();
    }

  // The command moves the edge by its number of ticks. At the start
  // edge of the bounds that number is negative when the object gets
  // longer; a fade gets longer with a positive number at both edges.
  const bool at_start = edge == ResizeEdge::Start;
  const bool longer_moves_edge_back =
    at_start && type != commands::ResizeType::Fades;
  const double delta =
    longer_moves_edge_back ? -ticks.in (units::ticks) : ticks.in (units::ticks);
  ctx.push_command (
    std::make_unique<commands::ResizeArrangerObjectsCommand> (
      references_of (ctx, objects), type,
      at_start
        ? commands::ResizeDirection::FromStart
        : commands::ResizeDirection::FromEnd,
      delta));
  note_changed (ctx, objects);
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
    Operation{ arranger_resize_operation () },
  };
}

} // namespace zrythm::operations
