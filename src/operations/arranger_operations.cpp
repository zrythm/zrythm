// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <exception>
#include <expected>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include "commands/add_arranger_object_command.h"
#include "commands/arranger_object_owner_ref.h"
#include "commands/change_uuid_identifiable_object_property_command.h"
#include "commands/move_arranger_objects_command.h"
#include "commands/remove_arranger_object_command.h"
#include "commands/resize_arranger_objects_command.h"
#include "dsp/content_time_warp.h"
#include "dsp/tempo_map.h"
#include "dsp/tick_types.h"
#include "structure/arrangement/arranger_object.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_factory.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/arrangement/arranger_object_owner_variant.h"
#include "structure/arrangement/marker.h"
#include "structure/tracks/arranger_object_owner_lookup.h"
#include "structure/tracks/automation_track.h"
#include "structure/tracks/automation_tracklist.h"
#include "structure/tracks/chord_track.h"
#include "structure/tracks/marker_track.h"
#include "structure/tracks/master_track.h"
#include "structure/tracks/singleton_tracks.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_lane.h"
#include "structure/tracks/track_lane_list.h"
#include "undo/undo_stack.h"
#include "utils/logger.h"
#include "utils/traits.h"
#include "utils/units.h"
#include "utils/variant_helpers.h"

#include <QObject>
#include <QString>

#include "operations/arranger_object_kinds.h"
#include "operations/arranger_operations.h"
#include <au/math.hh>
#include <fmt/format.h>
#include <nlohmann/json.hpp>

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

/** Timeline ticks for a clip; content ticks for a MIDI note or chord object. */
using SplitCutPosition = std::variant<dsp::TimelineTick, dsp::ContentTick>;

/** An object to split, its owner and its cut position in its own domain. */
struct SplitTarget
{
  structure::arrangement::ArrangerObjectPtrVariant      object;
  structure::arrangement::ArrangerObjectOwnerPtrVariant owner;
  SplitCutPosition                                      cut_pos;
};

/** Smallest length of each bounded half produced by a split. */
constexpr dsp::ContentTick kMinSplitHalfLength{
  units::ticks (structure::arrangement::kMinArrangerObjectTicks)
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

/**
 * Returns the content position of the first chord strictly after
 * @p chord in its parent clip, or std::nullopt when there is none.
 */
std::optional<dsp::ContentTick>
next_chord_content_position (const structure::arrangement::ChordObject &chord)
{
  const auto * clip = qobject_cast<const structure::arrangement::ChordClip *> (
    chord.parentObject ());
  if (clip == nullptr)
    {
      return std::nullopt;
    }
  const auto pos = chord.position ()->asTick ();
  for (const auto * other : clip->get_sorted_children_view ())
    {
      const auto other_pos = other->position ()->asTick ();
      if (other_pos > pos)
        {
          return other_pos;
        }
    }
  return std::nullopt;
}

/** Outcome of checking a content-domain split position on a bounded child. */
enum class ContentSplitCheck
{
  Valid,
  OutsideSpan,
  HalfTooShort,
};

/** Checks whether @p note can be split at @p content_at_cut. */
ContentSplitCheck
check_midi_note_split (
  const structure::arrangement::MidiNote &note,
  dsp::ContentTick                        content_at_cut)
{
  const auto orig_pos = note.position ()->asTick ();
  const auto orig_end = orig_pos + note.length ()->asTick ();
  if (!(content_at_cut > orig_pos && content_at_cut < orig_end))
    {
      return ContentSplitCheck::OutsideSpan;
    }
  if (!(content_at_cut - orig_pos >= kMinSplitHalfLength
        && orig_end - content_at_cut >= kMinSplitHalfLength))
    {
      return ContentSplitCheck::HalfTooShort;
    }
  return ContentSplitCheck::Valid;
}

/** Returns whether @p chord spans @p content_at_cut within its clip. */
bool
can_split_chord_at_content (
  const structure::arrangement::ChordObject &chord,
  dsp::ContentTick                           content_at_cut)
{
  const auto next = next_chord_content_position (chord);
  return content_at_cut > chord.position ()->asTick ()
         && (!next.has_value () || content_at_cut < *next);
}

/**
 * Validates splitting @p object at timeline tick @p cut_pos and returns
 * the cut position in the object's domain (timeline ticks for clips,
 * content ticks for MIDI notes and chord objects), or the refusal.
 */
std::expected<SplitCutPosition, Refusal>
split_position_for (
  const structure::arrangement::ArrangerObject &object,
  dsp::TimelineTick                             cut_pos)
{
  const auto object_var = utils::convert_to_variant_qobj<
    structure::arrangement::ArrangerObjectPtrVariant> (&object);
  return std::visit (
    [&] (const auto * candidate) -> std::expected<SplitCutPosition, Refusal> {
      using ObjectT = utils::base_type<decltype (candidate)>;
      if constexpr (structure::arrangement::ClipObject<ObjectT>)
        {
          const auto orig_start =
            structure::arrangement::timeline_ticks (*candidate);
          const auto orig_end =
            structure::arrangement::timeline_end_ticks (*candidate);
          if (!(cut_pos > orig_start && cut_pos < orig_end))
            {
              return std::unexpected (
                Refusal{
                  utils::RefusalKind::OutOfRange,
                  fmt::format (
                    "the {} does not span tick {}", name_of (object),
                    cut_pos.asDouble ()) });
            }
          const auto left_content =
            candidate->contentWarp ()->timelineToContent (cut_pos);
          const auto right_content =
            candidate->length ()->asTick () - left_content;
          if (!(left_content >= kMinSplitHalfLength
                && right_content >= kMinSplitHalfLength))
            {
              return std::unexpected (
                Refusal{
                  utils::RefusalKind::OutOfRange,
                  fmt::format (
                    "splitting the {} at tick {} would leave a half shorter "
                    "than 1 tick",
                    name_of (object), cut_pos.asDouble ()) });
            }
          return SplitCutPosition{ cut_pos };
        }
      else if constexpr (
        std::is_same_v<ObjectT, structure::arrangement::MidiNote>)
        {
          const auto * parent_clip = qobject_cast<
            const structure::arrangement::Clip *> (candidate->parentObject ());
          if (parent_clip == nullptr)
            {
              return std::unexpected (
                Refusal{
                  utils::RefusalKind::InvalidState,
                  fmt::format ("the {} has no owner", name_of (object)) });
            }
          const auto content_at_cut =
            parent_clip->contentWarp ()->timelineToContent (cut_pos);
          const auto check = check_midi_note_split (*candidate, content_at_cut);
          if (check == ContentSplitCheck::OutsideSpan)
            {
              return std::unexpected (
                Refusal{
                  utils::RefusalKind::OutOfRange,
                  fmt::format (
                    "the {} does not span tick {}", name_of (object),
                    cut_pos.asDouble ()) });
            }
          if (check == ContentSplitCheck::HalfTooShort)
            {
              return std::unexpected (
                Refusal{
                  utils::RefusalKind::OutOfRange,
                  fmt::format (
                    "splitting the {} at tick {} would leave a half shorter "
                    "than 1 tick",
                    name_of (object), cut_pos.asDouble ()) });
            }
          return SplitCutPosition{ content_at_cut };
        }
      else if constexpr (
        std::is_same_v<ObjectT, structure::arrangement::ChordObject>)
        {
          const auto * parent_clip =
            qobject_cast<const structure::arrangement::ChordClip *> (
              candidate->parentObject ());
          if (parent_clip == nullptr)
            {
              return std::unexpected (
                Refusal{
                  utils::RefusalKind::InvalidState,
                  fmt::format ("the {} has no owner", name_of (object)) });
            }
          if (
            !(cut_pos > structure::arrangement::timeline_ticks (*parent_clip)
              && cut_pos
                   < structure::arrangement::timeline_end_ticks (*parent_clip)))
            {
              return std::unexpected (
                Refusal{
                  utils::RefusalKind::OutOfRange,
                  fmt::format (
                    "the {} does not span tick {}", name_of (object),
                    cut_pos.asDouble ()) });
            }
          const auto content_at_cut =
            parent_clip->contentWarp ()->timelineToContent (cut_pos);
          if (!can_split_chord_at_content (*candidate, content_at_cut))
            {
              return std::unexpected (
                Refusal{
                  utils::RefusalKind::OutOfRange,
                  fmt::format (
                    "the {} does not span tick {}", name_of (object),
                    cut_pos.asDouble ()) });
            }
          return SplitCutPosition{ content_at_cut };
        }
      else
        {
          return std::unexpected (
            Refusal{
              utils::RefusalKind::InvalidParameter,
              fmt::format ("the {} cannot be split", name_of (object)) });
        }
    },
    object_var);
}

/**
 * Configures a freshly cloned clip as the right half of a split at
 * @p cut_pos.
 */
template <structure::arrangement::ClipObject ObjectT>
void
configure_split_right_clip (
  const ObjectT    &orig,
  ObjectT          &right,
  dsp::TimelineTick cut_pos,
  dsp::TimelineTick orig_timeline_end)
{
  right.position ()->setTicks (cut_pos.asDouble ());
  // Match the original clip's warp configuration before converting the
  // timeline end: cloning a clip that inherits its track's timebase leaves
  // the detached clone in Project mode until it is attached to the lane.
  right.contentWarp ()->copy_configuration_from (*orig.contentWarp ());
  // Set length after position (the warp mapping is relative to it) and
  // before the loop range (bounds-tracking may reset loop positions when
  // length changes).
  structure::arrangement::set_end_from_timeline_ticks (right, orig_timeline_end);
  right.set_loop_range (
    orig.content_position_at_timeline (cut_pos),
    orig.loopStartPosition ()->asTick (), orig.loopEndPosition ()->asTick ());

  if constexpr (structure::arrangement::FadeableObject<ObjectT>)
    {
      // Outer fade-out stays on the right half clamped to its timeline
      // length; the new cut edge at the start gets zero fade-in.
      const auto right_len = (orig_timeline_end - cut_pos).asQuantity ();
      const auto orig_fade_out =
        units::ticks (orig.fadeRange ()->fadeOutLength ()->ticks ());
      right.fadeRange ()->fadeInLength ()->setTicks (0.0);
      right.fadeRange ()->fadeOutLength ()->setTicks (
        min (orig_fade_out, right_len).in (units::ticks));
    }
}

/**
 * Builds and pushes the split commands for @p targets inside a single
 * undo macro and returns the applied report with result.splits.
 */
OperationReport
apply_splits (OperationContext &ctx, std::span<const SplitTarget> targets)
{
  if (targets.empty ())
    {
      return ctx.applied (
        {
          { "splits", nlohmann::json::array () }
      });
    }

  auto &env = ctx.environment ();
  auto &registry = env.project_object_registry ();
  auto &factory = env.arranger_object_factory ();

  // Build every command before opening the macro: a failure leaves the
  // history untouched and drops any unattached clones.
  std::vector<std::unique_ptr<commands::Command>>       split_commands;
  std::vector<structure::arrangement::ArrangerObject *> affected;
  nlohmann::json splits = nlohmann::json::array ();
  split_commands.reserve (targets.size () * 2);
  affected.reserve (targets.size () * 2);

  try
    {
      for (const auto &target : targets)
        {
          std::visit (
            [&] (auto * obj) {
              using ObjectT = utils::base_type<decltype (obj)>;
              if constexpr (structure::arrangement::ClipObject<ObjectT>)
                {
                  const auto cut_pos =
                    std::get<dsp::TimelineTick> (target.cut_pos);
                  const auto orig_start = obj->position ()->asTick ();
                  const auto orig_tl_end =
                    structure::arrangement::timeline_end_ticks (*obj);

                  // Clone and configure the right half before resizing
                  // the original (bounds-tracking may change the
                  // original's loop range).
                  auto   new_obj_ref = factory.clone_new_object_identity (*obj);
                  auto * right = new_obj_ref.template get_object_as<ObjectT> ();
                  configure_split_right_clip (
                    *obj, *right, cut_pos, orig_tl_end);

                  structure::arrangement::ArrangerObjectUuidReference orig_ref (
                    obj->get_uuid (), registry);
                  split_commands.push_back (
                    std::make_unique<commands::ResizeArrangerObjectsCommand> (
                      std::vector{ orig_ref }, commands::ResizeType::Bounds,
                      commands::ResizeDirection::FromEnd,
                      (cut_pos - orig_tl_end).asDouble ()));

                  if constexpr (structure::arrangement::FadeableObject<ObjectT>)
                    {
                      // Outer fade-in stays clamped to the left half's
                      // timeline length; the new cut edge at the end
                      // gets zero fade-out.
                      const auto left_len = (cut_pos - orig_start).asQuantity ();
                      const auto orig_fade_in = units::ticks (
                        obj->fadeRange ()->fadeInLength ()->ticks ());
                      const auto orig_fade_out = units::ticks (
                        obj->fadeRange ()->fadeOutLength ()->ticks ());
                      if (orig_fade_in > left_len)
                        {
                          split_commands.push_back (
                            std::make_unique<
                              commands::
                                ChangeUuidIdentifiableObjectPropertyCommand> (
                              *obj, *obj->fadeRange ()->fadeInLength (),
                              registry, QStringLiteral ("ticks"),
                              left_len.in (units::ticks),
                              commands::Command::EngineRequirement::None));
                        }
                      if (orig_fade_out > units::ticks (0.0))
                        {
                          split_commands.push_back (
                            std::make_unique<
                              commands::
                                ChangeUuidIdentifiableObjectPropertyCommand> (
                              *obj, *obj->fadeRange ()->fadeOutLength (),
                              registry, QStringLiteral ("ticks"), 0.0,
                              commands::Command::EngineRequirement::None));
                        }
                    }

                  split_commands.push_back (
                    std::make_unique<commands::AddArrangerObjectCommand<ObjectT>> (
                      commands::to_owner_ref (target.owner, registry),
                      new_obj_ref));

                  splits.push_back (
                    {
                      { "left",  uuid_to_string (*obj)   },
                      { "right", uuid_to_string (*right) },
                  });
                  affected.push_back (obj);
                  affected.push_back (right);
                }
              else if constexpr (
                std::is_same_v<ObjectT, structure::arrangement::MidiNote>)
                {
                  const auto content_at_cut =
                    std::get<dsp::ContentTick> (target.cut_pos);
                  const auto orig_content_end =
                    obj->position ()->asTick () + obj->length ()->asTick ();

                  auto   new_obj_ref = factory.clone_new_object_identity (*obj);
                  auto * right = new_obj_ref.template get_object_as<ObjectT> ();
                  right->position ()->setTicks (content_at_cut.asDouble ());
                  right->length ()->setTicks (
                    (orig_content_end - content_at_cut).asDouble ());

                  structure::arrangement::ArrangerObjectUuidReference orig_ref (
                    obj->get_uuid (), registry);
                  split_commands.push_back (
                    std::make_unique<commands::ResizeArrangerObjectsCommand> (
                      std::vector{ orig_ref }, commands::ResizeType::Bounds,
                      commands::ResizeDirection::FromEnd,
                      (content_at_cut - orig_content_end).asDouble ()));
                  split_commands.push_back (
                    std::make_unique<commands::AddArrangerObjectCommand<ObjectT>> (
                      commands::to_owner_ref (target.owner, registry),
                      new_obj_ref));

                  splits.push_back (
                    {
                      { "left",  uuid_to_string (*obj)   },
                      { "right", uuid_to_string (*right) },
                  });
                  affected.push_back (obj);
                  affected.push_back (right);
                }
              else if constexpr (
                std::is_same_v<ObjectT, structure::arrangement::ChordObject>)
                {
                  const auto content_at_cut =
                    std::get<dsp::ContentTick> (target.cut_pos);

                  auto   new_obj_ref = factory.clone_new_object_identity (*obj);
                  auto * right = new_obj_ref.template get_object_as<ObjectT> ();
                  right->position ()->setTicks (content_at_cut.asDouble ());

                  split_commands.push_back (
                    std::make_unique<commands::AddArrangerObjectCommand<ObjectT>> (
                      commands::to_owner_ref (target.owner, registry),
                      new_obj_ref));

                  splits.push_back (
                    {
                      { "left",  uuid_to_string (*obj)   },
                      { "right", uuid_to_string (*right) },
                  });
                  affected.push_back (right);
                }
            },
            target.object);
        }
    }
  catch (const std::exception &e)
    {
      z_error ("Failed to build the split commands: {}", e.what ());
      return ctx.refused (
        utils::RefusalKind::InvalidState, "the objects could not be split");
    }

  note_changed (ctx, affected);

  {
    undo::UndoStack::ScopedMacro macro (
      env.undo_stack (),
      QObject::tr ("Split %n Object(s)", "", static_cast<int> (targets.size ())));
    for (auto &command : split_commands)
      {
        ctx.push_command (std::move (command));
      }
  }
  return ctx.applied (
    {
      { "splits", std::move (splits) }
  });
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

bool
can_split_at (
  const structure::arrangement::ArrangerObject &object,
  dsp::TimelineTick                             cut_pos)
{
  return split_position_for (object, cut_pos).has_value ();
}

OperationReport
split_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  dsp::TimelineTick                                         cut_pos)
{
  if (const auto refusal = named_twice_refusal (objects, "objects"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  const std::unordered_set<const structure::arrangement::ArrangerObject *>
    object_set (objects.begin (), objects.end ());
  for (const auto * object : objects)
    {
      if (
        const auto * parent = object->parentObject ();
        parent != nullptr && object_set.contains (parent))
        {
          return ctx.refused (
            utils::RefusalKind::InvalidParameter,
            "objects cannot name both a clip and one of its children");
        }
    }

  std::vector<SplitTarget> targets;
  targets.reserve (objects.size ());
  for (auto * object : objects)
    {
      auto owner = owned_by (ctx, *object);
      if (!owner.has_value ())
        {
          return ctx.refused (owner.error ().kind, owner.error ().reason);
        }
      auto position = split_position_for (*object, cut_pos);
      if (!position.has_value ())
        {
          return ctx.refused (position.error ().kind, position.error ().reason);
        }
      targets.push_back (
        SplitTarget{
          .object = utils::convert_to_variant_qobj<
            structure::arrangement::ArrangerObjectPtrVariant> (object),
          .owner = std::move (*owner),
          .cut_pos = *position });
    }

  return apply_splits (ctx, targets);
}

OperationReport
split_timeline (OperationContext &ctx, dsp::TimelineTick cut_pos)
{
  auto                    &env = ctx.environment ();
  std::vector<SplitTarget> targets;

  const auto collect_from_owner =
    [&]<structure::arrangement::ClipObject ClipT> (
      structure::arrangement::ArrangerObjectOwner<ClipT> * owner) {
      if (owner == nullptr)
        return;
      for (auto * clip : owner->get_sorted_children_view ())
        {
          if (
            auto position = split_position_for (*clip, cut_pos);
            position.has_value ())
            {
              targets.push_back (
                SplitTarget{
                  .object = clip, .owner = owner, .cut_pos = *position });
            }
        }
    };

  std::unordered_set<const structure::tracks::Track *> visited;
  const auto visit_track = [&] (structure::tracks::Track * track) {
    if (track == nullptr || !visited.insert (track).second)
      return;
    if (auto * lanes = track->lanes (); lanes != nullptr)
      {
        for (auto * lane : lanes->lanes_view ())
          {
            collect_from_owner (
              static_cast<structure::arrangement::ArrangerObjectOwner<
                structure::arrangement::MidiClip> *> (lane));
            collect_from_owner (
              static_cast<structure::arrangement::ArrangerObjectOwner<
                structure::arrangement::AudioClip> *> (lane));
          }
      }
    collect_from_owner (
      dynamic_cast<structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::ChordClip> *> (track));
    if (auto * atl = track->automationTracklist (); atl != nullptr)
      {
        for (auto * at : atl->automation_tracks ())
          {
            collect_from_owner (
              static_cast<structure::arrangement::ArrangerObjectOwner<
                structure::arrangement::AutomationClip> *> (at));
          }
      }
  };

  for (const auto &track_ref : env.track_collection ().tracks ())
    {
      visit_track (track_ref.get ());
    }
  visit_track (env.singleton_tracks ().chordTrack ());
  visit_track (env.singleton_tracks ().markerTrack ());
  visit_track (env.singleton_tracks ().masterTrack ());

  return apply_splits (ctx, targets);
}

OperationReport
split_clip_contents (
  OperationContext              &ctx,
  SplittableClipParam::ValueType clip,
  dsp::ContentTick               cut_pos)
{
  std::vector<SplitTarget> targets;
  std::visit (
    [&] (auto * target_clip) {
      using ClipT = std::remove_pointer_t<decltype (target_clip)>;
      if constexpr (std::is_same_v<ClipT, structure::arrangement::MidiClip>)
        {
          auto * owner = static_cast<structure::arrangement::ArrangerObjectOwner<
            structure::arrangement::MidiNote> *> (target_clip);
          for (auto * note : owner->get_sorted_children_view ())
            {
              if (
                check_midi_note_split (*note, cut_pos)
                == ContentSplitCheck::Valid)
                {
                  targets.push_back (
                    SplitTarget{
                      .object = note, .owner = owner, .cut_pos = cut_pos });
                }
            }
        }
      else if constexpr (
        std::is_same_v<ClipT, structure::arrangement::ChordClip>)
        {
          if (!(cut_pos > dsp::ContentTick{}
                && cut_pos < target_clip->length ()->asTick ()))
            return;
          auto * owner = static_cast<structure::arrangement::ArrangerObjectOwner<
            structure::arrangement::ChordObject> *> (target_clip);
          for (auto * chord : owner->get_sorted_children_view ())
            {
              if (can_split_chord_at_content (*chord, cut_pos))
                {
                  targets.push_back (
                    SplitTarget{
                      .object = chord, .owner = owner, .cut_pos = cut_pos });
                }
            }
        }
    },
    clip);

  return apply_splits (ctx, targets);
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
    Operation{ arranger_split_operation () },
    Operation{ arranger_split_timeline_operation () },
  };
}

} // namespace zrythm::operations
