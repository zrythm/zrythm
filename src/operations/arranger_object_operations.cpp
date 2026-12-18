// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <exception>
#include <expected>
#include <filesystem>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "commands/add_arranger_object_command.h"
#include "commands/arranger_object_owner_ref.h"
#include "commands/bake_audio_clip_command.h"
#include "commands/change_arranger_object_color_command.h"
#include "commands/change_qobject_property_command.h"
#include "commands/change_timebase_override_command.h"
#include "commands/change_uuid_identifiable_object_property_command.h"
#include "commands/move_arranger_objects_command.h"
#include "commands/resize_arranger_objects_command.h"
#include "commands/set_audio_clip_transforms_command.h"
#include "commands/set_clip_loop_points_command.h"
#include "commands/transform_arranger_objects_command.h"
#include "dsp/content_time_warp.h"
#include "dsp/curve.h"
#include "dsp/file_audio_source.h"
#include "dsp/midi_file.h"
#include "dsp/musical_scale.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/timebase.h"
#include "dsp/timestretch_engine.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_factory.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/audio_source_object.h"
#include "structure/arrangement/automation_function.h"
#include "structure/arrangement/automation_point.h"
#include "structure/arrangement/fadeable_object.h"
#include "structure/arrangement/midi_function.h"
#include "structure/arrangement/scale_object.h"
#include "structure/arrangement/tempo_object.h"
#include "structure/arrangement/time_signature_object.h"
#include "structure/scenes/scene.h"
#include "undo/undo_stack.h"
#include "utils/color.h"
#include "utils/exceptions.h"
#include "utils/logger.h"
#include "utils/refusal.h"
#include "utils/typed_uuid_reference.h"
#include "utils/units.h"
#include "utils/uuid_identifiable_object.h"

#include <QObject>
#include <QString>
#include <QVariant>

#include "operations/arranger_object_operations.h"
#include "operations/arranger_object_queries.h"
#include "operations/arranger_operations.h"
#include <fmt/format.h>
#include <nlohmann/json.hpp>

namespace zrythm::operations::detail
{

namespace
{

/**
 * Returns whether a clip from @p start to @p end on the timeline
 * overlaps a clip of @p owner.
 */
template <structure::arrangement::LaneOwnedObject ClipT>
bool
clip_overlaps (
  const structure::arrangement::ArrangerObjectOwner<ClipT> &owner,
  dsp::TimelineTick                                         start,
  dsp::TimelineTick                                         end)
{
  return std::ranges::any_of (
    owner.get_sorted_children_view (), [&] (const ClipT * clip) {
      return structure::arrangement::timeline_ticks (*clip) < end
             && start < structure::arrangement::timeline_end_ticks (*clip);
    });
}

/**
 * Returns whether a clip from @p start to @p end on the timeline
 * overlaps a clip of @p lane.
 */
bool
lane_is_occupied (
  const structure::tracks::TrackLane &lane,
  dsp::TimelineTick                   start,
  dsp::TimelineTick                   end)
{
  using structure::arrangement::ArrangerObjectOwner;
  using structure::arrangement::AudioClip;
  using structure::arrangement::MidiClip;
  return clip_overlaps (
           static_cast<const ArrangerObjectOwner<MidiClip> &> (lane), start, end)
         || clip_overlaps (
           static_cast<const ArrangerObjectOwner<AudioClip> &> (lane), start, end);
}

} // namespace

structure::tracks::TrackLane &
free_lane (
  structure::tracks::Track &track,
  dsp::TimelineTick         start,
  dsp::TimelineTick         end)
{
  auto * lanes = track.lanes ();
  assert (lanes != nullptr);
  const auto is_free =
    [&] (const structure::tracks::TrackLaneUuidReference &lane) {
      return !lane_is_occupied (*lane.get (), start, end);
    };
  const auto free = std::ranges::find_if (lanes->lanes (), is_free);
  if (free != lanes->lanes ().end ())
    {
      if (free != lanes->lanes ().begin ())
        {
          lanes->setLanesVisible (true);
        }
      return *free->get ();
    }
  lanes->setLanesVisible (true);
  return *lanes->addLane ();
}

std::expected<structure::tracks::Track *, Refusal>
track_of_clip_slot (
  const structure::scenes::ClipSlot  &slot,
  const structure::scenes::SceneList &scenes)
{
  for (const auto &scene : scenes.scenes ())
    {
      if (auto * track = scene->clipSlots ()->track_for_clip_slot (&slot))
        {
          return track;
        }
    }
  return std::unexpected (
    Refusal{ utils::RefusalKind::Unsupported, "the clip slot is in no scene" });
}

std::expected<void, Refusal>
existing_file (const utils::Utf8String &path)
{
  std::error_code error;
  const auto      status = std::filesystem::status (path.to_path (), error);
  // A path that does not exist, or lies under a directory that does
  // not exist, reports an error code and no status
  const bool missing =
    error == std::errc::no_such_file_or_directory
    || error == std::errc::not_a_directory
    || (!error && !std::filesystem::exists (status));
  if (missing)
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::NotFound,
          fmt::format ("'{}' does not exist", path.view ()) });
    }
  if (error)
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::InvalidParameter,
          fmt::format (
            "'{}' cannot be accessed: {}", path.view (), error.message ()) });
    }
  if (!std::filesystem::is_regular_file (status))
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::InvalidParameter,
          fmt::format ("'{}' is not a file", path.view ()) });
    }
  return {};
}

void
populate_midi_clip (
  structure::arrangement::ArrangerObjectFactory &factory,
  structure::arrangement::MidiClip              &clip,
  std::span<const dsp::MidiFile::Note>           notes)
{
  assert (!notes.empty ());

  for (const auto &note : notes)
    {
      auto note_ref =
        factory.get_builder<structure::arrangement::MidiNote> ()
          .with_pitch (note.pitch)
          .with_velocity (note.velocity)
          .with_midi_channel (note.midi_channel)
          .with_start_ticks (note.start_ticks)
          .with_end_ticks (note.end_ticks)
          .build_in_registry ();
      clip.structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::MidiNote>::add_object (note_ref);
    }
}

units::precise_tick_t
end_of_last_note (std::span<const dsp::MidiFile::Note> notes)
{
  assert (!notes.empty ());
  const auto last =
    std::ranges::max_element (notes, {}, &dsp::MidiFile::Note::end_ticks);
  return last->end_ticks;
}

void
populate_chord_clip (
  structure::arrangement::ArrangerObjectFactory &factory,
  structure::arrangement::ChordClip             &clip,
  std::span<const ChordSpec>                     chords)
{
  assert (!chords.empty ());

  for (const auto &chord : chords)
    {
      auto chord_ref =
        factory.get_builder<structure::arrangement::ChordObject> ()
          .with_start_ticks (chord.ticks)
          .with_chord_descriptor (
            chord.root_note, chord.chord_type, chord.chord_accent,
            chord.inversion, chord.bass_note)
          .build_in_registry ();
      clip.structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::ChordObject>::add_object (chord_ref);
    }
}

void
populate_automation_clip (
  structure::arrangement::ArrangerObjectFactory &factory,
  structure::arrangement::AutomationClip        &clip,
  std::span<const AutomationPointSpec>           points)
{
  assert (!points.empty ());

  for (const auto &point : points)
    {
      auto point_ref =
        factory.get_builder<structure::arrangement::AutomationPoint> ()
          .with_start_ticks (point.ticks)
          .with_automatable_value (point.value)
          .build_in_registry ();
      clip.structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::AutomationPoint>::add_object (point_ref);
    }
}

namespace
{

/** The arranger objects of @p objects. */
template <std::derived_from<structure::arrangement::ArrangerObject> ObjectT>
std::vector<structure::arrangement::ArrangerObject *>
arranger_objects_of (std::span<ObjectT * const> objects)
{
  return objects
         | std::ranges::to<
           std::vector<structure::arrangement::ArrangerObject *>> ();
}

} // namespace

OperationReport
transpose_notes (
  OperationContext                                   &ctx,
  std::span<structure::arrangement::MidiNote * const> notes,
  int                                                 semitones)
{
  const auto objects = arranger_objects_of (notes);
  if (const auto refusal = object_list_refusal (ctx, objects, "notes"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  for (const auto * note : notes)
    {
      const int pitch = note->pitch () + semitones;
      if (pitch < 0 || pitch > 127)
        {
          return ctx.refused (
            utils::RefusalKind::OutOfRange,
            fmt::format (
              "the {} would leave the range of pitches, 0 to 127",
              name_of (*note)));
        }
    }
  return apply_move (
    ctx, objects, { .vertical = static_cast<double> (semitones) });
}

OperationReport
shift_note_velocities (
  OperationContext                                   &ctx,
  std::span<structure::arrangement::MidiNote * const> notes,
  int                                                 delta)
{
  const auto objects = arranger_objects_of (notes);
  if (const auto refusal = project_object_list_refusal (ctx, objects, "notes"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  std::vector<structure::arrangement::ArrangerObject *> changed;
  changed.reserve (notes.size ());
  for (auto * note : notes)
    {
      if (std::clamp (note->velocity () + delta, 0, 127) != note->velocity ())
        {
          changed.push_back (note);
        }
    }
  if (changed.empty ())
    {
      return ctx.applied ();
    }

  return apply_move (
    ctx, changed,
    { .vertical = static_cast<double> (delta),
      .change =
        commands::MoveArrangerObjectsCommand::VerticalChangeType::Velocity });
}

OperationReport
ramp_note_velocities (
  OperationContext                                   &ctx,
  std::span<structure::arrangement::MidiNote * const> notes,
  dsp::TimelineTick                                   start_ticks,
  int                                                 start_velocity,
  dsp::TimelineTick                                   end_ticks,
  int                                                 end_velocity)
{
  const auto objects = arranger_objects_of (notes);
  if (const auto refusal = project_object_list_refusal (ctx, objects, "notes"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  const auto velocity_at = [=] (dsp::TimelineTick ticks) {
    const double t =
      (end_ticks == start_ticks)
        ? 1.0
        : std::clamp ((ticks - start_ticks) / (end_ticks - start_ticks), 0.0, 1.0);
    return std::clamp (
      static_cast<int> (std::lround (
        static_cast<double> (start_velocity)
        + t * static_cast<double> (end_velocity - start_velocity))),
      0, 127);
  };

  struct PendingVelocity
  {
    structure::arrangement::MidiNote * note{};
    int                                velocity{};
  };
  std::vector<PendingVelocity> changed;
  changed.reserve (notes.size ());
  for (auto * note : notes)
    {
      const int target =
        velocity_at (structure::arrangement::timeline_ticks (*note));
      if (target != note->velocity ())
        {
          changed.push_back (
            PendingVelocity{ .note = note, .velocity = target });
        }
    }
  if (changed.empty ())
    {
      return ctx.applied ();
    }

  auto &env = ctx.environment ();
  auto &registry = env.project_object_registry ();
  auto  edits =
    changed | std::views::transform ([&] (const PendingVelocity &entry) {
      return std::make_unique<
        commands::ChangeUuidIdentifiableObjectPropertyCommand> (
        *entry.note, registry, QStringLiteral ("velocity"), entry.velocity,
        commands::Command::EngineRequirement::None);
    })
    | std::ranges::to<std::vector> ();

  undo::UndoStack::ScopedMacro macro (
    env.undo_stack (), QObject::tr ("Ramp Velocities"));
  for (auto &&[edit, entry] : std::views::zip (edits, changed))
    {
      if (!ctx.push_command (std::move (edit)))
        {
          break;
        }
      ctx.note_affected (
        uuid_to_string (*entry.note), std::string (kinds::midi_note));
    }
  return ctx.applied ();
}

OperationReport
shift_automation_values (
  OperationContext                                          &ctx,
  std::span<structure::arrangement::AutomationPoint * const> points,
  double                                                     delta)
{
  const auto objects = arranger_objects_of (points);
  if (
    const auto refusal = object_list_refusal (ctx, objects, "automation_points"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  for (const auto * point : points)
    {
      const float value = point->value () + static_cast<float> (delta);
      if (value < 0.0f || value > 1.0f)
        {
          return ctx.refused (
            utils::RefusalKind::OutOfRange,
            fmt::format (
              "the {} would leave the range of values, 0 to 1",
              name_of (*point)));
        }
    }
  return apply_move (
    ctx, objects,
    { .vertical = delta,
      .change = commands::MoveArrangerObjectsCommand::VerticalChangeType::
        AutomationValue });
}

OperationReport
apply_automation_function (
  OperationContext                                          &ctx,
  std::span<structure::arrangement::AutomationPoint * const> points,
  const structure::arrangement::AutomationFunction::Kind    &function)
{
  using structure::arrangement::AutomationFunction;
  using structure::arrangement::AutomationPoint;

  const auto objects = arranger_objects_of (points);
  if (
    const auto refusal =
      project_object_list_refusal (ctx, objects, "automation_points"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  if (!share_position_space (objects))
    {
      return ctx.refused (
        utils::RefusalKind::InvalidParameter,
        "all automation points must belong to the same clip");
    }

  const auto result = AutomationFunction::compute (points, function);
  const auto to_command_state = [] (const AutomationFunction::PointState &st) {
    commands::TransformableObjectState command_state;
    command_state.position_ticks_ = st.position_ticks_;
    command_state.automation_value_ = st.value_;
    command_state.curve_algorithm_ = st.curve_algorithm_;
    command_state.curve_curviness_ = st.curve_curviness_;
    return command_state;
  };
  const auto current_state = [] (const AutomationPoint &point) {
    commands::TransformableObjectState state;
    state.position_ticks_ = point.position ()->asTick ();
    state.automation_value_ = point.value ();
    state.curve_algorithm_ = point.curveOpts ()->algorithm ();
    state.curve_curviness_ = point.curveOpts ()->curviness ();
    return state;
  };

  auto &registry = ctx.environment ().project_object_registry ();
  std::vector<structure::arrangement::ArrangerObjectUuidReference> changed_refs;
  std::vector<AutomationPoint *>                  changed_points;
  std::vector<commands::TransformableObjectState> changed_states;
  changed_refs.reserve (points.size ());
  changed_points.reserve (points.size ());
  changed_states.reserve (points.size ());
  for (const auto &[point, state] : std::views::zip (points, result.new_states_))
    {
      const auto after = to_command_state (state);
      if (after == current_state (*point))
        continue;
      changed_refs.emplace_back (point->get_uuid (), registry);
      changed_points.push_back (point);
      changed_states.push_back (after);
    }
  if (changed_points.empty ())
    {
      return ctx.applied ();
    }

  const QString text =
    QObject::tr ("Apply %1")
      .arg (AutomationFunction::label (function, true).to_qstring ());
  if (
    ctx.push_command (
      std::make_unique<commands::TransformArrangerObjectsCommand> (
        std::move (changed_refs), std::move (changed_states), text)))
    {
      for (const auto * point : changed_points)
        {
          ctx.note_affected (
            uuid_to_string (*point), std::string (kinds::automation_point));
        }
    }
  return ctx.applied ();
}

OperationReport
apply_midi_function (
  OperationContext                                   &ctx,
  std::span<structure::arrangement::MidiNote * const> notes,
  const structure::arrangement::MidiFunction::Kind   &function)
{
  using structure::arrangement::MidiClip;
  using structure::arrangement::MidiFunction;
  using structure::arrangement::MidiNote;

  const auto objects = arranger_objects_of (notes);
  if (const auto refusal = project_object_list_refusal (ctx, objects, "notes"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  if (!share_position_space (objects))
    {
      return ctx.refused (
        utils::RefusalKind::InvalidParameter,
        "all notes must belong to the same clip");
    }

  assert (!notes.empty ());
  auto * midi_clip = qobject_cast<MidiClip *> (notes.front ()->parentObject ());
  assert (midi_clip != nullptr);

  const auto result = MidiFunction::compute (notes, function);
  const auto to_command_state = [] (const MidiFunction::NoteState &state) {
    commands::TransformableObjectState command_state;
    command_state.position_ticks_ = state.position_ticks_;
    command_state.length_ticks_ = state.length_ticks_;
    command_state.pitch_ = state.pitch_;
    command_state.velocity_ = state.velocity_;
    return command_state;
  };
  const auto current_state = [] (const MidiNote &note) {
    commands::TransformableObjectState state;
    state.position_ticks_ = note.position ()->asTick ();
    state.length_ticks_ = note.length ()->asTick ();
    state.pitch_ = note.pitch ();
    state.velocity_ = note.velocity ();
    return state;
  };

  auto        &env = ctx.environment ();
  auto        &registry = env.project_object_registry ();
  const auto * warp = midi_clip->contentWarp ();

  std::vector<structure::arrangement::ArrangerObjectUuidReference> changed_refs;
  std::vector<MidiNote *>                         changed_notes;
  std::vector<commands::TransformableObjectState> changed_states;
  changed_refs.reserve (notes.size ());
  changed_notes.reserve (notes.size ());
  changed_states.reserve (notes.size ());
  for (const auto &[note, state] : std::views::zip (notes, result.new_states_))
    {
      const auto before = current_state (*note);
      const auto after = to_command_state (state);
      if (after == before)
        continue;
      if (
        after.position_ticks_ != before.position_ticks_
        || after.length_ticks_ != before.length_ticks_)
        {
          const auto end = warp->contentToTimeline (
            after.position_ticks_ + after.length_ticks_);
          if (
            const auto checked = check_end (end.asQuantity (), name_of (*note));
            !checked.has_value ())
            {
              return ctx.refused (
                checked.error ().kind, checked.error ().reason);
            }
        }
      changed_refs.emplace_back (note->get_uuid (), registry);
      changed_notes.push_back (note);
      changed_states.push_back (after);
    }

  for (const auto &added : result.added_notes_)
    {
      const auto end = warp->contentToTimeline (
        added.state_.position_ticks_ + added.state_.length_ticks_);
      if (
        const auto checked = check_end (end.asQuantity (), "added note");
        !checked.has_value ())
        {
          return ctx.refused (checked.error ().kind, checked.error ().reason);
        }
    }

  if (changed_notes.empty () && result.added_notes_.empty ())
    {
      return ctx.applied (
        {
          { "added_notes", nlohmann::json::array () }
      });
    }

  const QString text =
    QObject::tr ("Apply %1")
      .arg (MidiFunction::label (function, true).to_qstring ());

  // Build all commands before opening the undo macro so any failure leaves
  // history untouched and drops unattached clones.
  std::unique_ptr<commands::Command> transform_cmd;
  struct PendingAdd
  {
    std::unique_ptr<commands::Command> command;
    std::string                        uuid;
  };
  std::vector<PendingAdd> pending_adds;
  pending_adds.reserve (result.added_notes_.size ());

  try
    {
      if (!changed_refs.empty ())
        {
          transform_cmd =
            std::make_unique<commands::TransformArrangerObjectsCommand> (
              std::move (changed_refs), std::move (changed_states), text);
        }
      auto &factory = env.arranger_object_factory ();
      for (const auto &added : result.added_notes_)
        {
          auto new_note_ref =
            factory.clone_new_object_identity (*notes[added.source_index_]);
          auto * new_note = new_note_ref.get_object_as<MidiNote> ();
          new_note->setPitch (added.state_.pitch_);
          new_note->setVelocity (added.state_.velocity_);
          new_note->position ()->set_ticks (added.state_.position_ticks_);
          new_note->length ()->set_ticks (added.state_.length_ticks_);
          pending_adds.push_back (
            PendingAdd{
              .command = std::make_unique<
                commands::AddArrangerObjectCommand<MidiNote>> (
                commands::make_owner_ref (*midi_clip, registry), new_note_ref),
              .uuid = uuid_of (new_note_ref) });
        }
    }
  catch (const std::exception &e)
    {
      z_error ("Failed to build MIDI function commands: {}", e.what ());
      return ctx.refused (
        utils::RefusalKind::InvalidState,
        "the MIDI function could not be applied");
    }

  nlohmann::json added_uuids = nlohmann::json::array ();
  {
    undo::UndoStack::ScopedMacro macro (env.undo_stack (), text);
    bool                         ok = true;
    if (transform_cmd != nullptr)
      {
        ok = ctx.push_command (std::move (transform_cmd));
        if (ok)
          {
            for (const auto * note : changed_notes)
              {
                ctx.note_affected (
                  uuid_to_string (*note), std::string (kinds::midi_note));
              }
          }
      }
    if (ok)
      {
        for (auto &entry : pending_adds)
          {
            if (!ctx.push_command (std::move (entry.command)))
              {
                break;
              }
            ctx.note_affected (entry.uuid, std::string (kinds::midi_note));
            added_uuids.push_back (std::move (entry.uuid));
          }
      }
  }
  return ctx.applied (
    {
      { "added_notes", std::move (added_uuids) }
  });
}

OperationReport
resize_clips_keeping_loop (
  OperationContext                               &ctx,
  std::span<structure::arrangement::Clip * const> clips,
  ResizeEdge                                      edge,
  units::precise_tick_t                           ticks)
{
  const auto objects = arranger_objects_of (clips);
  if (const auto refusal = object_list_refusal (ctx, objects, "clips"))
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
  return apply_resize (
    ctx, objects, commands::ResizeType::LoopPoints, edge, ticks);
}

OperationReport
resize_fades (
  OperationContext                                    &ctx,
  std::span<structure::arrangement::AudioClip * const> clips,
  ResizeEdge                                           edge,
  units::precise_tick_t                                ticks)
{
  const auto objects = arranger_objects_of (clips);
  if (const auto refusal = object_list_refusal (ctx, objects, "clips"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  for (const auto * clip : clips)
    {
      // The fade-in at the start edge, the fade-out at the end edge
      const bool   fade_in = edge == ResizeEdge::Start;
      const double length =
        (fade_in
           ? clip->fadeRange ()->fadeInLength ()
           : clip->fadeRange ()->fadeOutLength ())
          ->ticks ();
      if (length + ticks.in (units::ticks) < 0.0)
        {
          return ctx.refused (
            utils::RefusalKind::OutOfRange,
            fmt::format (
              "the {} of the {} would be shorter than 0 ticks",
              fade_in ? "fade-in" : "fade-out", name_of (*clip)));
        }
    }
  return apply_resize (ctx, objects, commands::ResizeType::Fades, edge, ticks);
}

OperationReport
set_clips_color (
  OperationContext                               &ctx,
  std::span<structure::arrangement::Clip * const> clips,
  std::optional<utils::Color>                     color)
{
  const auto objects = arranger_objects_of (clips);
  if (const auto refusal = project_object_list_refusal (ctx, objects, "clips"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  std::vector<structure::arrangement::Clip *> changed;
  changed.reserve (clips.size ());
  for (auto * clip : clips)
    {
      auto * color_obj = clip->color ();
      assert (color_obj != nullptr);
      const auto stored = color_obj->stored_color ();
      const bool differs =
        color.has_value ()
          ? (!stored.has_value () || !stored->is_same (*color))
          : stored.has_value ();
      if (differs)
        {
          changed.push_back (clip);
        }
    }
  if (changed.empty ())
    {
      return ctx.applied ();
    }

  auto &env = ctx.environment ();
  auto &registry = env.project_object_registry ();
  auto  edits =
    changed | std::views::transform ([&] (structure::arrangement::Clip * clip) {
      return std::make_unique<commands::ChangeArrangerObjectColorCommand> (
        *clip, registry, color);
    })
    | std::ranges::to<std::vector> ();

  undo::UndoStack::ScopedMacro macro (
    env.undo_stack (),
    color.has_value ()
      ? QObject::tr (
          "Set Color of %n Clip(s)", "", static_cast<int> (changed.size ()))
      : QObject::tr (
          "Reset Color of %n Clip(s)", "", static_cast<int> (changed.size ())));
  for (auto &&[edit, clip] : std::views::zip (edits, changed))
    {
      if (!ctx.push_command (std::move (edit)))
        {
          break;
        }
      ctx.note_affected (
        uuid_to_string (*clip), std::string (kind_of (clip->type ())));
    }
  return ctx.applied ();
}

OperationReport
set_clips_timebase (
  OperationContext                               &ctx,
  std::span<structure::arrangement::Clip * const> clips,
  std::optional<dsp::Timebase>                    timebase)
{
  const auto objects = arranger_objects_of (clips);
  if (const auto refusal = project_object_list_refusal (ctx, objects, "clips"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  std::vector<structure::arrangement::Clip *> changed;
  changed.reserve (clips.size ());
  for (auto * clip : clips)
    {
      auto * provider = clip->timebaseProvider ();
      assert (provider != nullptr);
      if (provider->overrideValue () != timebase)
        {
          changed.push_back (clip);
        }
    }
  if (changed.empty ())
    {
      return ctx.applied ();
    }

  auto &env = ctx.environment ();
  auto &registry = env.project_object_registry ();
  auto  edits =
    changed | std::views::transform ([&] (structure::arrangement::Clip * clip) {
      return std::make_unique<commands::ChangeTimebaseOverrideCommand> (
        *clip, *clip->timebaseProvider (), registry, timebase);
    })
    | std::ranges::to<std::vector> ();

  undo::UndoStack::ScopedMacro macro (
    env.undo_stack (),
    timebase.has_value ()
      ? QObject::tr (
          "Set Timebase Override on %n Clip(s)", "",
          static_cast<int> (changed.size ()))
      : QObject::tr (
          "Clear Timebase Override on %n Clip(s)", "",
          static_cast<int> (changed.size ())));
  for (auto &&[edit, clip] : std::views::zip (edits, changed))
    {
      if (!ctx.push_command (std::move (edit)))
        {
          break;
        }
      ctx.note_affected (
        uuid_to_string (*clip), std::string (kind_of (clip->type ())));
    }
  return ctx.applied ();
}

OperationReport
set_audio_clips_timestretch_mode (
  OperationContext                                    &ctx,
  std::span<structure::arrangement::AudioClip * const> clips,
  dsp::StretchOptions::Algorithm                       mode)
{
  if (mode == dsp::StretchOptions::Algorithm::Repitch)
    {
      return ctx.refused (
        utils::RefusalKind::Unsupported,
        "Repitch timestretch mode is not supported yet");
    }
  const auto objects = arranger_objects_of (clips);
  if (const auto refusal = project_object_list_refusal (ctx, objects, "clips"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  std::vector<structure::arrangement::AudioClip *> changed;
  changed.reserve (clips.size ());
  for (auto * clip : clips)
    {
      if (clip->stretchAlgorithm () != mode)
        {
          changed.push_back (clip);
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
    | std::views::transform ([&] (structure::arrangement::AudioClip * clip) {
        return std::make_unique<
          commands::ChangeUuidIdentifiableObjectPropertyCommand> (
          *clip, registry, QStringLiteral ("stretchAlgorithm"),
          QVariant::fromValue (mode),
          commands::Command::EngineRequirement::None);
      })
    | std::ranges::to<std::vector> ();

  undo::UndoStack::ScopedMacro macro (
    env.undo_stack (),
    QObject::tr (
      "Set Timestretch Mode on %n Clip(s)", "",
      static_cast<int> (changed.size ())));
  for (auto &&[edit, clip] : std::views::zip (edits, changed))
    {
      if (!ctx.push_command (std::move (edit)))
        {
          break;
        }
      ctx.note_affected (
        uuid_to_string (*clip), std::string (kind_of (clip->type ())));
    }
  return ctx.applied ();
}

namespace
{

/** A built command and, when it changes an object, a reference to it. */
struct PendingPropertyEdit
{
  std::unique_ptr<commands::Command> command;
  std::optional<ObjectRef>           affected;
};

/**
 * Pushes @p edits and returns the applied report. Several edits form
 * one undo step named @p macro_text. One edit is pushed on its own, so
 * it merges with an edit of the same property of the same object that
 * follows within a second. The report lists each object a pushed edit
 * changed, once. The loop stops at the first refused push, which the
 * dispatcher turns into an error report.
 */
OperationReport
push_property_edits (
  OperationContext                &ctx,
  std::vector<PendingPropertyEdit> edits,
  const QString                   &macro_text)
{
  if (edits.empty ())
    {
      return ctx.applied ();
    }
  std::optional<undo::UndoStack::ScopedMacro> macro;
  if (edits.size () > 1)
    {
      macro.emplace (ctx.environment ().undo_stack (), macro_text);
    }
  std::vector<ObjectRef> affected;
  for (PendingPropertyEdit &edit : edits)
    {
      if (!ctx.push_command (std::move (edit.command)))
        {
          break;
        }
      if (
        edit.affected.has_value ()
        && !std::ranges::contains (affected, *edit.affected))
        {
          affected.push_back (std::move (*edit.affected));
        }
    }
  for (ObjectRef &ref : affected)
    {
      ctx.note_affected (std::move (ref.uuid), std::move (ref.kind));
    }
  return ctx.applied ();
}

/**
 * The command that sets the property @p name of @p target to @p
 * value, keeping @p owner alive while the command is on the undo
 * stack, with @p text as the text of its undo step.
 */
std::unique_ptr<commands::ChangeUuidIdentifiableObjectPropertyCommand>
object_property_edit (
  OperationContext                    &ctx,
  utils::UuidIdentifiableObject       &owner,
  QObject                             &target,
  const QString                       &name,
  QVariant                             value,
  commands::Command::EngineRequirement engine_requirement,
  const QString                       &text)
{
  return std::make_unique<commands::ChangeUuidIdentifiableObjectPropertyCommand> (
    owner, target, ctx.environment ().project_object_registry (), name,
    std::move (value), engine_requirement, text);
}

/** The reference of @p object that the reports of the operations
 * carry under the kind @p kind. */
ObjectRef
reference_of (
  const structure::arrangement::ArrangerObject &object,
  std::string_view                              kind)
{
  return ObjectRef{
    .uuid = uuid_to_string (object), .kind = std::string (kind)
  };
}

/**
 * The InvalidState refusal of @p object when no owner of the project
 * holds it, or no value.
 */
std::optional<Refusal>
unowned_refusal_of (
  OperationContext                       &ctx,
  structure::arrangement::ArrangerObject &object)
{
  return project_object_list_refusal (ctx, std::array{ &object }, "object");
}

/** The InvalidParameter refusal of a call that gives neither of its
 * two optional parameters. */
Refusal
neither_given_refusal (std::string_view first, std::string_view second)
{
  return Refusal{
    .kind = utils::RefusalKind::InvalidParameter,
    .reason = fmt::format ("at least one of {} or {} is required", first, second)
  };
}

/**
 * The edit that sets the property @p name of the curve options @p
 * opts to @p value, with the reference of @p owner, the clip or
 * automation point that carries @p opts.
 */
PendingPropertyEdit
curve_edit (
  OperationContext                       &ctx,
  structure::arrangement::ArrangerObject &owner,
  dsp::CurveOptionsQmlAdapter            &opts,
  const QString                          &name,
  QVariant                                value,
  const QString                          &text,
  std::string_view                        kind)
{
  return PendingPropertyEdit{
    .command = object_property_edit (
      ctx, owner, opts, name, std::move (value),
      commands::Command::EngineRequirement::None, text),
    .affected = reference_of (owner, kind)
  };
}

/**
 * Appends to @p edits the edits that set @p algorithm and @p
 * curviness on @p opts, for the values the call gives that differ from
 * the current ones.
 */
void
append_curve_edits (
  OperationContext                           &ctx,
  structure::arrangement::ArrangerObject     &owner,
  dsp::CurveOptionsQmlAdapter                &opts,
  std::optional<dsp::CurveOptions::Algorithm> algorithm,
  std::optional<double>                       curviness,
  const QString                              &text,
  std::string_view                            kind,
  std::vector<PendingPropertyEdit>           &edits)
{
  if (algorithm.has_value () && opts.algorithm () != *algorithm)
    {
      edits.push_back (curve_edit (
        ctx, owner, opts, QStringLiteral ("algorithm"),
        QVariant::fromValue (*algorithm), text, kind));
    }
  if (curviness.has_value () && !qFuzzyCompare (opts.curviness (), *curviness))
    {
      edits.push_back (curve_edit (
        ctx, owner, opts, QStringLiteral ("curviness"), *curviness, text, kind));
    }
}

/**
 * The InvalidParameter refusal of a curve edit that gives neither an
 * algorithm nor a curviness.
 */
std::optional<Refusal>
no_curve_value_refusal (
  std::optional<dsp::CurveOptions::Algorithm> algorithm,
  std::optional<double>                       curviness)
{
  if (algorithm.has_value () || curviness.has_value ())
    {
      return std::nullopt;
    }
  return neither_given_refusal ("curve_algorithm", "curviness");
}

} // namespace

std::optional<Refusal>
time_signature_denominator_refusal (int denominator)
{
  if ((denominator & (denominator - 1)) == 0)
    {
      return std::nullopt;
    }
  return Refusal{
    .kind = utils::RefusalKind::InvalidParameter,
    .reason = "denominator must be a power of two from 1 to 128"
  };
}

OperationReport
set_base_bpm (OperationContext &ctx, double bpm)
{
  auto &tempo_map = ctx.environment ().tempo_map ();
  if (qFuzzyCompare (tempo_map.baseBpm (), bpm))
    {
      return ctx.applied ();
    }
  std::vector<PendingPropertyEdit> edits;
  edits.push_back (
    { .command = std::make_unique<commands::ChangeQObjectPropertyCommand> (
        tempo_map, QStringLiteral ("baseBpm"), bpm,
        commands::Command::EngineRequirement::PauseProcessing,
        QObject::tr ("Change Base Tempo")),
      .affected = std::nullopt });
  return push_property_edits (ctx, std::move (edits), {});
}

OperationReport
set_base_time_signature (
  OperationContext  &ctx,
  std::optional<int> numerator,
  std::optional<int> denominator)
{
  if (!numerator.has_value () && !denominator.has_value ())
    {
      const auto refusal = neither_given_refusal ("numerator", "denominator");
      return ctx.refused (refusal.kind, refusal.reason);
    }
  if (denominator.has_value ())
    {
      if (auto refusal = time_signature_denominator_refusal (*denominator))
        {
          return ctx.refused (refusal->kind, refusal->reason);
        }
    }

  auto      &tempo_map = ctx.environment ().tempo_map ();
  const auto text = QObject::tr ("Change Base Time Signature");
  const auto pause = commands::Command::EngineRequirement::PauseProcessing;
  std::vector<PendingPropertyEdit> edits;
  if (
    numerator.has_value ()
    && *numerator != tempo_map.baseTimeSignatureNumerator ())
    {
      edits.push_back (
        { .command = std::make_unique<commands::ChangeQObjectPropertyCommand> (
            tempo_map, QStringLiteral ("baseTimeSignatureNumerator"),
            *numerator, pause, text),
          .affected = std::nullopt });
    }
  if (
    denominator.has_value ()
    && *denominator != tempo_map.baseTimeSignatureDenominator ())
    {
      edits.push_back (
        { .command = std::make_unique<commands::ChangeQObjectPropertyCommand> (
            tempo_map, QStringLiteral ("baseTimeSignatureDenominator"),
            *denominator, pause, text),
          .affected = std::nullopt });
    }
  return push_property_edits (ctx, std::move (edits), text);
}

OperationReport
set_tempo (
  OperationContext                    &ctx,
  structure::arrangement::TempoObject &tempo_event,
  double                               bpm)
{
  if (auto refusal = unowned_refusal_of (ctx, tempo_event))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  if (qFuzzyCompare (tempo_event.tempo (), bpm))
    {
      return ctx.applied ();
    }
  std::vector<PendingPropertyEdit> edits;
  edits.push_back (
    { .command = object_property_edit (
        ctx, tempo_event, tempo_event, QStringLiteral ("tempo"), bpm,
        commands::Command::EngineRequirement::PauseProcessing,
        QObject::tr ("Change Tempo")),
      .affected = reference_of (tempo_event, kinds::tempo) });
  return push_property_edits (ctx, std::move (edits), {});
}

OperationReport
set_tempo_curve (
  OperationContext                    &ctx,
  structure::arrangement::TempoObject &tempo_event,
  dsp::TempoEventWrapper::CurveType    curve)
{
  if (auto refusal = unowned_refusal_of (ctx, tempo_event))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  if (tempo_event.curve () == curve)
    {
      return ctx.applied ();
    }
  std::vector<PendingPropertyEdit> edits;
  edits.push_back (
    { .command = object_property_edit (
        ctx, tempo_event, tempo_event, QStringLiteral ("curve"),
        QVariant::fromValue (curve),
        commands::Command::EngineRequirement::PauseProcessing,
        QObject::tr ("Change Tempo Curve")),
      .affected = reference_of (tempo_event, kinds::tempo) });
  return push_property_edits (ctx, std::move (edits), {});
}

OperationReport
set_time_signature (
  OperationContext                            &ctx,
  structure::arrangement::TimeSignatureObject &event,
  std::optional<int>                           numerator,
  std::optional<int>                           denominator)
{
  if (!numerator.has_value () && !denominator.has_value ())
    {
      const auto refusal = neither_given_refusal ("numerator", "denominator");
      return ctx.refused (refusal.kind, refusal.reason);
    }
  if (auto refusal = unowned_refusal_of (ctx, event))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  if (denominator.has_value ())
    {
      if (auto invalid = time_signature_denominator_refusal (*denominator))
        {
          return ctx.refused (invalid->kind, invalid->reason);
        }
    }

  const auto text = QObject::tr ("Change Time Signature");
  const auto pause = commands::Command::EngineRequirement::PauseProcessing;
  std::vector<PendingPropertyEdit> edits;
  if (numerator.has_value () && *numerator != event.numerator ())
    {
      edits.push_back (
        { .command = object_property_edit (
            ctx, event, event, QStringLiteral ("numerator"), *numerator, pause,
            text),
          .affected = reference_of (event, kinds::time_signature) });
    }
  if (denominator.has_value () && *denominator != event.denominator ())
    {
      edits.push_back (
        { .command = object_property_edit (
            ctx, event, event, QStringLiteral ("denominator"), *denominator,
            pause, text),
          .affected = reference_of (event, kinds::time_signature) });
    }
  return push_property_edits (ctx, std::move (edits), text);
}

OperationReport
set_scale_root_key (
  OperationContext                    &ctx,
  structure::arrangement::ScaleObject &scale_object,
  dsp::MusicalNote                     root_key)
{
  if (auto refusal = unowned_refusal_of (ctx, scale_object))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  auto * scale = scale_object.scale ();
  assert (scale != nullptr);
  if (scale->rootKey () == root_key)
    {
      return ctx.applied ();
    }
  std::vector<PendingPropertyEdit> edits;
  edits.push_back (
    { .command = object_property_edit (
        ctx, scale_object, *scale, QStringLiteral ("rootKey"),
        QVariant::fromValue (root_key),
        commands::Command::EngineRequirement::None, QObject::tr ("Edit Scale")),
      .affected = reference_of (scale_object, kinds::scale) });
  return push_property_edits (ctx, std::move (edits), {});
}

OperationReport
set_scale_type (
  OperationContext                    &ctx,
  structure::arrangement::ScaleObject &scale_object,
  dsp::MusicalScale::ScaleType         scale_type)
{
  if (auto refusal = unowned_refusal_of (ctx, scale_object))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  auto * scale = scale_object.scale ();
  assert (scale != nullptr);
  if (scale->scaleType () == scale_type)
    {
      return ctx.applied ();
    }
  std::vector<PendingPropertyEdit> edits;
  edits.push_back (
    { .command = object_property_edit (
        ctx, scale_object, *scale, QStringLiteral ("scaleType"),
        QVariant::fromValue (scale_type),
        commands::Command::EngineRequirement::None, QObject::tr ("Edit Scale")),
      .affected = reference_of (scale_object, kinds::scale) });
  return push_property_edits (ctx, std::move (edits), {});
}

OperationReport
set_fade_curves (
  OperationContext                                    &ctx,
  std::span<structure::arrangement::AudioClip * const> clips,
  ResizeEdge                                           edge,
  std::optional<dsp::CurveOptions::Algorithm>          algorithm,
  std::optional<double>                                curviness)
{
  if (auto refusal = no_curve_value_refusal (algorithm, curviness))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  const auto objects = arranger_objects_of (clips);
  if (const auto refusal = project_object_list_refusal (ctx, objects, "clips"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  const bool fade_in = edge == ResizeEdge::Start;
  const auto text =
    fade_in
      ? QObject::tr ("Change Fade-in Curve")
      : QObject::tr ("Change Fade-out Curve");
  std::vector<PendingPropertyEdit> edits;
  for (auto * clip : clips)
    {
      auto * opts =
        fade_in
          ? clip->fadeRange ()->fadeInCurveOpts ()
          : clip->fadeRange ()->fadeOutCurveOpts ();
      assert (opts != nullptr);
      append_curve_edits (
        ctx, *clip, *opts, algorithm, curviness, text, kinds::audio_clip, edits);
    }
  return push_property_edits (ctx, std::move (edits), text);
}

OperationReport
set_automation_curves (
  OperationContext                                          &ctx,
  std::span<structure::arrangement::AutomationPoint * const> points,
  std::optional<dsp::CurveOptions::Algorithm>                algorithm,
  std::optional<double>                                      curviness)
{
  if (auto refusal = no_curve_value_refusal (algorithm, curviness))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  const auto objects = arranger_objects_of (points);
  if (const auto refusal = project_object_list_refusal (ctx, objects, "points"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  const auto text = QObject::tr ("Change Automation Curve");
  std::vector<PendingPropertyEdit> edits;
  for (auto * point : points)
    {
      auto * opts = point->curveOpts ();
      assert (opts != nullptr);
      append_curve_edits (
        ctx, *point, *opts, algorithm, curviness, text, kinds::automation_point,
        edits);
    }
  return push_property_edits (ctx, std::move (edits), text);
}

namespace
{

std::optional<Refusal>
clip_owner_refusal (
  OperationContext                   &ctx,
  const structure::arrangement::Clip &clip)
{
  if (!has_project_owner (ctx, clip))
    {
      return Refusal{
        .kind = utils::RefusalKind::InvalidState,
        .reason = fmt::format ("the {} has no owner", name_of (clip)),
      };
    }
  return std::nullopt;
}

bool
audio_clip_has_audio (const structure::arrangement::AudioClip &clip)
{
  const auto sources = clip.structure::arrangement::ArrangerObjectOwner<
    structure::arrangement::AudioSourceObject>::get_children_view ();
  if (sources.empty ())
    return false;
  const auto * file_source =
    sources.front ()->audio_source_ref ().get_object_as<dsp::FileAudioSource> ();
  return file_source != nullptr
         && file_source->get_num_frames () > units::samples (0);
}

std::optional<Refusal>
audio_transform_index_refusal (
  int              index,
  std::size_t      count,
  std::string_view label)
{
  if (index >= 0 && static_cast<std::size_t> (index) < count)
    {
      return std::nullopt;
    }
  return Refusal{
    .kind = utils::RefusalKind::OutOfRange,
    .reason = fmt::format (
      "{} {} is out of range (clip has {} transform {})", label, index, count,
      count == 1 ? "entry" : "entries"),
  };
}

void
push_audio_transform_entries (
  OperationContext                                         &ctx,
  structure::arrangement::AudioClip                        &clip,
  std::vector<structure::arrangement::AudioFunction::Entry> entries,
  const QString                                            &text)
{
  auto &registry = ctx.environment ().project_object_registry ();
  if (
    ctx.push_command (
      std::make_unique<commands::SetAudioClipTransformsCommand> (
        structure::arrangement::ArrangerObjectUuidReference (
          clip.get_uuid (), registry),
        std::move (entries), text)))
    {
      ctx.note_affected (uuid_to_string (clip), std::string (kinds::audio_clip));
    }
}

OperationReport
apply_clip_loop_points (
  OperationContext             &ctx,
  structure::arrangement::Clip &clip,
  dsp::ContentTick              target_clip_start,
  dsp::ContentTick              target_loop_start,
  dsp::ContentTick              target_loop_end,
  QString                       command_text)
{
  const auto min_loop_end =
    (std::max) (target_clip_start, target_loop_start)
    + dsp::ContentTick{ units::ticks (1.0) };
  if (target_loop_end < min_loop_end)
    {
      return OperationContext::refused (
        utils::RefusalKind::OutOfRange,
        fmt::format (
          "loop_end_ticks ({}) must be at least 1 tick after "
          "clip_start_ticks ({}) and loop_start_ticks ({})",
          target_loop_end.asDouble (), target_clip_start.asDouble (),
          target_loop_start.asDouble ()));
    }

  const auto before = commands::SetClipLoopPointsCommand::snapshot_of (clip);
  const commands::SetClipLoopPointsCommand::Snapshot target{
    .clip_start = target_clip_start,
    .loop_start = target_loop_start,
    .loop_end = target_loop_end,
    .track_bounds = commands::SetClipLoopPointsCommand::is_default_range (
      clip, target_clip_start, target_loop_start, target_loop_end),
  };
  if (target == before)
    {
      return OperationContext::applied ();
    }

  auto &registry = ctx.environment ().project_object_registry ();
  if (
    ctx.push_command (
      std::make_unique<commands::SetClipLoopPointsCommand> (
        utils::TypedUuidReference<structure::arrangement::Clip>{
          clip.get_uuid (), registry },
        target_clip_start, target_loop_start, target_loop_end,
        std::move (command_text))))
    {
      ctx.note_affected (
        uuid_to_string (clip), std::string (kind_of (clip.type ())));
    }
  return OperationContext::applied ();
}

} // namespace

OperationReport
set_clip_loop_points (
  OperationContext               &ctx,
  structure::arrangement::Clip   &clip,
  std::optional<dsp::ContentTick> clip_start,
  std::optional<dsp::ContentTick> loop_start,
  std::optional<dsp::ContentTick> loop_end)
{
  if (
    !clip_start.has_value () && !loop_start.has_value ()
    && !loop_end.has_value ())
    {
      return OperationContext::refused (
        utils::RefusalKind::InvalidParameter,
        "at least one of clip_start_ticks, loop_start_ticks or loop_end_ticks "
        "is required");
    }
  if (const auto refusal = clip_owner_refusal (ctx, clip))
    {
      return OperationContext::refused (refusal->kind, refusal->reason);
    }
  const auto before = commands::SetClipLoopPointsCommand::snapshot_of (clip);
  return apply_clip_loop_points (
    ctx, clip, clip_start.value_or (before.clip_start),
    loop_start.value_or (before.loop_start), loop_end.value_or (before.loop_end),
    QObject::tr ("Change Clip Loop Points"));
}

OperationReport
reset_clip_loop_points (OperationContext &ctx, structure::arrangement::Clip &clip)
{
  if (const auto refusal = clip_owner_refusal (ctx, clip))
    {
      return OperationContext::refused (refusal->kind, refusal->reason);
    }
  const auto zero = dsp::ContentTick{ units::ticks (0.0) };
  return apply_clip_loop_points (
    ctx, clip, zero, zero, clip.length ()->asTick (),
    QObject::tr ("Reset Clip Loop Points"));
}

OperationReport
add_audio_transform (
  OperationContext                           &ctx,
  structure::arrangement::AudioClip          &clip,
  structure::arrangement::AudioFunction::Kind transform,
  std::optional<ContentTickRange>             range)
{
  namespace AudioFunction = structure::arrangement::AudioFunction;

  if (const auto refusal = clip_owner_refusal (ctx, clip))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  if (!audio_clip_has_audio (clip))
    {
      return ctx.refused (
        utils::RefusalKind::InvalidState, "the audio clip has no audio");
    }

  const auto source_length = clip.source_length_ticks ();
  if (range.has_value () && range->start >= source_length)
    {
      return ctx.refused (
        utils::RefusalKind::OutOfRange,
        fmt::format (
          "range start {} is at or past the audio source length {}",
          range->start.asDouble (), source_length.asDouble ()));
    }
  const auto resolved_range =
    range.has_value ()
      ? *range
      : ContentTickRange{
          .start = dsp::ContentTick{ units::ticks (0.0) },
          .end = source_length,
        };
  const auto range_start = resolved_range.start;
  const auto range_end = resolved_range.end;

  try
    {
      std::visit (
        [&] (auto &kind) {
          using K = std::decay_t<decltype (kind)>;
          if constexpr (
            std::same_as<K, AudioFunction::NormalizePeak>
            || std::same_as<K, AudioFunction::NormalizeRms>)
            {
              kind.gain = AudioFunction::normalize_gain (
                clip, range_start, range_end,
                std::same_as<K, AudioFunction::NormalizeRms>);
            }
        },
        transform);
    }
  catch (const std::exception &e)
    {
      const auto reason = utils::format_exception (e);
      z_error ("Analyzing audio clip {} failed: {}", clip.get_uuid (), reason);
      return ctx.error (
        fmt::format ("failed to analyze clip audio: {}", reason));
    }

  AudioFunction::Entry entry{
    .start = range_start,
    .end = range_end,
    .kind = std::move (transform),
  };
  auto after_entries =
    clip.transform_entries () | std::ranges::to<std::vector> ();
  const auto index = after_entries.size ();
  after_entries.push_back (entry);

  const QString text =
    QObject::tr ("Apply %1")
      .arg (AudioFunction::label (entry, true).to_qstring ());
  push_audio_transform_entries (ctx, clip, std::move (after_entries), text);

  return ctx.applied (
    {
      { "index", index                                  },
      { "entry", describe_audio_transform_entry (entry) },
  });
}

OperationReport
move_audio_transform (
  OperationContext                  &ctx,
  structure::arrangement::AudioClip &clip,
  int                                from_index,
  int                                to_index)
{
  if (const auto refusal = clip_owner_refusal (ctx, clip))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  const auto current = clip.transform_entries ();
  if (
    const auto refusal =
      audio_transform_index_refusal (from_index, current.size (), "from_index"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  if (
    const auto refusal =
      audio_transform_index_refusal (to_index, current.size (), "to_index"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  if (from_index == to_index)
    {
      return ctx.applied ();
    }

  auto entries = current | std::ranges::to<std::vector> ();
  auto entry = std::move (entries[static_cast<std::size_t> (from_index)]);
  entries.erase (std::ranges::next (entries.begin (), from_index));
  entries.insert (
    std::ranges::next (entries.begin (), to_index), std::move (entry));

  push_audio_transform_entries (
    ctx, clip, std::move (entries), QObject::tr ("Reorder Transform Entries"));
  return ctx.applied ();
}

OperationReport
remove_audio_transform (
  OperationContext                  &ctx,
  structure::arrangement::AudioClip &clip,
  int                                index)
{
  namespace AudioFunction = structure::arrangement::AudioFunction;

  if (const auto refusal = clip_owner_refusal (ctx, clip))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  const auto current = clip.transform_entries ();
  if (
    const auto refusal =
      audio_transform_index_refusal (index, current.size (), "index"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }

  const auto text =
    QObject::tr ("Remove %1")
      .arg (
        AudioFunction::label (current[static_cast<std::size_t> (index)], true)
          .to_qstring ());
  auto entries = current | std::ranges::to<std::vector> ();
  entries.erase (std::ranges::next (entries.begin (), index));

  push_audio_transform_entries (ctx, clip, std::move (entries), text);
  return ctx.applied ();
}

OperationReport
set_audio_transform_enabled (
  OperationContext                  &ctx,
  structure::arrangement::AudioClip &clip,
  int                                index,
  bool                               enabled)
{
  namespace AudioFunction = structure::arrangement::AudioFunction;

  if (const auto refusal = clip_owner_refusal (ctx, clip))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  const auto current = clip.transform_entries ();
  if (
    const auto refusal =
      audio_transform_index_refusal (index, current.size (), "index"))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  const auto idx = static_cast<std::size_t> (index);
  if (current[idx].enabled == enabled)
    {
      return ctx.applied ();
    }

  const auto text =
    (enabled ? QObject::tr ("Enable %1") : QObject::tr ("Bypass %1"))
      .arg (AudioFunction::label (current[idx], true).to_qstring ());
  auto entries = current | std::ranges::to<std::vector> ();
  entries[idx].enabled = enabled;

  push_audio_transform_entries (ctx, clip, std::move (entries), text);
  return ctx.applied ();
}

OperationReport
bake_audio_clip (OperationContext &ctx, structure::arrangement::AudioClip &clip)
{
  namespace AudioFunction = structure::arrangement::AudioFunction;

  if (const auto refusal = clip_owner_refusal (ctx, clip))
    {
      return ctx.refused (refusal->kind, refusal->reason);
    }
  if (!audio_clip_has_audio (clip))
    {
      return ctx.refused (
        utils::RefusalKind::InvalidState, "the audio clip has no audio");
    }
  const auto entries = clip.transform_entries ();
  if (entries.empty ())
    {
      return ctx.refused (
        utils::RefusalKind::InvalidState,
        "the audio clip has no transform entries");
    }
  const bool has_enabled = std::ranges::any_of (
    entries, [] (const AudioFunction::Entry &entry) { return entry.enabled; });
  if (!has_enabled)
    {
      return ctx.refused (
        utils::RefusalKind::InvalidState,
        "the audio clip has no enabled transform entries");
    }

  auto &registry = ctx.environment ().project_object_registry ();
  auto  baked =
    [&] -> std::expected<dsp::FileAudioSourceUuidReference, std::string> {
    try
      {
        return AudioFunction::bake_audio_clip (clip, registry);
      }
    catch (const std::exception &e)
      {
        return std::unexpected (utils::format_exception (e));
      }
  }();
  if (!baked.has_value ())
    {
      z_error (
        "Baking audio clip {} failed: {}", clip.get_uuid (), baked.error ());
      return ctx.error (fmt::format ("baking audio failed: {}", baked.error ()));
    }
  if (!baked->has_value ())
    {
      return ctx.error ("baking audio failed");
    }

  if (
    ctx.push_command (
      std::make_unique<commands::BakeAudioClipCommand> (
        structure::arrangement::ArrangerObjectUuidReference (
          clip.get_uuid (), registry),
        std::move (*baked), QObject::tr ("Bake Transform Entries"))))
    {
      ctx.note_affected (uuid_to_string (clip), std::string (kinds::audio_clip));
    }
  return ctx.applied ();
}

} // namespace zrythm::operations::detail

namespace zrythm::operations
{

std::vector<Operation>
make_arranger_object_operations ()
{
  return {
    Operation{ marker_add_operation () },
    Operation{ tempo_add_operation () },
    Operation{ tempo_add_time_signature_operation () },
    Operation{ tempo_set_base_bpm_operation () },
    Operation{ tempo_set_base_time_signature_operation () },
    Operation{ tempo_set_tempo_operation () },
    Operation{ tempo_set_curve_operation () },
    Operation{ tempo_set_time_signature_operation () },
    Operation{ clip_add_midi_operation () },
    Operation{ clip_add_audio_operation () },
    Operation{ clip_add_chord_operation () },
    Operation{ clip_add_automation_operation () },
    Operation{ clip_resize_loop_operation () },
    Operation{ clip_resize_fade_operation () },
    Operation{ clip_set_fade_curve_operation () },
    Operation{ clip_set_color_operation () },
    Operation{ clip_unset_color_operation () },
    Operation{ clip_set_timebase_operation () },
    Operation{ clip_clear_timebase_operation () },
    Operation{ clip_set_timestretch_mode_operation () },
    Operation{ clip_set_loop_points_operation () },
    Operation{ clip_reset_loop_points_operation () },
    Operation{ clip_add_audio_transform_operation () },
    Operation{ clip_move_audio_transform_operation () },
    Operation{ clip_remove_audio_transform_operation () },
    Operation{ clip_set_audio_transform_enabled_operation () },
    Operation{ clip_bake_audio_operation () },
    Operation{ clip_split_contents_operation () },
    Operation{ clip_paste_contents_operation () },
    Operation{ scale_add_operation () },
    Operation{ scale_set_root_key_operation () },
    Operation{ scale_set_scale_type_operation () },
    Operation{ note_add_operation () },
    Operation{ note_transpose_operation () },
    Operation{ note_shift_velocities_operation () },
    Operation{ note_ramp_velocities_operation () },
    Operation{ automation_add_point_operation () },
    Operation{ automation_shift_values_operation () },
    Operation{ automation_set_curve_operation () },
    Operation{ automation_apply_function_operation () },
    Operation{ chord_add_operation () },
    Operation{ chord_set_descriptor_operation () },
    Operation{ midi_add_control_event_operation () },
    Operation{ midi_apply_function_operation () },
  };
}

} // namespace zrythm::operations
