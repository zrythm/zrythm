// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <concepts>
#include <filesystem>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "commands/change_arranger_object_color_command.h"
#include "commands/change_timebase_override_command.h"
#include "commands/change_uuid_identifiable_object_property_command.h"
#include "commands/move_arranger_objects_command.h"
#include "commands/resize_arranger_objects_command.h"
#include "dsp/midi_file.h"
#include "dsp/timebase.h"
#include "dsp/timestretch_engine.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/scenes/scene.h"
#include "undo/undo_stack.h"
#include "utils/color.h"
#include "utils/units.h"

#include <QObject>
#include <QString>
#include <QVariant>

#include "operations/arranger_object_operations.h"
#include "operations/arranger_operations.h"
#include <fmt/format.h>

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
    Operation{ clip_add_midi_operation () },
    Operation{ clip_add_audio_operation () },
    Operation{ clip_add_chord_operation () },
    Operation{ clip_add_automation_operation () },
    Operation{ clip_resize_loop_operation () },
    Operation{ clip_resize_fade_operation () },
    Operation{ clip_set_color_operation () },
    Operation{ clip_unset_color_operation () },
    Operation{ clip_set_timebase_operation () },
    Operation{ clip_clear_timebase_operation () },
    Operation{ clip_set_timestretch_mode_operation () },
    Operation{ clip_split_contents_operation () },
    Operation{ clip_paste_contents_operation () },
    Operation{ scale_add_operation () },
    Operation{ note_add_operation () },
    Operation{ note_transpose_operation () },
    Operation{ automation_add_point_operation () },
    Operation{ automation_shift_values_operation () },
    Operation{ chord_add_operation () },
    Operation{ chord_set_descriptor_operation () },
    Operation{ midi_add_control_event_operation () },
  };
}

} // namespace zrythm::operations
