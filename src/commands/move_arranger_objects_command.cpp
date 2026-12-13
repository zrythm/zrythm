// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <ranges>
#include <variant>

#include "commands/move_arranger_objects_command.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/midi_note.h"
#include "utils/traits.h"
#include "utils/variant_helpers.h"

namespace zrythm::commands
{

namespace
{

/**
 * The engine cooperation a move of @p objects needs: a tempo event or
 * a time signature event changes the tempo map.
 */
Command::EngineRequirement
engine_requirement_of (
  const std::vector<structure::arrangement::ArrangerObjectUuidReference> &objects)
{
  const bool affects_tempo_map =
    std::ranges::any_of (objects, [] (const auto &obj_ref) {
      return std::visit (
        [] ([[maybe_unused]] const auto * obj) {
          using ObjectT = utils::base_type<decltype (obj)>;
          return structure::arrangement::affects_tempo_map<ObjectT>;
        },
        convert_to_variant_qobj<
          structure::arrangement::ArrangerObjectPtrVariant> (obj_ref.get ()));
    });
  return affects_tempo_map
           ? Command::EngineRequirement::PauseProcessing
           : Command::EngineRequirement::None;
}

} // namespace

MoveArrangerObjectsCommand::MoveArrangerObjectsCommand (
  std::vector<structure::arrangement::ArrangerObjectUuidReference> objects,
  units::precise_tick_t                                            tick_delta,
  double             vertical_delta,
  VerticalChangeType vertical_change_type)
    : Command (QObject::tr ("Move Objects"), engine_requirement_of (objects)),
      objects_ (std::move (objects)), tick_delta_ (tick_delta),
      vertical_delta_ (vertical_delta),
      vertical_change_type_ (vertical_change_type)
{
  // Store original positions for undo
  original_positions_.reserve (objects_.size ());
  for (const auto &obj_ref : objects_)
    {
      std::visit (
        [&] (auto &&obj) {
          using ObjectT = utils::base_type<decltype (obj)>;
          original_positions_.push_back (
            units::ticks (obj->position ()->ticks ()));
          if constexpr (
            std::is_same_v<ObjectT, structure::arrangement::MidiNote>)
            {
              if (vertical_change_type_ == VerticalChangeType::Velocity)
                {
                  original_vertical_positions_.push_back (obj->velocity ());
                }
              else
                {
                  original_vertical_positions_.push_back (obj->pitch ());
                }
            }
          else if constexpr (
            std::is_same_v<ObjectT, structure::arrangement::AutomationPoint>)
            {
              original_vertical_positions_.push_back (obj->value ());
            }
          else
            {
              original_vertical_positions_.push_back (0);
            }
        },
        convert_to_variant_qobj<
          structure::arrangement::ArrangerObjectPtrVariant> (obj_ref.get ()));
    }
}

bool
MoveArrangerObjectsCommand::merge_with (const Command &other)
{
  const auto * other_cmd =
    dynamic_cast<const MoveArrangerObjectsCommand *> (&other);
  if (other_cmd == nullptr)
    return false;

  // The undo and the redo of the merged command use the property of
  // the first move, so the second move must change the same property
  if (other_cmd->vertical_change_type_ != vertical_change_type_)
    return false;

  // only merge if other command was made in quick succession of this
  // command's redo() and operates on the same objects
  const auto cur_time = std::chrono::steady_clock::now ();
  const auto duration = cur_time - last_redo_timestamp_;
  if (
    std::chrono::duration_cast<std::chrono::milliseconds> (duration).count ()
    > 1'000)
    {
      return false;
    }

  // Check if we're operating on the same set of objects
  if (objects_.size () != other_cmd->objects_.size ())
    return false;

  if (
    !std::ranges::equal (
      objects_, other_cmd->objects_, {},
      &structure::arrangement::ArrangerObjectUuidReference::id,
      &structure::arrangement::ArrangerObjectUuidReference::id))
    {
      return false;
    }

  // Velocity shifts clamp each note independently to [0, 127]. Once a note
  // hits a bound, summing raw deltas does not reproduce the post-clamp state
  // on redo.
  if (vertical_change_type_ == VerticalChangeType::Velocity)
    {
      const bool clamped = std::ranges::any_of (
        std::views::zip (objects_, original_vertical_positions_),
        [this] (const auto &entry) {
          const auto &[obj_ref, orig] = entry;
          if (
            obj_ref.template get_object_as<structure::arrangement::MidiNote> ()
            == nullptr)
            return false;
          const double after = orig + vertical_delta_;
          return after < 0.0 || after > 127.0;
        });
      if (clamped)
        return false;
    }

  last_redo_timestamp_ = cur_time;
  tick_delta_ += other_cmd->tick_delta_;
  vertical_delta_ += other_cmd->vertical_delta_;
  return true;
}

void
MoveArrangerObjectsCommand::undo ()
{
  for (
    const auto &[obj_ref, original_pos, original_vertical_pos] :
    std::views::zip (objects_, original_positions_, original_vertical_positions_))
    {
      std::visit (
        [&] (auto &&obj) {
          using ObjectT = utils::base_type<decltype (obj)>;
          obj->position ()->setTicks (original_pos.in (units::ticks));
          if (vertical_delta_ != 0)
            {
              if constexpr (
                std::is_same_v<ObjectT, structure::arrangement::MidiNote>)
                {
                  if (vertical_change_type_ == VerticalChangeType::Velocity)
                    {
                      obj->setVelocity (
                        static_cast<int> (original_vertical_pos));
                    }
                  else
                    {
                      obj->setPitch (static_cast<int> (original_vertical_pos));
                    }
                }
              else if constexpr (
                std::is_same_v<ObjectT, structure::arrangement::AutomationPoint>)
                {
                  obj->setValue (static_cast<float> (original_vertical_pos));
                }
            }
        },
        convert_to_variant_qobj<
          structure::arrangement::ArrangerObjectPtrVariant> (obj_ref.get ()));
    }
}

void
MoveArrangerObjectsCommand::redo ()
{
  for (
    const auto &[obj_ref, original_pos, original_vertical_pos] :
    std::views::zip (objects_, original_positions_, original_vertical_positions_))
    {
      std::visit (
        [&] (auto &&obj) {
          using ObjectT = utils::base_type<decltype (obj)>;
          obj->position ()->setTicks (
            (original_pos + tick_delta_).in (units::ticks));
          if (vertical_delta_ != 0)
            {
              if constexpr (
                std::is_same_v<ObjectT, structure::arrangement::MidiNote>)
                {
                  if (vertical_change_type_ == VerticalChangeType::Velocity)
                    {
                      obj->setVelocity (
                        static_cast<int> (
                          original_vertical_pos + vertical_delta_));
                    }
                  else
                    {
                      obj->setPitch (
                        static_cast<int> (
                          original_vertical_pos + vertical_delta_));
                    }
                }
              else if constexpr (
                std::is_same_v<ObjectT, structure::arrangement::AutomationPoint>)
                {
                  obj->setValue (
                    static_cast<float> (original_vertical_pos + vertical_delta_));
                }
            }
        },
        convert_to_variant_qobj<
          structure::arrangement::ArrangerObjectPtrVariant> (obj_ref.get ()));
    }
  last_redo_timestamp_ = std::chrono::steady_clock::now ();
}

} // namespace zrythm::commands
