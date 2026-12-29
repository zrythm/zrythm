// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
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
#include "dsp/position.h"
#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/tick_types.h"
#include "services/clipboard.h"
#include "structure/arrangement/arranger_object.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_factory.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/arrangement/arranger_object_owner_variant.h"
#include "structure/arrangement/marker.h"
#include "structure/project/clipboard_payload.h"
#include "structure/project/project_registry.h"
#include "structure/scenes/clip_slot.h"
#include "structure/scenes/scene.h"
#include "structure/tracks/arranger_object_owner_lookup.h"
#include "structure/tracks/audio_track.h"
#include "structure/tracks/automation_track.h"
#include "structure/tracks/automation_tracklist.h"
#include "structure/tracks/chord_track.h"
#include "structure/tracks/instrument_track.h"
#include "structure/tracks/marker_track.h"
#include "structure/tracks/master_track.h"
#include "structure/tracks/midi_track.h"
#include "structure/tracks/singleton_tracks.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_lane.h"
#include "structure/tracks/track_lane_list.h"
#include "undo/undo_stack.h"
#include "utils/logger.h"
#include "utils/traits.h"
#include "utils/units.h"
#include "utils/utf8_string.h"
#include "utils/uuid_identifiable_object.h"
#include "utils/variant_helpers.h"

#include <QObject>
#include <QString>
#include <QUuid>

#include "operations/arranger_object_kinds.h"
#include "operations/arranger_operations.h"
#include <au/math.hh>
#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <type_safe/strong_typedef.hpp>

namespace zrythm::operations::detail
{

namespace
{

/** An object paired with the owner that holds it. */
struct OwnedObjectTarget
{
  structure::arrangement::ArrangerObjectPtrVariant      object;
  structure::arrangement::ArrangerObjectOwnerPtrVariant owner;
};

/** A built command paired with the object it affects and its push outcome. */
struct PendingObjectCommand
{
  std::unique_ptr<commands::Command> command;
  ObjectRef                          affected;
  bool                               pushed{};
};

/**
 * Pushes @p pending inside @p ctx, running commands that require an engine
 * pause before non-pausing ones so an active pause refusal leaves no
 * non-pausing edit behind. Stops on the first refused push and records
 * affected objects in their original order only for accepted pushes.
 */
void
push_pending_pause_first (
  OperationContext               &ctx,
  std::span<PendingObjectCommand> pending)
{
  bool failed = false;
  for (auto &entry : pending)
    {
      if (
        entry.command->engine_requirement ()
        == commands::Command::EngineRequirement::None)
        {
          continue;
        }
      entry.pushed = ctx.push_command (std::move (entry.command));
      if (!entry.pushed)
        {
          failed = true;
          break;
        }
    }
  if (!failed)
    {
      for (auto &entry : pending)
        {
          if (entry.command == nullptr)
            {
              continue;
            }
          entry.pushed = ctx.push_command (std::move (entry.command));
          if (!entry.pushed)
            {
              break;
            }
        }
    }
  for (auto &entry : pending)
    {
      if (entry.pushed)
        {
          ctx.note_affected (
            std::move (entry.affected.uuid), std::move (entry.affected.kind));
        }
    }
}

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
 * The reason @p object cannot be modified with @p verb: the start or end
 * marker of the song, or its kind.
 */
std::string
unmodifiable_reason_of (
  const structure::arrangement::ArrangerObject &object,
  std::string_view                              verb)
{
  using structure::arrangement::Marker;
  if (
    const auto * marker = qobject_cast<const Marker *> (&object);
    marker != nullptr && marker->markerType () != Marker::MarkerType::Custom)
    {
      const bool is_start = marker->markerType () == Marker::MarkerType::Start;
      return fmt::format (
        "the {} marker of the song cannot be {}", is_start ? "start" : "end",
        verb);
    }
  return fmt::format ("the {} cannot be {}", kind_of (object.type ()), verb);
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
 * The InvalidParameter refusal of a list @p parameter that names both a
 * clip and one of its children, or std::nullopt when the list is valid.
 */
std::optional<Refusal>
parent_and_child_refusal (
  std::span<structure::arrangement::ArrangerObject * const> objects,
  std::string_view                                          parameter)
{
  const std::unordered_set<const structure::arrangement::ArrangerObject *>
    object_set (objects.begin (), objects.end ());
  for (const auto * object : objects)
    {
      if (
        const auto * parent = object->parentObject ();
        parent != nullptr && object_set.contains (parent))
        {
          return Refusal{
            utils::RefusalKind::InvalidParameter,
            fmt::format (
              "{} cannot name both a clip and one of its children", parameter)
          };
        }
    }
  return std::nullopt;
}

/** Position of @p object in its own tick domain (timeline or content). */
units::precise_tick_t
own_position_of (const structure::arrangement::ArrangerObject &object)
{
  const auto obj_var = utils::convert_to_variant_qobj<
    structure::arrangement::ArrangerObjectPtrVariant> (&object);
  return std::visit (
    [] (const auto * candidate) {
      return candidate->position ()->asTick ().asQuantity ();
    },
    obj_var);
}

/**
 * Returns the automatic offset for duplicating @p objects (assumed to
 * share one position space): the span from the earliest start to the
 * latest end, or one bar at the earliest object's timeline position when
 * the span is zero. Returns std::nullopt when @p objects is empty or the
 * computed offset is not positive.
 */
std::optional<units::precise_tick_t>
automatic_duplicate_shift (
  const OperationEnvironment                               &env,
  std::span<structure::arrangement::ArrangerObject * const> objects)
{
  if (objects.empty ())
    {
      return std::nullopt;
    }
  const auto own_end_of =
    [] (const structure::arrangement::ArrangerObject &object) {
      const auto obj_var = utils::convert_to_variant_qobj<
        structure::arrangement::ArrangerObjectPtrVariant> (&object);
      return std::visit (
        [] (const auto * candidate) -> units::precise_tick_t {
          using ObjectT = utils::base_type<decltype (candidate)>;
          if constexpr (structure::arrangement::ClipObject<ObjectT>)
            {
              return structure::arrangement::timeline_end_ticks (*candidate)
                .asQuantity ();
            }
          else if constexpr (structure::arrangement::BoundedObject<ObjectT>)
            {
              return (candidate->position ()->asTick ()
                      + candidate->length ()->asTick ())
                .asQuantity ();
            }
          else
            {
              return candidate->position ()->asTick ().asQuantity ();
            }
        },
        obj_var);
    };

  const auto * earliest_object = objects.front ();
  auto         first_pos = own_position_of (*earliest_object);
  auto         last_end = own_end_of (*earliest_object);
  for (const auto * object : objects | std::views::drop (1))
    {
      const auto pos = own_position_of (*object);
      if (pos < first_pos)
        {
          first_pos = pos;
          earliest_object = object;
        }
      last_end = max (last_end, own_end_of (*object));
    }

  auto shift = last_end - first_pos;
  if (shift <= units::precise_tick_t{})
    {
      const auto first_pos_in_timeline = [&] () -> units::precise_tick_t {
        if (
          const auto * parent_clip =
            qobject_cast<const structure::arrangement::Clip *> (
              earliest_object->parentObject ()))
          {
            return parent_clip->contentWarp ()
              ->contentToTimeline (dsp::ContentTick{ first_pos })
              .asQuantity ();
          }
        return first_pos;
      }();
      // A position before the timeline start takes the first time signature.
      const auto clamped_pos = max (first_pos_in_timeline, units::ticks (0.0));
      shift =
        env.tempo_map ()
          .get_tempo_map ()
          .time_signature_at_tick (
            au::round_as<std::int64_t> (units::ticks, clamped_pos))
          .ticks_per_bar ();
    }

  if (shift <= units::precise_tick_t{})
    {
      return std::nullopt;
    }
  return shift;
}

/**
 * The reason shifting @p object by @p delta ticks in its own position
 * space would violate timeline bounds or bar alignment, with @p subject
 * naming the affected object in the refusal message, or std::nullopt when
 * valid.
 */
std::optional<Refusal>
timeline_shift_refusal_of (
  const structure::arrangement::ArrangerObject &object,
  units::precise_tick_t                         delta,
  std::string_view                              subject)
{
  if (
    const auto * parent_clip = qobject_cast<
      const structure::arrangement::Clip *> (object.parentObject ());
    parent_clip != nullptr)
    {
      const auto * warp = parent_clip->contentWarp ();
      const auto   content_pos =
        qobject_cast<const dsp::ContentPosition *> (object.position ())
          ->asTick ();
      const auto new_content_start = content_pos + dsp::ContentTick{ delta };
      // Compare against timeline tick 0 in content space (contentToTimeline()
      // clamps negative timeline times to 0 in Source mode).
      const auto min_content = warp->timelineToContent (dsp::TimelineTick{});
      if (new_content_start < min_content)
        {
          return Refusal{
            utils::RefusalKind::OutOfRange,
            fmt::format (
              "the start of the {} would be before the start of the timeline",
              subject)
          };
        }
      const auto new_content_end =
        object.length () != nullptr
          ? new_content_start + object.length ()->asTick ()
          : new_content_start;
      const auto new_end = warp->contentToTimeline (new_content_end);
      if (
        auto checked = check_end (new_end.asQuantity (), subject);
        !checked.has_value ())
        {
          return checked.error ();
        }
      return std::nullopt;
    }

  const dsp::TimelineTick shift{ delta };
  const auto new_start = structure::arrangement::timeline_ticks (object) + shift;
  if (new_start < dsp::TimelineTick{})
    {
      return Refusal{
        utils::RefusalKind::OutOfRange,
        fmt::format (
          "the start of the {} would be before the start of the timeline",
          subject)
      };
    }
  const auto new_end =
    structure::arrangement::timeline_end_ticks (object) + shift;
  if (
    auto checked = check_end (new_end.asQuantity (), subject);
    !checked.has_value ())
    {
      return checked.error ();
    }
  if (!time_signature_lands_on_bar (object, shift))
    {
      return Refusal{
        utils::RefusalKind::OutOfRange,
        fmt::format ("the {} would not start on a bar", subject)
      };
    }
  return std::nullopt;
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

/** Returns whether @p clip is held by a clip slot of @p scenes. */
bool
clip_in_scene (
  const structure::arrangement::Clip &clip,
  const structure::scenes::SceneList &scenes)
{
  for (const auto &scene : scenes.scenes ())
    {
      for (const auto &slot_ref : scene->clipSlots ()->clip_slots ())
        {
          if (slot_ref->clip () == &clip)
            {
              return true;
            }
        }
    }
  return false;
}

/**
 * The owner of @p object that @p object is removed from, or no value
 * with the reason when @p object cannot be removed.
 */
std::expected<OwnedObjectTarget, Refusal>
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
          utils::RefusalKind::Unsupported,
          unmodifiable_reason_of (*object, "removed") });
    }
  auto owner = owned_by (ctx, *object);
  if (!owner.has_value ())
    {
      return std::unexpected (owner.error ());
    }
  return OwnedObjectTarget{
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
  return timeline_shift_refusal_of (object, delta, name_of (object));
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
  if (content_at_cut <= orig_pos || content_at_cut >= orig_end)
    {
      return ContentSplitCheck::OutsideSpan;
    }
  if (
    content_at_cut - orig_pos < kMinSplitHalfLength
    || orig_end - content_at_cut < kMinSplitHalfLength)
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
          if (cut_pos <= orig_start || cut_pos >= orig_end)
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
          if (
            left_content < kMinSplitHalfLength
            || right_content < kMinSplitHalfLength)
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
          if (
            cut_pos <= structure::arrangement::timeline_ticks (*parent_clip)
            || cut_pos
                 >= structure::arrangement::timeline_end_ticks (*parent_clip))
            {
              return std::unexpected (
                Refusal{
                  utils::RefusalKind::OutOfRange,
                  fmt::format (
                    "the {} does not span tick {}", name_of (object),
                    cut_pos.asDouble ()) });
            }
          const auto content_at_cut =
            parent_clip->content_position_at_timeline (cut_pos);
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
            cut_pos <= structure::arrangement::timeline_ticks (*parent_clip)
            || cut_pos
                 >= structure::arrangement::timeline_end_ticks (*parent_clip))
            {
              return std::unexpected (
                Refusal{
                  utils::RefusalKind::OutOfRange,
                  fmt::format (
                    "the {} does not span tick {}", name_of (object),
                    cut_pos.asDouble ()) });
            }
          const auto content_at_cut =
            parent_clip->content_position_at_timeline (cut_pos);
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
  struct PendingCommand
  {
    std::unique_ptr<commands::Command> command;
    std::optional<ObjectRef>           affected;
  };
  std::vector<PendingCommand> pending;
  nlohmann::json              splits = nlohmann::json::array ();
  pending.reserve (targets.size () * 2);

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
                  pending.push_back (
                    PendingCommand{
                      .command = std::make_unique<
                        commands::ResizeArrangerObjectsCommand> (
                        std::vector{ orig_ref },
                        commands::ResizeType::Bounds,
                        commands::ResizeDirection::FromEnd,
                        (cut_pos - orig_tl_end).asDouble ()),
                      .affected = ObjectRef{
                                    .uuid = uuid_to_string (*obj),
                                    .kind = std::string (kind_of (obj->type ())) }
                  });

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
                          pending.push_back (
                            PendingCommand{
                              .command = std::make_unique<
                                commands::
                                  ChangeUuidIdentifiableObjectPropertyCommand> (
                                *obj, *obj->fadeRange ()->fadeInLength (),
                                registry, QStringLiteral ("ticks"),
                                left_len.in (units::ticks),
                                commands::Command::EngineRequirement::None),
                              .affected = std::nullopt });
                        }
                      if (orig_fade_out > units::ticks (0.0))
                        {
                          pending.push_back (
                            PendingCommand{
                              .command = std::make_unique<
                                commands::
                                  ChangeUuidIdentifiableObjectPropertyCommand> (
                                *obj, *obj->fadeRange ()->fadeOutLength (),
                                registry, QStringLiteral ("ticks"), 0.0,
                                commands::Command::EngineRequirement::None),
                              .affected = std::nullopt });
                        }
                    }

                  pending.push_back (
                    PendingCommand{
                      .command = std::make_unique<
                        commands::AddArrangerObjectCommand<ObjectT>> (
                        commands::to_owner_ref (target.owner, registry),
                        new_obj_ref),
                      .affected = ObjectRef{
                                            .uuid = uuid_to_string (*right),
                                            .kind = std::string (kind_of (right->type ())) }
                  });

                  splits.push_back (
                    {
                      { "left",  uuid_to_string (*obj)   },
                      { "right", uuid_to_string (*right) },
                  });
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
                  pending.push_back (
                    PendingCommand{
                      .command = std::make_unique<
                        commands::ResizeArrangerObjectsCommand> (
                        std::vector{ orig_ref },
                        commands::ResizeType::Bounds,
                        commands::ResizeDirection::FromEnd,
                        (content_at_cut - orig_content_end).asDouble ()),
                      .affected = ObjectRef{
                                    .uuid = uuid_to_string (*obj),
                                    .kind = std::string (kind_of (obj->type ())) }
                  });
                  pending.push_back (
                    PendingCommand{
                      .command = std::make_unique<
                        commands::AddArrangerObjectCommand<ObjectT>> (
                        commands::to_owner_ref (target.owner, registry),
                        new_obj_ref),
                      .affected = ObjectRef{
                                            .uuid = uuid_to_string (*right),
                                            .kind = std::string (kind_of (right->type ())) }
                  });

                  splits.push_back (
                    {
                      { "left",  uuid_to_string (*obj)   },
                      { "right", uuid_to_string (*right) },
                  });
                }
              else if constexpr (
                std::is_same_v<ObjectT, structure::arrangement::ChordObject>)
                {
                  const auto content_at_cut =
                    std::get<dsp::ContentTick> (target.cut_pos);

                  auto   new_obj_ref = factory.clone_new_object_identity (*obj);
                  auto * right = new_obj_ref.template get_object_as<ObjectT> ();
                  right->position ()->setTicks (content_at_cut.asDouble ());

                  pending.push_back (
                    PendingCommand{
                      .command = std::make_unique<
                        commands::AddArrangerObjectCommand<ObjectT>> (
                        commands::to_owner_ref (target.owner, registry),
                        new_obj_ref),
                      .affected = ObjectRef{
                                            .uuid = uuid_to_string (*right),
                                            .kind = std::string (kind_of (right->type ())) }
                  });

                  splits.push_back (
                    {
                      { "left",  uuid_to_string (*obj)   },
                      { "right", uuid_to_string (*right) },
                  });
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

  {
    undo::UndoStack::ScopedMacro macro (
      env.undo_stack (),
      QObject::tr ("Split %n Object(s)", "", static_cast<int> (targets.size ())));
    for (auto &entry : pending)
      {
        if (!ctx.push_command (std::move (entry.command)))
          {
            break;
          }
        if (entry.affected.has_value ())
          {
            ctx.note_affected (
              std::move (entry.affected->uuid),
              std::move (entry.affected->kind));
          }
      }
  }
  return ctx.applied (
    {
      { "splits", std::move (splits) }
  });
}

/**
 * Builds a clipboard payload for @p targets (assumed non-empty and in one
 * position space), recording the earliest position as the paste anchor and
 * each lane clip's source lane index.
 */
structure::project::ClipboardPayload
build_arranger_clipboard_payload (
  const structure::project::ProjectRegistry &project_registry,
  const QString                             &project_id,
  std::span<const OwnedObjectTarget>         targets)
{
  auto anchor = std::visit (
    [] (const auto * obj) { return own_position_of (*obj); },
    targets.front ().object);
  for (const auto &target : targets | std::views::drop (1))
    {
      anchor = min (
        anchor,
        std::visit (
          [] (const auto * obj) { return own_position_of (*obj); },
          target.object));
    }

  nlohmann::json lane_indices = nlohmann::json::object ();
  for (const auto &target : targets)
    {
      std::visit (
        [&] (auto * owner) {
          if (owner == nullptr)
            return;
          auto * lane = dynamic_cast<structure::tracks::TrackLane *> (owner);
          if (lane == nullptr)
            return;
          const auto * lane_list = lane->owner_list ();
          const auto   lane_idx =
            lane_list != nullptr ? lane_list->indexOfLane (lane) : std::nullopt;
          if (lane_idx.has_value ())
            {
              const auto uuid = std::visit (
                [] (const auto * obj) { return uuid_to_string (*obj); },
                target.object);
              lane_indices[uuid] = *lane_idx;
            }
        },
        target.owner);
    }

  auto metadata = nlohmann::json::object ();
  metadata[structure::project::ClipboardPayload::kAnchorTicksMetadataKey] =
    anchor.in (units::ticks);
  if (!lane_indices.empty ())
    {
      metadata[structure::project::ClipboardPayload::kLaneIndicesMetadataKey] =
        std::move (lane_indices);
    }

  const auto roots =
    targets | std::views::transform ([] (const OwnedObjectTarget &target) {
      return std::visit (
        [] (const auto * obj) { return type_safe::get (obj->get_uuid ()); },
        target.object);
    })
    | std::ranges::to<std::vector> ();

  return structure::project::ClipboardPayload::create (
    project_registry,
    structure::project::ClipboardPayload::Type::ArrangerObjects, roots,
    project_id, std::move (metadata));
}

/**
 * A clipboard payload filtered, identity-regenerated and imported into the
 * project registry, ready to validate and attach.
 */
struct PreparedArrangerPaste
{
  structure::project::ClipboardPayload payload;
  std::unordered_map<structure::arrangement::ArrangerObjectUuid, std::size_t>
                        lane_indices;
  units::precise_tick_t delta{};
  std::vector<QUuid>    imported_ids;
  std::size_t           dropped_audio_clips{};
  std::size_t           dropped_audio_objects{};
};

/**
 * Resolves the destination owner for one imported root, or std::nullopt when
 * the root does not fit the destination.
 */
using PasteOwnerResolver = std::function<std::optional<
  structure::arrangement::ArrangerObjectOwnerPtrVariant> (
  const PreparedArrangerPaste                      &paste,
  const structure::arrangement::ArrangerObjectUuid &root_uuid,
  structure::arrangement::ArrangerObjectPtrVariant  obj_var)>;

/**
 * Returns why placing an imported root shifted by @p delta ticks violates
 * destination bounds or alignment, or std::nullopt when valid.
 */
using PasteBoundsValidator = std::function<std::optional<Refusal> (
  const structure::arrangement::ArrangerObject &object,
  units::precise_tick_t                         delta)>;

/**
 * Validates the session clipboard payload, filters it for the target project,
 * regenerates UUIDs and imports the objects into the project registry.
 */
std::expected<PreparedArrangerPaste, Refusal>
prepare_arranger_paste (
  const OperationEnvironment &env,
  units::precise_tick_t       position)
{
  const auto * clipboard = env.clipboard ();
  auto *       project_registry = env.project_registry ();
  if (clipboard == nullptr || project_registry == nullptr)
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::Unavailable, "this session has no clipboard" });
    }

  const auto &clipboard_payload = clipboard->payload ();
  if (!clipboard_payload.has_value ())
    {
      return std::unexpected (
        Refusal{ utils::RefusalKind::InvalidState, "the clipboard is empty" });
    }
  if (
    clipboard_payload->type ()
    != structure::project::ClipboardPayload::Type::ArrangerObjects)
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::InvalidState,
          "the clipboard does not hold arranger objects" });
    }

  {
    std::unordered_set<structure::arrangement::ArrangerObjectUuid> seen_roots;
    seen_roots.reserve (clipboard_payload->roots ().size ());
    for (const auto &root_id : clipboard_payload->roots ())
      {
        if (
          !seen_roots
             .insert (structure::arrangement::ArrangerObjectUuid (root_id))
             .second)
          {
            z_warning (
              "The clipboard payload lists root {} more than once", root_id);
            return std::unexpected (
              Refusal{
                utils::RefusalKind::InvalidState,
                "the clipboard payload lists an object more than once" });
          }
      }
  }

  // Arranger pastes cannot attach tracks or plugins; refuse payloads that
  // carry any before importing so nothing is left unowned.
  {
    const auto &registry = clipboard_payload->registry_json ();
    for (
      const auto bucket_key :
      { structure::project::ProjectRegistry::kPluginsKey,
        structure::project::ProjectRegistry::kTracksKey })
      {
        const auto bucket_it = registry.find (bucket_key);
        if (bucket_it != registry.end () && !bucket_it->empty ())
          {
            z_warning (
              "The clipboard payload contains {} and cannot be pasted as "
              "arranger objects",
              bucket_key);
            return std::unexpected (
              Refusal{
                utils::RefusalKind::InvalidState,
                "the clipboard payload cannot be pasted as arranger objects" });
          }
      }
  }

  PreparedArrangerPaste prepared;
  try
    {
      auto filtered = clipboard_payload->filtered_for_target (*project_registry);
      if (!filtered.payload.has_value ())
        {
          return std::unexpected (
            Refusal{
              utils::RefusalKind::InvalidState,
              "the clipboard contents cannot be pasted into this project" });
        }
      prepared.dropped_audio_clips =
        clipboard_payload->roots ().size () - filtered.payload->roots ().size ();
      prepared.dropped_audio_objects = filtered.dropped_audio_objects;

      prepared.payload = structure::project::ClipboardPayload::
        with_regenerated_uuids (std::move (*filtered.payload));
      const auto anchor = units::ticks (prepared.payload.metadata ().value (
        structure::project::ClipboardPayload::kAnchorTicksMetadataKey, 0.0));
      prepared.delta = position - anchor;
      if (
        prepared.payload.metadata ().contains (
          structure::project::ClipboardPayload::kLaneIndicesMetadataKey))
        {
          for (
            const auto &[key, value] :
            prepared.payload.metadata ()
              .at (structure::project::ClipboardPayload::kLaneIndicesMetadataKey)
              .items ())
            {
              if (value.is_number_unsigned ())
                {
                  prepared.lane_indices.emplace (
                    structure::arrangement::ArrangerObjectUuid (
                      QUuid::fromString (
                        utils::Utf8String::from_utf8_encoded_string (key)
                          .to_qstring ())),
                    value.get<std::size_t> ());
                }
            }
        }
      prepared.imported_ids = prepared.payload.import_into (*project_registry);
    }
  catch (const std::exception &e)
    {
      z_warning (
        "Failed to prepare the clipboard contents for pasting: {}", e.what ());
      return std::unexpected (
        Refusal{
          utils::RefusalKind::InvalidState,
          "the clipboard contents could not be pasted" });
    }
  return prepared;
}

/**
 * Validates, shifts and attaches @p paste's imported roots through @p
 * resolve_owner and @p validate_bounds inside a single undo macro, sweeping
 * any skipped or unpushed imports from the project registry.
 */
OperationReport
attach_arranger_paste (
  OperationContext            &ctx,
  PreparedArrangerPaste       &paste,
  const PasteOwnerResolver    &resolve_owner,
  const PasteBoundsValidator  &validate_bounds,
  std::span<const std::string> warnings = {})
{
  auto  &env = ctx.environment ();
  auto * project_registry = env.project_registry ();

  struct PasteTarget
  {
    structure::arrangement::ArrangerObjectUuidReference   root_ref;
    structure::arrangement::ArrangerObjectOwnerPtrVariant owner;
  };

  std::vector<PasteTarget> targets;
  std::vector<QUuid>       pasted_root_ids;
  std::optional<Refusal>   refusal;

  for (const auto &root_id : paste.payload.roots ())
    {
      const auto root_uuid =
        structure::arrangement::ArrangerObjectUuid (root_id);
      structure::arrangement::ArrangerObjectUuidReference root_ref{
        root_uuid, *project_registry
      };
      if (root_ref.get () == nullptr)
        {
          z_warning ("Clipboard: imported object {} not found", root_id);
          continue;
        }

      auto obj_var = utils::convert_to_variant_qobj<
        structure::arrangement::ArrangerObjectPtrVariant> (root_ref.get ());
      const auto owner_var = resolve_owner (paste, root_uuid, obj_var);
      if (!owner_var.has_value ())
        {
          continue;
        }

      if (auto bounds_refusal = validate_bounds (*root_ref.get (), paste.delta))
        {
          refusal = std::move (*bounds_refusal);
          break;
        }

      targets.push_back (
        PasteTarget{ .root_ref = std::move (root_ref), .owner = *owner_var });
      pasted_root_ids.push_back (root_id);
    }

  if (refusal.has_value ())
    {
      // Release collected references before sweeping the registry.
      targets.clear ();
      paste.payload.cleanup_failed_import (
        *project_registry, paste.imported_ids);
      return ctx.refused (refusal->kind, refusal->reason);
    }

  if (targets.empty ())
    {
      paste.payload.cleanup_failed_import (
        *project_registry, paste.imported_ids);
      return ctx.refused (
        utils::RefusalKind::Unsupported,
        "none of the clipboard objects can be pasted at this destination");
    }

  for (const auto &target : targets)
    {
      target.root_ref.get ()->position ()->addTicks (
        paste.delta.in (units::ticks));
    }

  // Sweep surplus entries or imports belonging only to skipped roots.
  paste.payload.discard_imports_except (
    *project_registry, paste.imported_ids, pasted_root_ids);

  std::vector<PendingObjectCommand> pending;
  nlohmann::json                    pasted_uuids = nlohmann::json::array ();
  pending.reserve (targets.size ());

  try
    {
      for (const auto &target : targets)
        {
          std::visit (
            [&] (auto * obj) {
              using ObjectT = utils::base_type<decltype (obj)>;
              auto uuid = uuid_to_string (*obj);
              pasted_uuids.push_back (uuid);
              pending.push_back (
                PendingObjectCommand{
                  .command = std::make_unique<
                    commands::AddArrangerObjectCommand<ObjectT>> (
                    commands::to_owner_ref (target.owner, *project_registry),
                    target.root_ref),
                  .affected = ObjectRef{
                                        .uuid = std::move (uuid),
                                        .kind = std::string (kind_of (obj->type ())) }
              });
            },
            utils::convert_to_variant_qobj<
              structure::arrangement::ArrangerObjectPtrVariant> (
              target.root_ref.get ()));
        }
    }
  catch (const std::exception &e)
    {
      z_error ("Failed to build the paste commands: {}", e.what ());
      pending.clear ();
      targets.clear ();
      paste.payload.cleanup_failed_import (
        *project_registry, paste.imported_ids);
      return ctx.refused (
        utils::RefusalKind::InvalidState,
        "the clipboard objects could not be pasted here");
    }

  {
    undo::UndoStack::ScopedMacro macro (
      env.undo_stack (),
      QObject::tr ("Paste %n Object(s)", "", static_cast<int> (targets.size ())));
    push_pending_pause_first (ctx, pending);
  }

  if (ctx.failed_push_count () > 0)
    {
      std::vector<QUuid> pushed_root_ids;
      for (
        const auto &[entry, root_id] :
        std::views::zip (pending, pasted_root_ids))
        {
          if (entry.pushed)
            {
              pushed_root_ids.push_back (root_id);
            }
        }
      pending.clear ();
      targets.clear ();
      paste.payload.discard_imports_except (
        *project_registry, paste.imported_ids, pushed_root_ids);
      return ctx.applied ();
    }

  nlohmann::json result{
    { "objects", std::move (pasted_uuids) }
  };
  if (!warnings.empty ())
    {
      result["warnings"] = warnings;
    }
  return ctx.applied (std::move (result));
}

} // namespace

bool
share_position_space (
  std::span<structure::arrangement::ArrangerObject * const> objects)
{
  bool                                           saw_timeline = false;
  bool                                           saw_editor = false;
  const structure::arrangement::ArrangerObject * editor_parent = nullptr;
  for (const auto * object : objects)
    {
      const auto obj_var = utils::convert_to_variant_qobj<
        structure::arrangement::ArrangerObjectPtrVariant> (object);
      const bool ok = std::visit (
        [&] (const auto * candidate) {
          using ObjectT = utils::base_type<decltype (candidate)>;
          if constexpr (structure::arrangement::TimelineObject<ObjectT>)
            {
              saw_timeline = true;
              return !saw_editor;
            }
          else
            {
              if (saw_timeline)
                {
                  return false;
                }
              if (!saw_editor)
                {
                  saw_editor = true;
                  editor_parent = candidate->parentObject ();
                  return true;
                }
              return candidate->parentObject () == editor_parent;
            }
        },
        obj_var);
      if (!ok)
        {
          return false;
        }
    }
  return true;
}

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

bool
has_project_owner (
  OperationContext                             &ctx,
  const structure::arrangement::ArrangerObject &object)
{
  if (
    const auto * parent_clip = qobject_cast<
      const structure::arrangement::Clip *> (object.parentObject ()))
    {
      return owned_by (ctx, object).has_value ()
             && has_project_owner (ctx, *parent_clip);
    }
  if (owned_by (ctx, object).has_value ())
    {
      return true;
    }
  if (
    const auto * clip =
      qobject_cast<const structure::arrangement::Clip *> (&object))
    {
      return clip_in_scene (*clip, ctx.environment ().scenes ());
    }
  return false;
}

std::optional<Refusal>
project_object_list_refusal (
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
      if (!has_project_owner (ctx, *object))
        {
          return Refusal{
            .kind = utils::RefusalKind::InvalidState,
            .reason = fmt::format ("the {} has no owner", name_of (*object)),
          };
        }
    }
  return std::nullopt;
}

OperationReport
set_objects_muted (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  bool                                                      muted)
{
  if (const auto refusal = project_object_list_refusal (ctx, objects, "objects"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  std::vector<structure::arrangement::ArrangerObject *> changed;
  changed.reserve (objects.size ());
  for (auto * object : objects)
    {
      auto * mute = object->mute ();
      if (mute == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::InvalidParameter,
            fmt::format ("the {} cannot be muted", name_of (*object)));
        }
      if (mute->muted () != muted)
        {
          changed.push_back (object);
        }
    }
  if (changed.empty ())
    {
      return ctx.applied ();
    }

  auto &env = ctx.environment ();
  auto &registry = env.project_object_registry ();
  auto  edits =
    changed
    | std::views::transform (
      [&] (structure::arrangement::ArrangerObject * object) {
        return std::make_unique<
          commands::ChangeUuidIdentifiableObjectPropertyCommand> (
          *object, *object->mute (), registry, QStringLiteral ("muted"), muted,
          commands::Command::EngineRequirement::None);
      })
    | std::ranges::to<std::vector> ();

  undo::UndoStack::ScopedMacro macro (
    env.undo_stack (),
    muted
      ? QObject::tr ("Mute %n Object(s)", "", static_cast<int> (changed.size ()))
      : QObject::tr (
          "Unmute %n Object(s)", "", static_cast<int> (changed.size ())));
  for (auto &&[edit, object] : std::views::zip (edits, changed))
    {
      if (!ctx.push_command (std::move (edit)))
        {
          break;
        }
      ctx.note_affected (
        uuid_to_string (*object), std::string (kind_of (object->type ())));
    }
  return ctx.applied ();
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

  std::vector<OwnedObjectTarget> targets;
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
  std::vector<PendingObjectCommand> pending;
  pending.reserve (targets.size ());
  try
    {
      for (const auto &target : targets)
        {
          std::visit (
            [&] (auto * object) {
              using ObjectT = utils::base_type<decltype (object)>;
              pending.push_back (
                PendingObjectCommand{
                  .command = std::make_unique<
                    commands::RemoveArrangerObjectCommand<ObjectT>> (
                    commands::to_owner_ref (target.owner, registry),
                    structure::arrangement::ArrangerObjectUuidReference (
                      object->get_uuid (), registry)),
                  .affected = ObjectRef{
                                        .uuid = uuid_to_string (*object),
                                        .kind = std::string (kind_of (object->type ())) }
              });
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

  {
    undo::UndoStack::ScopedMacro macro (
      env.undo_stack (),
      QObject::tr (
        "Delete %n Object(s)", "", static_cast<int> (objects.size ())));
    push_pending_pause_first (ctx, pending);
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
  if (const auto refusal = parent_and_child_refusal (objects, "objects"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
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
          // The content the clip plays ends at its loop end or at the
          // end of its first pass, whichever comes first.
          const auto content_end =
            (std::min) (target_clip->loopEndPosition ()->asTick (),
                        target_clip->clipStartPosition ()->asTick ()
                          + target_clip->length ()->asTick ());
          if (cut_pos <= dsp::ContentTick{} || cut_pos >= content_end)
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
duplicate_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects,
  std::optional<units::precise_tick_t>                      ticks)
{
  if (const auto refusal = named_twice_refusal (objects, "objects"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  if (const auto refusal = parent_and_child_refusal (objects, "objects"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  std::vector<OwnedObjectTarget> targets;
  targets.reserve (objects.size ());
  for (auto * object : objects)
    {
      auto object_var = utils::convert_to_variant_qobj<
        structure::arrangement::ArrangerObjectPtrVariant> (object);
      const bool copyable = std::visit (
        [] (const auto * candidate) {
          return structure::arrangement::is_arranger_object_copyable (
            *candidate);
        },
        object_var);
      if (!copyable)
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported,
            unmodifiable_reason_of (*object, "duplicated"));
        }
      auto owner = owned_by (ctx, *object);
      if (!owner.has_value ())
        {
          return ctx.refused (owner.error ().kind, owner.error ().reason);
        }
      targets.push_back (
        OwnedObjectTarget{
          .object = std::move (object_var), .owner = std::move (*owner) });
    }

  auto      &env = ctx.environment ();
  const auto shift = [&] () -> std::expected<units::precise_tick_t, Refusal> {
    if (ticks.has_value ())
      {
        return *ticks;
      }
    if (!share_position_space (objects))
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidParameter,
            "cannot compute automatic offset across different position spaces "
            "or clips; pass ticks explicitly" });
      }
    const auto computed = automatic_duplicate_shift (env, objects);
    if (!computed.has_value ())
      {
        return std::unexpected (
          Refusal{
            utils::RefusalKind::InvalidState,
            "cannot determine the duplicate offset" });
      }
    return *computed;
  }();
  if (!shift.has_value ())
    {
      return ctx.refused (shift.error ().kind, shift.error ().reason);
    }

  for (const auto * object : objects)
    {
      if (
        auto refusal = timeline_shift_refusal_of (
          *object, *shift,
          fmt::format ("duplicate of the {}", name_of (*object))))
        {
          return ctx.refused (refusal->kind, refusal->reason);
        }
    }

  auto &registry = env.project_object_registry ();
  auto &factory = env.arranger_object_factory ();

  // Build every command before opening the macro: a failure leaves the
  // history untouched and drops any unattached clones.
  std::vector<PendingObjectCommand> pending;
  nlohmann::json                    duplicates = nlohmann::json::array ();
  pending.reserve (targets.size ());

  try
    {
      for (const auto &target : targets)
        {
          std::visit (
            [&] (auto * obj) {
              using ObjectT = utils::base_type<decltype (obj)>;
              auto   new_obj_ref = factory.clone_new_object_identity (*obj);
              auto * clone = new_obj_ref.template get_object_as<ObjectT> ();
              if (*shift != units::precise_tick_t{})
                {
                  if constexpr (structure::arrangement::TimelineObject<ObjectT>)
                    {
                      clone->position ()->set_ticks (
                        obj->position ()->asTick ()
                        + dsp::TimelineTick{ *shift });
                    }
                  else
                    {
                      clone->position ()->set_ticks (
                        obj->position ()->asTick ()
                        + dsp::ContentTick{ *shift });
                    }
                }
              auto uuid = uuid_to_string (*clone);
              duplicates.push_back (uuid);
              pending.push_back (
                PendingObjectCommand{
                  .command = std::make_unique<
                    commands::AddArrangerObjectCommand<ObjectT>> (
                    commands::to_owner_ref (target.owner, registry), new_obj_ref),
                  .affected = ObjectRef{
                                        .uuid = std::move (uuid),
                                        .kind = std::string (kind_of (clone->type ())) }
              });
            },
            target.object);
        }
    }
  catch (const std::exception &e)
    {
      z_error ("Failed to build the duplicate commands: {}", e.what ());
      return ctx.refused (
        utils::RefusalKind::InvalidState, "the objects could not be duplicated");
    }

  {
    undo::UndoStack::ScopedMacro macro (
      env.undo_stack (),
      QObject::tr (
        "Duplicate %n Object(s)", "", static_cast<int> (targets.size ())));
    push_pending_pause_first (ctx, pending);
  }
  return ctx.applied (
    {
      { "duplicates", std::move (duplicates) }
  });
}

OperationReport
copy_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects)
{
  auto        &env = ctx.environment ();
  auto *       clipboard = env.clipboard ();
  const auto * project_registry = env.project_registry ();
  if (clipboard == nullptr || project_registry == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable, "this session has no clipboard");
    }
  if (const auto refusal = named_twice_refusal (objects, "objects"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  if (const auto refusal = parent_and_child_refusal (objects, "objects"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  std::vector<OwnedObjectTarget> targets;
  targets.reserve (objects.size ());
  for (auto * object : objects)
    {
      auto object_var = utils::convert_to_variant_qobj<
        structure::arrangement::ArrangerObjectPtrVariant> (object);
      const bool copyable = std::visit (
        [] (const auto * candidate) {
          return structure::arrangement::is_arranger_object_copyable (
            *candidate);
        },
        object_var);
      if (!copyable)
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported,
            unmodifiable_reason_of (*object, "copied"));
        }
      auto owner = owned_by (ctx, *object);
      if (!owner.has_value ())
        {
          return ctx.refused (owner.error ().kind, owner.error ().reason);
        }
      targets.push_back (
        OwnedObjectTarget{
          .object = std::move (object_var), .owner = std::move (*owner) });
    }

  if (!share_position_space (objects))
    {
      return ctx.refused (
        utils::RefusalKind::InvalidParameter,
        "objects cannot span different position spaces or clips");
    }

  try
    {
      auto payload = build_arranger_clipboard_payload (
        *project_registry, env.project_id (), targets);
      auto prepared = services::Clipboard::prepare_payload (std::move (payload));
      if (!prepared.has_value ())
        {
          return ctx.refused (
            utils::RefusalKind::OutOfRange,
            "the copied objects exceed the clipboard size limit");
        }
      clipboard->set_prepared_payload (std::move (*prepared));
    }
  catch (const std::exception &e)
    {
      z_warning ("Failed to store copied objects: {}", e.what ());
      return ctx.refused (
        utils::RefusalKind::InvalidState,
        "the objects could not be copied to the clipboard");
    }

  return ctx.applied (
    nlohmann::json{
      { "copied", targets.size () }
  });
}

OperationReport
cut_objects (
  OperationContext                                         &ctx,
  std::span<structure::arrangement::ArrangerObject * const> objects)
{
  auto        &env = ctx.environment ();
  auto *       clipboard = env.clipboard ();
  const auto * project_registry = env.project_registry ();
  if (clipboard == nullptr || project_registry == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable, "this session has no clipboard");
    }
  if (const auto refusal = named_twice_refusal (objects, "objects"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  if (const auto refusal = parent_and_child_refusal (objects, "objects"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  std::vector<OwnedObjectTarget> targets;
  targets.reserve (objects.size ());
  for (auto * object : objects)
    {
      auto object_var = utils::convert_to_variant_qobj<
        structure::arrangement::ArrangerObjectPtrVariant> (object);
      const bool cuttable = std::visit (
        [] (const auto * candidate) {
          return structure::arrangement::is_arranger_object_copyable (*candidate)
                 && structure::arrangement::is_arranger_object_deletable (
                   *candidate);
        },
        object_var);
      if (!cuttable)
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported,
            unmodifiable_reason_of (*object, "cut"));
        }
      auto owner = owned_by (ctx, *object);
      if (!owner.has_value ())
        {
          return ctx.refused (owner.error ().kind, owner.error ().reason);
        }
      targets.push_back (
        OwnedObjectTarget{
          .object = std::move (object_var), .owner = std::move (*owner) });
    }

  if (!share_position_space (objects))
    {
      return ctx.refused (
        utils::RefusalKind::InvalidParameter,
        "objects cannot span different position spaces or clips");
    }

  auto                             &registry = env.project_object_registry ();
  std::vector<PendingObjectCommand> pending;
  pending.reserve (targets.size ());
  try
    {
      for (const auto &target : targets)
        {
          std::visit (
            [&] (auto * object) {
              using ObjectT = utils::base_type<decltype (object)>;
              pending.push_back (
                PendingObjectCommand{
                  .command = std::make_unique<
                    commands::RemoveArrangerObjectCommand<ObjectT>> (
                    commands::to_owner_ref (target.owner, registry),
                    structure::arrangement::ArrangerObjectUuidReference (
                      object->get_uuid (), registry)),
                  .affected = ObjectRef{
                                        .uuid = uuid_to_string (*object),
                                        .kind = std::string (kind_of (object->type ())) }
              });
            },
            target.object);
        }
    }
  catch (const std::exception &e)
    {
      z_error ("Failed to build the cut removal commands: {}", e.what ());
      return ctx.refused (
        utils::RefusalKind::InvalidState, "the objects could not be cut");
    }

  // Build, encode and size-check the clipboard payload once before mutating
  // the project so a serialization or size failure leaves both project and
  // clipboard intact.
  std::optional<services::Clipboard::PreparedPayload> prepared_payload;
  try
    {
      auto payload = build_arranger_clipboard_payload (
        *project_registry, env.project_id (), targets);
      auto prepared = services::Clipboard::prepare_payload (std::move (payload));
      if (!prepared.has_value ())
        {
          return ctx.refused (
            utils::RefusalKind::OutOfRange,
            "the copied objects exceed the clipboard size limit");
        }
      prepared_payload = std::move (*prepared);
    }
  catch (const std::exception &e)
    {
      z_warning ("Failed to prepare cut clipboard payload: {}", e.what ());
      return ctx.refused (
        utils::RefusalKind::InvalidState, "the objects could not be cut");
    }

  {
    undo::UndoStack::ScopedMacro macro (
      env.undo_stack (),
      QObject::tr ("Cut %n Object(s)", "", static_cast<int> (targets.size ())));
    push_pending_pause_first (ctx, pending);
  }
  if (ctx.failed_push_count () > 0)
    {
      return ctx.applied ();
    }

  try
    {
      clipboard->set_prepared_payload (std::move (*prepared_payload));
    }
  catch (const std::exception &e)
    {
      z_error ("Failed to store cut objects on the clipboard: {}", e.what ());
      return ctx.error (
        "the objects were removed, but updating the clipboard failed");
    }

  return ctx.applied (
    nlohmann::json{
      { "cut", targets.size () }
  });
}

OperationReport
paste_on_timeline (
  OperationContext                    &ctx,
  dsp::TimelineTick                    position,
  structure::tracks::Track *           target_track,
  structure::tracks::AutomationTrack * target_automation_track)
{
  auto  &env = ctx.environment ();
  auto * project_registry = env.project_registry ();
  if (env.clipboard () == nullptr || project_registry == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable, "this session has no clipboard");
    }

  auto * marker_track = env.singleton_tracks ().markerTrack ();
  auto * chord_track = env.singleton_tracks ().chordTrack ();
  auto * tempo_mgr = &env.tempo_object_manager ();
  const std::array<const structure::tracks::Track *, 3> singleton_tracks{
    chord_track, marker_track, env.singleton_tracks ().masterTrack ()
  };
  if (
    target_track != nullptr
    && !std::ranges::contains (singleton_tracks, target_track)
    && env.find_track (target_track->raw_uuid ()) != target_track)
    {
      return ctx.refused (
        utils::RefusalKind::InvalidState,
        "the target track is not in this project");
    }
  if (target_automation_track != nullptr)
    {
      const auto track_holds =
        [target_automation_track] (const structure::tracks::Track * track) {
          if (track == nullptr)
            return false;
          const auto * atl = track->automationTracklist ();
          return atl != nullptr
                 && std::ranges::contains (
                   atl->automation_tracks (), target_automation_track);
        };
      const bool live_automation_track =
        std::ranges::any_of (singleton_tracks, track_holds)
        || std::ranges::any_of (
          env.track_collection ().tracks (),
          [&] (const auto &ref) { return track_holds (ref.get ()); });
      if (!live_automation_track)
        {
          return ctx.refused (
            utils::RefusalKind::InvalidState,
            "the automation track does not belong to a track in this project");
        }
      if (target_automation_track->parameter () == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported,
            "the automation track has no parameter");
        }
    }
  const auto owner_registered =
    [project_registry] (const utils::UuidIdentifiableObject * owner) {
      return owner == nullptr || project_registry->contains (owner->raw_uuid ());
    };
  if (
    !owner_registered (target_track)
    || !owner_registered (target_automation_track)
    || !owner_registered (marker_track) || !owner_registered (chord_track)
    || !owner_registered (tempo_mgr))
    {
      return ctx.refused (
        utils::RefusalKind::InvalidState,
        "paste target owners must be registered in the project registry");
    }

  auto prepared = prepare_arranger_paste (env, position.asQuantity ());
  if (!prepared.has_value ())
    {
      return ctx.refused (prepared.error ().kind, prepared.error ().reason);
    }

  const PasteOwnerResolver resolve_owner =
    [target_track, target_automation_track, marker_track, chord_track,
     tempo_mgr] (
      const PreparedArrangerPaste                      &paste,
      const structure::arrangement::ArrangerObjectUuid &root_uuid,
      structure::arrangement::ArrangerObjectPtrVariant  obj_var)
    -> std::optional<structure::arrangement::ArrangerObjectOwnerPtrVariant> {
    std::optional<structure::arrangement::ArrangerObjectOwnerPtrVariant>
      owner_var;
    std::visit (
      [&] (const auto * obj) {
        using ObjectT = utils::base_type<decltype (obj)>;
        if constexpr (
          std::is_same_v<ObjectT, structure::arrangement::MidiClip>
          || std::is_same_v<ObjectT, structure::arrangement::AudioClip>)
          {
            const bool track_compatible = [&] {
              if constexpr (
                std::is_same_v<ObjectT, structure::arrangement::MidiClip>)
                return qobject_cast<const structure::tracks::InstrumentTrack *> (
                         target_track)
                         != nullptr
                       || qobject_cast<const structure::tracks::MidiTrack *> (
                            target_track)
                            != nullptr;
              else
                return qobject_cast<const structure::tracks::AudioTrack *> (
                         target_track)
                       != nullptr;
            }();
            const auto * lanes =
              target_track != nullptr ? target_track->lanes () : nullptr;
            if (!track_compatible || lanes == nullptr || lanes->empty ())
              {
                z_warning (
                  "Cannot paste a {} onto the given track", obj->type ());
                return;
              }
            std::size_t lane_idx = 0;
            if (
              const auto lane_it = paste.lane_indices.find (root_uuid);
              lane_it != paste.lane_indices.end ())
              {
                lane_idx = lane_it->second;
              }
            if (lane_idx >= lanes->size ())
              {
                z_warning (
                  "Cannot paste a {} into lane {} (target track has {} lanes)",
                  obj->type (), lane_idx, lanes->size ());
                return;
              }
            owner_var = static_cast<structure::arrangement::ArrangerObjectOwner<
              ObjectT> *> (lanes->at (lane_idx));
          }
        else if constexpr (
          std::is_same_v<ObjectT, structure::arrangement::AutomationClip>)
          {
            if (target_automation_track == nullptr)
              {
                z_warning (
                  "Cannot paste an automation clip without an automation track");
                return;
              }
            owner_var = static_cast<structure::arrangement::ArrangerObjectOwner<
              ObjectT> *> (target_automation_track);
          }
        else if constexpr (
          std::is_same_v<ObjectT, structure::arrangement::Marker>)
          {
            if (marker_track == nullptr)
              {
                z_warning ("Cannot paste a marker without a marker track");
                return;
              }
            owner_var = static_cast<structure::arrangement::ArrangerObjectOwner<
              ObjectT> *> (marker_track);
          }
        else if constexpr (
          std::is_same_v<ObjectT, structure::arrangement::ScaleObject>
          || std::is_same_v<ObjectT, structure::arrangement::ChordClip>)
          {
            if (chord_track == nullptr)
              {
                z_warning ("Cannot paste without a chord track");
                return;
              }
            owner_var = static_cast<structure::arrangement::ArrangerObjectOwner<
              ObjectT> *> (chord_track);
          }
        else if constexpr (
          std::is_same_v<ObjectT, structure::arrangement::TempoObject>
          || std::is_same_v<ObjectT, structure::arrangement::TimeSignatureObject>)
          {
            owner_var = static_cast<structure::arrangement::ArrangerObjectOwner<
              ObjectT> *> (tempo_mgr);
          }
        else
          {
            z_warning (
              "{} objects cannot be pasted on the timeline", obj->type ());
          }
      },
      obj_var);
    return owner_var;
  };

  const PasteBoundsValidator validate_bounds =
    [] (
      const structure::arrangement::ArrangerObject &object,
      units::precise_tick_t delta) -> std::optional<Refusal> {
    return timeline_shift_refusal_of (object, delta, name_of (object));
  };

  std::vector<std::string> warnings;
  if (prepared->dropped_audio_clips > 0)
    {
      warnings.push_back (
        prepared->dropped_audio_clips == 1
          ? "1 audio clip was skipped because its audio file is not in this "
            "project"
          : fmt::format (
              "{} audio clips were skipped because their audio files are not "
              "in this project",
              prepared->dropped_audio_clips));
    }
  else if (prepared->dropped_audio_objects > 0)
    {
      warnings.push_back (
        prepared->dropped_audio_objects == 1
          ? "1 audio source was skipped because its audio file is not in this "
            "project"
          : fmt::format (
              "{} audio sources were skipped because their audio files are not "
              "in this project",
              prepared->dropped_audio_objects));
    }

  return attach_arranger_paste (
    ctx, *prepared, resolve_owner, validate_bounds, warnings);
}

OperationReport
paste_clip_contents (
  OperationContext             &ctx,
  PasteableClipParam::ValueType clip,
  dsp::ContentTick              position)
{
  auto  &env = ctx.environment ();
  auto * project_registry = env.project_registry ();
  if (env.clipboard () == nullptr || project_registry == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable, "this session has no clipboard");
    }

  auto * base_clip = std::visit (
    [] (auto * c) -> structure::arrangement::Clip * { return c; }, clip);
  if (
    base_clip == nullptr || !project_registry->contains (base_clip->raw_uuid ()))
    {
      return ctx.refused (
        utils::RefusalKind::InvalidState,
        "paste target clip must be registered in the project registry");
    }
  if (auto owner = owned_by (ctx, *base_clip); !owner.has_value ())
    {
      return ctx.refused (owner.error ().kind, owner.error ().reason);
    }

  auto prepared = prepare_arranger_paste (env, position.asQuantity ());
  if (!prepared.has_value ())
    {
      return ctx.refused (prepared.error ().kind, prepared.error ().reason);
    }

  const PasteOwnerResolver resolve_owner =
    [clip] (
      const PreparedArrangerPaste & /*paste*/,
      const structure::arrangement::ArrangerObjectUuid & /*root_uuid*/,
      structure::arrangement::ArrangerObjectPtrVariant obj_var)
    -> std::optional<structure::arrangement::ArrangerObjectOwnerPtrVariant> {
    std::optional<structure::arrangement::ArrangerObjectOwnerPtrVariant>
      owner_var;
    std::visit (
      [&] (const auto * obj) {
        using ObjectT = utils::base_type<decltype (obj)>;
        if constexpr (
          std::is_same_v<ObjectT, structure::arrangement::MidiNote>
          || std::is_same_v<ObjectT, structure::arrangement::MidiControlEvent>)
          {
            if (
              auto * const * midi_clip =
                std::get_if<structure::arrangement::MidiClip *> (&clip))
              {
                owner_var = static_cast<
                  structure::arrangement::ArrangerObjectOwner<ObjectT> *> (
                  *midi_clip);
              }
          }
        else if constexpr (
          std::is_same_v<ObjectT, structure::arrangement::AutomationPoint>)
          {
            if (
              auto * const * automation_clip =
                std::get_if<structure::arrangement::AutomationClip *> (&clip))
              {
                owner_var = static_cast<
                  structure::arrangement::ArrangerObjectOwner<ObjectT> *> (
                  *automation_clip);
              }
          }
        else if constexpr (
          std::is_same_v<ObjectT, structure::arrangement::ChordObject>)
          {
            if (
              auto * const * chord_clip =
                std::get_if<structure::arrangement::ChordClip *> (&clip))
              {
                owner_var = static_cast<
                  structure::arrangement::ArrangerObjectOwner<ObjectT> *> (
                  *chord_clip);
              }
          }
        if (!owner_var.has_value ())
          {
            z_warning (
              "{} objects cannot be pasted into this clip", obj->type ());
          }
      },
      obj_var);
    return owner_var;
  };

  const PasteBoundsValidator validate_bounds =
    [base_clip] (
      const structure::arrangement::ArrangerObject &object,
      units::precise_tick_t delta) -> std::optional<Refusal> {
    const auto * content_pos =
      qobject_cast<const dsp::ContentPosition *> (object.position ());
    assert (content_pos != nullptr);
    const auto new_content_start =
      content_pos->asTick () + dsp::ContentTick{ delta };
    if (new_content_start < dsp::ContentTick{})
      {
        return Refusal{
          utils::RefusalKind::OutOfRange,
          fmt::format (
            "the start of the {} would be before the start of the clip",
            name_of (object))
        };
      }
    const auto new_content_end =
      object.length () != nullptr
        ? new_content_start + object.length ()->asTick ()
        : new_content_start;
    const auto new_end =
      base_clip->contentWarp ()->contentToTimeline (new_content_end);
    if (
      auto checked = check_end (new_end.asQuantity (), name_of (object));
      !checked.has_value ())
      {
        return checked.error ();
      }
    return std::nullopt;
  };

  return attach_arranger_paste (ctx, *prepared, resolve_owner, validate_bounds);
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

  if (
    ctx.push_command (
      std::make_unique<commands::MoveArrangerObjectsCommand> (
        references_of (ctx, objects), amount.ticks, amount.vertical,
        amount.change)))
    {
      note_changed (ctx, objects);
    }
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
  if (
    ctx.push_command (
      std::make_unique<commands::ResizeArrangerObjectsCommand> (
        references_of (ctx, objects), type,
        at_start ? commands::ResizeDirection::FromStart
                 : commands::ResizeDirection::FromEnd,
        delta)))
    {
      note_changed (ctx, objects);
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
    Operation{ arranger_resize_operation () },
    Operation{ arranger_split_operation () },
    Operation{ arranger_split_timeline_operation () },
    Operation{ arranger_duplicate_operation () },
    Operation{ arranger_copy_operation () },
    Operation{ arranger_cut_operation () },
    Operation{ arranger_paste_operation () },
    Operation{ arranger_mute_operation () },
    Operation{ arranger_unmute_operation () },
  };
}

} // namespace zrythm::operations
