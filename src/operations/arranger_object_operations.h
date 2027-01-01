// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <expected>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "commands/add_arranger_object_command.h"
#include "commands/add_clip_to_clip_slot_command.h"
#include "commands/arranger_object_owner_ref.h"
#include "commands/edit_chord_object_command.h"
#include "dsp/chord_descriptor.h"
#include "dsp/midi_file.h"
#include "dsp/musical_scale.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/tick_types.h"
#include "dsp/timebase.h"
#include "dsp/timestretch_engine.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_factory.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/automation_function.h"
#include "structure/arrangement/midi_function.h"
#include "structure/scenes/clip_slot.h"
#include "structure/tracks/automation_track.h"
#include "structure/tracks/chord_track.h"
#include "structure/tracks/marker_track.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_lane.h"
#include "undo/undo_stack.h"
#include "utils/color.h"
#include "utils/exceptions.h"
#include "utils/refusal.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QUuid>

#include "operations/arranger_object_kinds.h"
#include "operations/arranger_operations.h"
#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"
#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <type_safe/strong_typedef.hpp>

namespace zrythm::structure::scenes
{
class SceneList;
}

namespace zrythm::operations
{

namespace detail
{

using operations::ContentTicksParam;
using operations::TimelineTicksParam;

/**
 * The keys under which the reports of the operations on arranger
 * objects carry the UUID of the object each created or changed. Each
 * key is the kind of the object.
 */
namespace result_keys
{
inline constexpr std::string_view marker = kinds::marker;
inline constexpr std::string_view tempo = kinds::tempo;
inline constexpr std::string_view time_signature = kinds::time_signature;
inline constexpr std::string_view midi_clip = kinds::midi_clip;
inline constexpr std::string_view audio_clip = kinds::audio_clip;
inline constexpr std::string_view chord_clip = kinds::chord_clip;
inline constexpr std::string_view automation_clip = kinds::automation_clip;
inline constexpr std::string_view scale = kinds::scale;
inline constexpr std::string_view midi_note = kinds::midi_note;
inline constexpr std::string_view automation_point = kinds::automation_point;
inline constexpr std::string_view chord_object = kinds::chord_object;
inline constexpr std::string_view midi_control_event = kinds::midi_control_event;
} // namespace result_keys

/** The UUID of @p object in the string form of reports. */
[[nodiscard]] inline std::string
uuid_of (const structure::arrangement::ArrangerObjectUuidReference &object)
{
  return uuid_to_string (type_safe::get (object.id ()));
}

/**
 * Pushes the command that attaches @p object to @p owner, and notes
 * @p object as an object the operation changed.
 *
 * @p kind names the type of @p object in reports.
 *
 * @pre @p owner is registered in the project registry and accepts
 * objects of type @p ObjectT.
 */
template <
  structure::arrangement::FinalArrangerObjectSubclass ObjectT,
  typename OwnerT>
void
attach_object (
  OperationContext                                          &ctx,
  OwnerT                                                    &owner,
  const structure::arrangement::ArrangerObjectUuidReference &object,
  std::string_view                                           kind)
{
  if (
    ctx.push_command (
      std::make_unique<commands::AddArrangerObjectCommand<ObjectT>> (
        commands::make_owner_ref (
          owner, ctx.environment ().project_object_registry ()),
        object)))
    {
      ctx.note_affected (uuid_of (object), std::string (kind));
    }
}

/**
 * Builds the applied report of an operation that added @p object.
 *
 * The report carries the UUID of @p object under @p key.
 */
[[nodiscard]] inline OperationReport
added (
  OperationContext                                          &ctx,
  const structure::arrangement::ArrangerObjectUuidReference &object,
  std::string_view                                           key)
{
  return ctx.applied (
    nlohmann::json{
      { std::string (key), uuid_of (object) }
  });
}

/**
 * Names the clip @p clip after @p track.
 *
 * @p automation_track is the automation track the clip belongs to; an
 * automation clip takes its name from the track and the automation
 * track together.
 */
template <structure::arrangement::ClipObject ClipT>
void
name_clip_after_track (
  structure::tracks::Track            &track,
  ClipT                               &clip,
  structure::tracks::AutomationTrack * automation_track = nullptr)
{
  clip.name ()->setName (
    track.generate_name_for_clip (clip, automation_track).to_qstring ());
}

/**
 * Returns when @p path names an existing regular file: NotFound when
 * nothing exists there, InvalidParameter when it is not a regular file
 * or its status cannot be read.
 */
std::expected<void, Refusal>
existing_file (const utils::Utf8String &path);

/**
 * Adds the notes of @p notes to @p clip.
 *
 * @pre @p notes holds at least one note.
 */
void
populate_midi_clip (
  structure::arrangement::ArrangerObjectFactory &factory,
  structure::arrangement::MidiClip              &clip,
  std::span<const dsp::MidiFile::Note>           notes);

/**
 * The largest end position of @p notes, in ticks from the start of
 * their clip.
 *
 * @pre @p notes holds at least one note.
 */
[[nodiscard]] units::precise_tick_t
end_of_last_note (std::span<const dsp::MidiFile::Note> notes);

/**
 * Adds the chord objects of @p chords to @p clip.
 *
 * @pre @p chords holds at least one chord object.
 */
void
populate_chord_clip (
  structure::arrangement::ArrangerObjectFactory &factory,
  structure::arrangement::ChordClip             &clip,
  std::span<const ChordSpec>                     chords);

/**
 * Adds the automation points of @p points to @p clip.
 *
 * @pre @p points holds at least one point.
 */
void
populate_automation_clip (
  structure::arrangement::ArrangerObjectFactory &factory,
  structure::arrangement::AutomationClip        &clip,
  std::span<const AutomationPointSpec>           points);

/**
 * Raises or lowers the pitch of each of @p notes by @p semitones under
 * the contract of note_transpose_operation() and returns the report
 * of the call.
 */
[[nodiscard]] OperationReport
transpose_notes (
  OperationContext                                   &ctx,
  std::span<structure::arrangement::MidiNote * const> notes,
  int                                                 semitones);

/**
 * Adds @p delta to the velocity of each of @p notes, clamping each note
 * independently to [0, 127], under the contract of
 * note_shift_velocities_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
shift_note_velocities (
  OperationContext                                   &ctx,
  std::span<structure::arrangement::MidiNote * const> notes,
  int                                                 delta);

/**
 * Ramps the velocities of @p notes linearly from (@p start_ticks,
 * @p start_velocity) to (@p end_ticks, @p end_velocity) under the contract of
 * note_ramp_velocities_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
ramp_note_velocities (
  OperationContext                                   &ctx,
  std::span<structure::arrangement::MidiNote * const> notes,
  dsp::TimelineTick                                   start_ticks,
  int                                                 start_velocity,
  dsp::TimelineTick                                   end_ticks,
  int                                                 end_velocity);

/**
 * Adds @p delta to the value of each of @p points under the contract
 * of automation_shift_values_operation() and returns the report of
 * the call.
 */
[[nodiscard]] OperationReport
shift_automation_values (
  OperationContext                                          &ctx,
  std::span<structure::arrangement::AutomationPoint * const> points,
  double                                                     delta);

/**
 * Applies @p function to @p points under the contract of
 * automation_apply_function_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
apply_automation_function (
  OperationContext                                          &ctx,
  std::span<structure::arrangement::AutomationPoint * const> points,
  const structure::arrangement::AutomationFunction::Kind    &function);

/**
 * Applies @p function to @p notes under the contract of
 * midi_apply_function_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
apply_midi_function (
  OperationContext                                   &ctx,
  std::span<structure::arrangement::MidiNote * const> notes,
  const structure::arrangement::MidiFunction::Kind   &function);

/**
 * Resizes @p clips under the contract of clip_resize_loop_operation()
 * and returns the report of the call.
 */
[[nodiscard]] OperationReport
resize_clips_keeping_loop (
  OperationContext                               &ctx,
  std::span<structure::arrangement::Clip * const> clips,
  ResizeEdge                                      edge,
  units::precise_tick_t                           ticks);

/**
 * Resizes the fades of @p clips under the contract of
 * clip_resize_fade_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
resize_fades (
  OperationContext                                    &ctx,
  std::span<structure::arrangement::AudioClip * const> clips,
  ResizeEdge                                           edge,
  units::precise_tick_t                                ticks);

/**
 * Sets or clears the custom color of @p clips under the contract of
 * clip_set_color_operation() and clip_unset_color_operation() and
 * returns the report of the call.
 */
[[nodiscard]] OperationReport
set_clips_color (
  OperationContext                               &ctx,
  std::span<structure::arrangement::Clip * const> clips,
  std::optional<utils::Color>                     color);

/**
 * Sets or clears the timebase override of @p clips under the contract
 * of clip_set_timebase_operation() and clip_clear_timebase_operation()
 * and returns the report of the call.
 */
[[nodiscard]] OperationReport
set_clips_timebase (
  OperationContext                               &ctx,
  std::span<structure::arrangement::Clip * const> clips,
  std::optional<dsp::Timebase>                    timebase);

/**
 * Sets the timestretch mode of @p clips under the contract of
 * clip_set_timestretch_mode_operation() and returns the report of the
 * call.
 */
[[nodiscard]] OperationReport
set_audio_clips_timestretch_mode (
  OperationContext                                    &ctx,
  std::span<structure::arrangement::AudioClip * const> clips,
  dsp::StretchOptions::Algorithm                       mode);

/**
 * Sets the loop points of @p clip under the contract of
 * clip_set_loop_points_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
set_clip_loop_points (
  OperationContext               &ctx,
  structure::arrangement::Clip   &clip,
  std::optional<dsp::ContentTick> clip_start,
  std::optional<dsp::ContentTick> loop_start,
  std::optional<dsp::ContentTick> loop_end);

/**
 * Resets the loop points of @p clip to its content bounds under the contract
 * of clip_reset_loop_points_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
reset_clip_loop_points (
  OperationContext             &ctx,
  structure::arrangement::Clip &clip);

/**
 * Sets the base tempo of the tempo map under the contract of
 * tempo_set_base_bpm_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
set_base_bpm (OperationContext &ctx, double bpm);

/**
 * Sets the base time signature of the tempo map under the contract of
 * tempo_set_base_time_signature_operation() and returns the report of
 * the call.
 */
[[nodiscard]] OperationReport
set_base_time_signature (
  OperationContext  &ctx,
  std::optional<int> numerator,
  std::optional<int> denominator);

/**
 * Sets the tempo of @p tempo_event under the contract of
 * tempo_set_tempo_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
set_tempo (
  OperationContext                    &ctx,
  structure::arrangement::TempoObject &tempo_event,
  double                               bpm);

/**
 * Sets the curve of @p tempo_event under the contract of
 * tempo_set_curve_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
set_tempo_curve (
  OperationContext                    &ctx,
  structure::arrangement::TempoObject &tempo_event,
  dsp::TempoEventWrapper::CurveType    curve);

/**
 * Sets the time signature of @p event under the contract of
 * tempo_set_time_signature_operation() and returns the report of the
 * call.
 */
[[nodiscard]] OperationReport
set_time_signature (
  OperationContext                            &ctx,
  structure::arrangement::TimeSignatureObject &event,
  std::optional<int>                           numerator,
  std::optional<int>                           denominator);

/**
 * Sets the root note and the scale type of @p scale_object under the
 * contract of scale_set_operation() and returns the report of the
 * call.
 */
[[nodiscard]] OperationReport
set_scale (
  OperationContext                           &ctx,
  structure::arrangement::ScaleObject        &scale_object,
  std::optional<dsp::MusicalNote>             root_note,
  std::optional<dsp::MusicalScale::ScaleType> scale_type);

/**
 * Sets the fade curves of @p clips at @p edge under the contract of
 * clip_set_fade_curve_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
set_fade_curves (
  OperationContext                                    &ctx,
  std::span<structure::arrangement::AudioClip * const> clips,
  ResizeEdge                                           edge,
  std::optional<dsp::CurveOptions::Algorithm>          algorithm,
  std::optional<double>                                curviness);

/**
 * Sets the curves of @p points under the contract of
 * automation_set_curve_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
set_automation_curves (
  OperationContext                                          &ctx,
  std::span<structure::arrangement::AutomationPoint * const> points,
  std::optional<dsp::CurveOptions::Algorithm>                algorithm,
  std::optional<double>                                      curviness);

/**
 * Appends an audio transform entry to @p clip under the contract of
 * clip_add_audio_transform_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
add_audio_transform (
  OperationContext                           &ctx,
  structure::arrangement::AudioClip          &clip,
  structure::arrangement::AudioFunction::Kind transform,
  std::optional<ContentTickRange>             range);

/**
 * Moves a transform entry on @p clip from @p from_index to @p to_index under
 * the contract of clip_move_audio_transform_operation() and returns the
 * report of the call.
 */
[[nodiscard]] OperationReport
move_audio_transform (
  OperationContext                  &ctx,
  structure::arrangement::AudioClip &clip,
  int                                from_index,
  int                                to_index);

/**
 * Removes the transform entry at @p index from @p clip under the contract of
 * clip_remove_audio_transform_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
remove_audio_transform (
  OperationContext                  &ctx,
  structure::arrangement::AudioClip &clip,
  int                                index);

/**
 * Enables or bypasses the transform entry at @p index on @p clip under the
 * contract of clip_set_audio_transform_enabled_operation() and returns the
 * report of the call.
 */
[[nodiscard]] OperationReport
set_audio_transform_enabled (
  OperationContext                  &ctx,
  structure::arrangement::AudioClip &clip,
  int                                index,
  bool                               enabled);

/**
 * Bakes the enabled transform entries of @p clip into a new audio source
 * under the contract of clip_bake_audio_operation() and returns the report
 * of the call.
 */
[[nodiscard]] OperationReport
bake_audio_clip (OperationContext &ctx, structure::arrangement::AudioClip &clip);

/**
 * Builds a clip of @p ClipT that starts at @p start and lasts @p
 * length, or the default length of the factory when @p length is
 * empty.
 */
template <structure::arrangement::ClipObject ClipT>
[[nodiscard]] structure::arrangement::ArrangerObjectUuidReference
build_clip (
  structure::arrangement::ArrangerObjectFactory &factory,
  units::precise_tick_t                          start,
  const std::optional<units::precise_tick_t>    &length)
{
  auto builder =
    std::move (factory.get_builder<ClipT> ().with_start_ticks (start));
  if (length.has_value ())
    {
      builder.with_end_ticks (start + *length);
    }
  return builder.build_in_registry ();
}

/**
 * The length @p length of the @p what that starts at @p start: no
 * value when @p length is empty, or OutOfRange when the end lies past
 * the largest position a parameter takes.
 */
[[nodiscard]] inline std::expected<std::optional<units::precise_tick_t>, Refusal>
accepted_length (
  units::precise_tick_t                       start,
  const std::optional<units::precise_tick_t> &length,
  std::string_view                            what)
{
  if (!length.has_value ())
    {
      return std::optional<units::precise_tick_t>{};
    }
  const auto end = bounded_end (start, *length, what);
  if (!end.has_value ())
    {
      return std::unexpected (end.error ());
    }
  return length;
}

/**
 * The InvalidParameter refusal of a time signature whose @p
 * denominator is not a power of two, or no value.
 */
[[nodiscard]] std::optional<Refusal>
time_signature_denominator_refusal (int denominator);

/**
 * Returns the lane of @p track where a clip from @p start to @p end
 * on the timeline overlaps no clip: the first such lane in order, or
 * a new lane at the end when every lane has one there. Makes the
 * lanes of the track visible when the lane is not the first.
 *
 * @pre @p track has lanes.
 */
structure::tracks::TrackLane &
free_lane (
  structure::tracks::Track &track,
  dsp::TimelineTick         start,
  dsp::TimelineTick         end);

/**
 * Returns the track of the clip slot @p slot, which @p scenes hold
 * one of per track, or a refusal when no scene holds the slot.
 */
[[nodiscard]] std::expected<structure::tracks::Track *, Refusal>
track_of_clip_slot (
  const structure::scenes::ClipSlot  &slot,
  const structure::scenes::SceneList &scenes);

/**
 * The type of the clips of @p ClipT, as
 * @ref structure::tracks::Track::type_can_have_clip_type names it.
 */
template <structure::arrangement::LaneOwnedObject ClipT>
consteval structure::arrangement::ArrangerObject::Type
clip_type_of ()
{
  using structure::arrangement::ArrangerObject;
  if constexpr (std::same_as<ClipT, structure::arrangement::MidiClip>)
    return ArrangerObject::Type::MidiClip;
  else
    return ArrangerObject::Type::AudioClip;
}

/**
 * The track a clip belongs to once it is added to @p target: the track
 * of a clip slot, which @p scenes hold one of per track; the track a
 * lane belongs to; or a track itself.
 *
 * Refuses a clip slot that is in no scene and a lane that belongs to
 * no track.
 */
template <typename Target>
[[nodiscard]] std::expected<structure::tracks::Track *, Refusal>
track_of_owner (Target * target, const structure::scenes::SceneList &scenes)
{
  using structure::scenes::ClipSlot;
  using structure::tracks::Track;
  using structure::tracks::TrackLane;
  if constexpr (std::same_as<Target, ClipSlot>)
    {
      return track_of_clip_slot (*target, scenes);
    }
  else if constexpr (std::same_as<Target, TrackLane>)
    {
      auto * list = target->owner_list ();
      if (list == nullptr || list->track () == nullptr)
        {
          return std::unexpected (
            Refusal{
              utils::RefusalKind::Unsupported, "the lane belongs to no track" });
        }
      return list->track ();
    }
  else
    {
      return target;
    }
}

/**
 * Adds a clip of @p ClipT that @p build creates to @p owner.
 *
 * @p build receives the start of the clip on the timeline and returns
 * the clip, or the refusal of the call. A lane owner receives the clip
 * in that lane. A track owner receives it in the first lane where it
 * overlaps no other clip, and the lanes of the track become visible
 * when that is a later lane or a lane is added for the clip. Both
 * start the clip at @p ticks, or at 0 when @p ticks is empty. A clip
 * slot owner receives the clip in the slot, where the clip starts at 0
 * and replaces the clip the slot held; a start given with a clip slot
 * is refused. The clip takes its name from its track when @p build
 * gave it none. The report carries the UUID of the clip under @p key.
 *
 * Refuses, before @p build runs, a lane that belongs to no track, a
 * clip slot that is in no scene and an owner whose track takes no clip
 * of @p ClipT.
 */
template <
  structure::arrangement::LaneOwnedObject ClipT,
  std::invocable<units::precise_tick_t>   Build>
OperationReport
add_clip_to_owner (
  OperationContext                       &ctx,
  const ClipOwnerParam                   &owner,
  const std::optional<dsp::TimelineTick> &ticks,
  std::string_view                        key,
  Build                                 &&build)
{
  using structure::scenes::ClipSlot;
  using structure::tracks::Track;
  using structure::tracks::TrackLane;
  return std::visit (
    [&] (auto * target) -> OperationReport {
      using Target = std::remove_pointer_t<decltype (target)>;
      constexpr bool is_slot = std::same_as<Target, ClipSlot>;
      constexpr bool is_lane = std::same_as<Target, TrackLane>;
      if constexpr (is_slot)
        {
          if (ticks.has_value ())
            {
              return ctx.refused (
                utils::RefusalKind::InvalidParameter,
                "a clip slot takes no start position");
            }
        }
      // The track is resolved and checked before the clip is built
      const auto track = track_of_owner (target, ctx.environment ().scenes ());
      if (!track.has_value ())
        {
          return ctx.refused (track.error ().kind, track.error ().reason);
        }
      constexpr auto clip_label =
        std::same_as<ClipT, structure::arrangement::AudioClip> ? "audio" : "MIDI";
      if (!Track::type_can_have_clip_type (
            (*track)->type (), clip_type_of<ClipT> ()))
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported,
            fmt::format ("the track takes no {} clips", clip_label));
        }
      const auto start =
        is_slot
          ? units::ticks (0.0)
          : ticks.value_or (dsp::TimelineTick{ units::ticks (0.0) }).asQuantity ();
      auto clip = build (start);
      if (!clip.has_value ())
        {
          return ctx.refused (clip.error ().kind, clip.error ().reason);
        }
      auto * clip_object = clip->template get_object_as<ClipT> ();
      if (clip_object->name ()->name ().isEmpty ())
        {
          name_clip_after_track (**track, *clip_object);
        }
      if constexpr (is_slot)
        {
          if (
            ctx.push_command (
              std::make_unique<commands::AddClipToClipSlotCommand> (
                structure::scenes::ClipSlotUuidReference{
                  target->get_uuid (),
                  ctx.environment ().project_object_registry () },
                *clip)))
            {
              ctx.note_affected (uuid_of (*clip), std::string (key));
            }
        }
      else if constexpr (is_lane)
        {
          attach_object<ClipT> (ctx, *target, *clip, key);
        }
      else
        {
          attach_object<ClipT> (
            ctx,
            free_lane (
              **track, structure::arrangement::timeline_ticks (*clip_object),
              structure::arrangement::timeline_end_ticks (*clip_object)),
            *clip, key);
        }
      return added (ctx, *clip, key);
    },
    owner.value ());
}

} // namespace zrythm::operations::detail

/**
 * Adds a custom marker to a marker track. Edit; takes the track, the
 * name of the marker (1 to 128 bytes) and its position in ticks on the
 * timeline. The start marker and the end marker of the song are created
 * with the project. Refuses a track that is not a marker track. Returns
 * the marker's UUID in result.marker.
 */
inline const auto &
marker_add_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "marker", "add"
  },
    "Add a custom marker to a marker track",
    std::array<ParamSpec, 3>{
      { { "track", "UUID of the marker track" },
        { "name", "Name of the marker (1 to 128 bytes)" },
        { "ticks",
          "Position on the timeline in ticks; 960 ticks per quarter "
          "note" } } },
    "Returns the UUID of the new marker, under `marker`.",
    [] (
      OperationContext &ctx, TrackParam track, StringParam<1, 128> name,
      detail::TimelineTicksParam ticks) -> OperationReport {
      auto * marker_track =
        qobject_cast<structure::tracks::MarkerTrack *> (track.value ());
      if (marker_track == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported, "the track is not a marker track");
        }
      auto marker_ref =
        ctx.environment ()
          .arranger_object_factory ()
          .get_builder<structure::arrangement::Marker> ()
          .with_start_ticks (ticks.value ().asQuantity ())
          .with_name (name.value ().to_qstring ())
          .with_marker_type (structure::arrangement::Marker::MarkerType::Custom)
          .build_in_registry ();
      constexpr auto key = detail::result_keys::marker;
      detail::attach_object<structure::arrangement::Marker> (
        ctx, *marker_track, marker_ref, key);
      return detail::added (ctx, marker_ref, key);
    });
  return operation;
}

/** Smallest and largest tempo of a tempo event, in BPM. */
inline constexpr double kMinBpm = 1.0;
inline constexpr double kMaxBpm = 1000.0;

/**
 * Adds a tempo event to the tempo map of the project. Edit; takes the
 * position of the event in ticks on the timeline, its tempo in BPM
 * (1 to 1000) and the curve to the next event. Returns the event's
 * UUID in result.tempo.
 */
inline const auto &
tempo_add_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "tempo", "add"
  },
    "Add a tempo event to the tempo map",
    std::array<ParamSpec, 3>{
      { { "ticks",
          "Position on the timeline in ticks; 960 ticks per quarter "
          "note" },
        { "bpm", "Tempo of the event in beats per minute (1 to 1000)" },
        { "curve_type", "Curve from this event to the next one" } } },
    "Returns the UUID of the new tempo event, under `tempo`.",
    [] (
      OperationContext &ctx, detail::TimelineTicksParam ticks,
      BoundedFloatParam<kMinBpm, kMaxBpm> bpm,
      EnumParam<dsp::TempoEventWrapper::CurveType> curve_type) -> OperationReport {
      auto tempo_ref =
        ctx.environment ()
          .arranger_object_factory ()
          .get_builder<structure::arrangement::TempoObject> ()
          .with_start_ticks (ticks.value ().asQuantity ())
          .build_in_registry ();
      auto * tempo =
        tempo_ref.get_object_as<structure::arrangement::TempoObject> ();
      tempo->setTempo (bpm.value ());
      tempo->setCurve (curve_type.value ());
      constexpr auto key = detail::result_keys::tempo;
      detail::attach_object<structure::arrangement::TempoObject> (
        ctx, ctx.environment ().tempo_object_manager (), tempo_ref, key);
      return detail::added (ctx, tempo_ref, key);
    });
  return operation;
}

/**
 * Adds a time signature event to the tempo map of the project. Edit;
 * takes the position of the event in ticks on the timeline, the
 * numerator (1 to 255) and the denominator (a power of two from 1 to
 * 128). Returns the event's UUID in result.time_signature.
 */
inline const auto &
tempo_add_time_signature_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "tempo", "add_time_signature"
  },
    "Add a time signature event to the tempo map",
    std::array<ParamSpec, 3>{
      { { "ticks",
          "Position on the timeline in ticks; 960 ticks per quarter "
          "note" },
        { "numerator", "Number of beats per bar (1 to 255)" },
        { "denominator",
          "Note value of one beat: a power of two from 1 to 128" } } },
    "Returns the UUID of the new time signature event, under "
    "`time_signature`.",
    [] (
      OperationContext &ctx, detail::TimelineTicksParam ticks,
      TimeSignatureNumeratorParam   numerator,
      TimeSignatureDenominatorParam denominator) -> OperationReport {
      if (
        auto refusal =
          detail::time_signature_denominator_refusal (denominator.value ()))
        {
          return ctx.refused (refusal->kind, refusal->reason);
        }
      auto event_ref =
        ctx.environment ()
          .arranger_object_factory ()
          .get_builder<structure::arrangement::TimeSignatureObject> ()
          .with_start_ticks (ticks.value ().asQuantity ())
          .build_in_registry ();
      auto * event =
        event_ref.get_object_as<structure::arrangement::TimeSignatureObject> ();
      event->setNumerator (numerator.value ());
      event->setDenominator (denominator.value ());
      constexpr auto key = detail::result_keys::time_signature;
      detail::attach_object<structure::arrangement::TimeSignatureObject> (
        ctx, ctx.environment ().tempo_object_manager (), event_ref, key);
      return detail::added (ctx, event_ref, key);
    });
  return operation;
}

/**
 * Sets the base tempo of the tempo map. Edit; takes the tempo in BPM
 * (1 to 1000). The base tempo holds from tick 0 up to the first tempo
 * event. One call is one undo step, "Change Base Tempo", and merges
 * with a change of the base tempo that follows within a second. A
 * tempo the map already has is applied and pushes no command. The
 * report lists no object: the tempo map has no UUID.
 */
inline const auto &
tempo_set_base_bpm_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "tempo", "set_base_bpm" },
    "Set the base tempo of the tempo map",
    std::array<ParamSpec, 1>{
      { { "bpm",
          "Tempo from tick 0 up to the first tempo event, in beats per "
          "minute (1 to 1000)" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, BoundedFloatParam<kMinBpm, kMaxBpm> bpm)
      -> OperationReport { return detail::set_base_bpm (ctx, bpm.value ()); });
  return operation;
}

/**
 * Sets the base time signature of the tempo map. Edit; takes,
 * optionally, the numerator (1 to 255) and the denominator (a power of
 * two from 1 to 128); at least one must be given, and a part that is
 * absent keeps its value. The base time signature holds from tick 0 up
 * to the first time signature event. A call that changes both parts is
 * one undo step, "Change Base Time Signature"; a call that changes one
 * part pushes one command of that name, which merges with a change of
 * the same part that follows within a second. A call that changes
 * nothing is applied and pushes no command. The report lists no
 * object: the tempo map has no UUID.
 *
 * Refuses the call, changing nothing, when neither part is given, or
 * the denominator is not a power of two (InvalidParameter).
 */
inline const auto &
tempo_set_base_time_signature_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "tempo", "set_base_time_signature"
  },
    "Set the base time signature of the tempo map",
    std::array<ParamSpec, 2>{
      { { "numerator",
          "Number of beats per bar from tick 0 up to the first time "
          "signature event (1 to 255); keeps the current value when absent" },
        { "denominator",
          "Note value of one beat from tick 0 up to the first time "
          "signature event: a power of two from 1 to 128; keeps the current "
          "value when absent" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, OptionalParam<TimeSignatureNumeratorParam> numerator,
      OptionalParam<TimeSignatureDenominatorParam> denominator)
      -> OperationReport {
      return detail::set_base_time_signature (
        ctx, numerator.value (), denominator.value ());
    });
  return operation;
}

/**
 * Sets the tempo of a tempo event. Edit; takes the tempo event and its
 * tempo in BPM (1 to 1000). One call is one undo step, "Change Tempo",
 * and merges with a change of the tempo of the same event that follows
 * within a second. A tempo the event already has is applied and pushes
 * no command. The report lists the event when it changes.
 *
 * Refuses the call, changing nothing, when no tempo object manager of
 * the project holds the event (InvalidState).
 */
inline const auto &
tempo_set_tempo_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "tempo", "set_tempo"
  },
    "Set the tempo of a tempo event",
    std::array<ParamSpec, 2>{
      { { "tempo_event", "UUID of the tempo event" },
        { "bpm", "Tempo of the event in beats per minute (1 to 1000)" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, TempoObjectParam tempo_event,
      BoundedFloatParam<kMinBpm, kMaxBpm> bpm) -> OperationReport {
      return detail::set_tempo (ctx, *tempo_event.value (), bpm.value ());
    });
  return operation;
}

/**
 * Sets the curve from a tempo event to the next one. Edit; takes the
 * tempo event and the curve, Constant or Linear. One call is one undo
 * step, "Change Tempo Curve", and merges with a change of the curve of
 * the same event that follows within a second. A curve the event
 * already has is applied and pushes no command. The report lists the
 * event when it changes.
 *
 * Refuses the call, changing nothing, when no tempo object manager of
 * the project holds the event (InvalidState).
 */
inline const auto &
tempo_set_curve_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "tempo", "set_curve"
  },
    "Set the curve from a tempo event to the next one",
    std::array<ParamSpec, 2>{
      { { "tempo_event", "UUID of the tempo event" },
        { "curve", "Curve from the event to the next one" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, TempoObjectParam tempo_event,
      EnumParam<dsp::TempoEventWrapper::CurveType> curve) -> OperationReport {
      return detail::set_tempo_curve (
        ctx, *tempo_event.value (), curve.value ());
    });
  return operation;
}

/**
 * Sets the time signature of a time signature event. Edit; takes the
 * event and, optionally, the numerator (1 to 255) and the denominator
 * (a power of two from 1 to 128); at least one must be given, and a
 * part that is absent keeps its value. A call that changes both parts
 * is one undo step, "Change Time Signature"; a call that changes one
 * part pushes one command of that name, which merges with a change of
 * the same part of the same event that follows within a second. A call
 * that changes nothing is applied and pushes no command. The report
 * lists the event when it changes.
 *
 * Refuses the call, changing nothing, when neither part is given or
 * the denominator is not a power of two (InvalidParameter), or when no
 * tempo object manager of the project holds the event (InvalidState).
 */
inline const auto &
tempo_set_time_signature_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "tempo", "set_time_signature"
  },
    "Set the time signature of a time signature event",
    std::array<ParamSpec, 3>{
      { { "time_signature_event", "UUID of the time signature event" },
        { "numerator",
          "Number of beats per bar (1 to 255); keeps the current value when "
          "absent" },
        { "denominator",
          "Note value of one beat: a power of two from 1 to 128; keeps the "
          "current value when absent" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, TimeSignatureObjectParam time_signature_event,
      OptionalParam<TimeSignatureNumeratorParam>   numerator,
      OptionalParam<TimeSignatureDenominatorParam> denominator)
      -> OperationReport {
      return detail::set_time_signature (
        ctx, *time_signature_event.value (), numerator.value (),
        denominator.value ());
    });
  return operation;
}

/** Most bytes the name of a new MIDI clip may hold. */
inline constexpr std::size_t kMaxMidiClipNameBytes = 1024;

/**
 * Adds a MIDI clip to its owner. Edit; takes the owner and,
 * optionally, the start of the clip on the timeline in ticks (0 when
 * absent), its length in ticks, its notes (at least one, each with
 * pitch, velocity, MIDI channel, start and length in ticks from the
 * start of the clip) and its name; the track names the clip when the
 * name is empty. The owner is the UUID of a track, a lane or a clip
 * slot: a track puts the clip in its first lane where the clip
 * overlaps no other clip and shows its lanes when that is a later
 * lane, a lane puts the clip in that lane, and a clip slot holds the
 * clip in place of the clip it held, starting at 0. With notes and no
 * length the clip ends at its last note; with neither it gets the
 * length of the last object created on the timeline (a setting of the
 * application). Refuses a lane that belongs to no track, a clip slot
 * that is in no scene, a start given with a clip slot, an owner whose
 * track takes no MIDI clips, a length below one tick or past the tick
 * bound, and a clip whose end lies past the tick bound. Returns the
 * clip's UUID in result.midi_clip.
 */
inline const auto &
clip_add_midi_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "add_midi"
  },
    "Add a MIDI clip to a track, a lane or a clip slot",
    std::array<ParamSpec, 5>{
      { { "owner",
          "UUID of the track, the lane or the clip slot that receives the "
          "clip" },
        { "ticks",
          "Start of the clip on the timeline in ticks; 960 ticks per "
          "quarter note. 0 when absent; a clip slot takes none" },
        { "length_ticks",
          "Length of the clip in ticks; 960 ticks per quarter note. When "
          "absent, the clip ends at its last note when notes are given, and "
          "otherwise gets the length of the last object created on the "
          "timeline (an application setting)" },
        { "notes",
          "Notes of the clip, each with its start and its length in ticks "
          "from the start of the clip" },
        { "name",
          "Name of the clip (0 to 1024 bytes); the track names the clip "
          "when it is absent or empty" } } },
    "Returns the UUID of the new MIDI clip, under `midi_clip`.",
    [] (
      OperationContext &ctx, ClipOwnerParam owner,
      OptionalParam<detail::TimelineTicksParam>            ticks,
      OptionalParam<TickLengthParam>                       length_ticks,
      OptionalParam<MidiNotesParam>                        notes,
      OptionalParam<StringParam<0, kMaxMidiClipNameBytes>> name)
      -> OperationReport {
      return detail::add_clip_to_owner<structure::arrangement::MidiClip> (
        ctx, owner, ticks.value (), detail::result_keys::midi_clip,
        [&] (units::precise_tick_t start)
          -> std::expected<
            structure::arrangement::ArrangerObjectUuidReference, Refusal> {
          const auto &given_notes = notes.value ();
          // with no length given, a clip with notes ends at its last note
          const auto length = [&] () -> std::optional<units::precise_tick_t> {
            if (length_ticks.value ().has_value ())
              {
                return *length_ticks.value ();
              }
            if (given_notes.has_value ())
              {
                return detail::end_of_last_note (*given_notes);
              }
            return std::nullopt;
          }();
          const auto accepted = detail::accepted_length (start, length, "clip");
          if (!accepted.has_value ())
            {
              return std::unexpected (accepted.error ());
            }
          auto &factory = ctx.environment ().arranger_object_factory ();
          auto clip_ref = detail::build_clip<structure::arrangement::MidiClip> (
            factory, start, *accepted);
          auto * clip =
            clip_ref.get_object_as<structure::arrangement::MidiClip> ();
          if (given_notes.has_value ())
            {
              detail::populate_midi_clip (factory, *clip, *given_notes);
            }
          const auto &given_name = name.value ();
          if (given_name.has_value () && !given_name->empty ())
            {
              clip->name ()->setName (given_name->to_qstring ());
            }
          return std::expected<
            structure::arrangement::ArrangerObjectUuidReference, Refusal> (
            std::move (clip_ref));
        });
    });
  return operation;
}

/**
 * Adds an audio clip to its owner. Edit; takes the owner and,
 * optionally, the start of the clip on the timeline in ticks (0 when
 * absent) and the path of an audio file; the owner and the start are
 * as in clip.add_midi. Without a path the clip has no audio, and
 * frames can be appended to its source. With a path the clip plays
 * the file. Refuses a path with no file with NotFound, a path that is
 * not a regular file with InvalidParameter, a file that cannot be read
 * with the reason of the reader, and what clip.add_midi refuses for
 * audio clips. Returns the clip's UUID in result.audio_clip.
 */
inline const auto &
clip_add_audio_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "add_audio"
  },
    "Add an audio clip to a track, a lane or a clip slot",
    std::array<ParamSpec, 3>{
      { { "owner",
          "UUID of the track, the lane or the clip slot that receives the "
          "clip" },
        { "ticks",
          "Start of the clip on the timeline in ticks; 960 ticks per "
          "quarter note. 0 when absent; a clip slot takes none" },
        { "path",
          "Path of the audio file the clip plays; the clip has no audio "
          "when absent" } } },
    "Returns the UUID of the new audio clip, under `audio_clip`.",
    [] (
      OperationContext &ctx, ClipOwnerParam owner,
      OptionalParam<detail::TimelineTicksParam>    ticks,
      OptionalParam<StringParam<1, kMaxPathBytes>> path) -> OperationReport {
      if (path.value ().has_value ())
        {
          const auto file = detail::existing_file (*path.value ());
          if (!file.has_value ())
            {
              return ctx.refused (file.error ().kind, file.error ().reason);
            }
        }
      return detail::add_clip_to_owner<structure::arrangement::AudioClip> (
        ctx, owner, ticks.value (), detail::result_keys::audio_clip,
        [&] (units::precise_tick_t start)
          -> std::expected<
            structure::arrangement::ArrangerObjectUuidReference, Refusal> {
          auto &factory = ctx.environment ().arranger_object_factory ();
          if (!path.value ().has_value ())
            {
              return std::expected<
                structure::arrangement::ArrangerObjectUuidReference, Refusal> (
                factory.create_empty_audio_clip (start));
            }
          try
            {
              return std::expected<
                structure::arrangement::ArrangerObjectUuidReference,
                Refusal> (factory.create_audio_clip_from_file (
                path.value ()->to_qstring (), start));
            }
          catch (const utils::ZrythmException &e)
            {
              return std::unexpected (
                Refusal{
                  utils::RefusalKind::InvalidParameter,
                  utils::format_exception (e) });
            }
        });
    });
  return operation;
}

/**
 * Adds a chord clip to the chord track. Edit; takes the chord track,
 * the position of the clip in ticks on the timeline and, optionally,
 * its length in ticks and its chord objects (at least one, each with
 * its position in ticks from the start of the clip and the fields of
 * the chord, as chord.add). Without a length the clip gets the length
 * of the last object created on the timeline (a setting of the
 * application). Refuses a track that is not the chord track, a length
 * below one tick or past the tick bound, a clip whose end lies past
 * the tick bound, and what chord.add refuses for a chord object. The
 * clip takes its name from the track. Returns the clip's UUID in
 * result.chord_clip.
 */
inline const auto &
clip_add_chord_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "add_chord"
  },
    "Add a chord clip to the chord track",
    std::array<ParamSpec, 4>{
      { { "track", "UUID of the chord track" },
        { "ticks",
          "Position of the clip on the timeline in ticks; 960 ticks per "
          "quarter note" },
        { "length_ticks",
          "Length of the clip in ticks; 960 ticks per quarter note. The "
          "length of the last object created on the timeline (an "
          "application setting) when absent" },
        { "chords",
          "Chord objects of the clip, each with its position in ticks from "
          "the start of the clip" } } },
    "Returns the UUID of the new chord clip, under `chord_clip`.",
    [] (
      OperationContext &ctx, TrackParam track, detail::TimelineTicksParam ticks,
      OptionalParam<TickLengthParam> length_ticks,
      OptionalParam<ChordSpecsParam> chords) -> OperationReport {
      auto * chord_track =
        qobject_cast<structure::tracks::ChordTrack *> (track.value ());
      if (chord_track == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported, "the track is not the chord track");
        }
      const auto start = ticks.value ().asQuantity ();
      const auto length =
        detail::accepted_length (start, length_ticks.value (), "clip");
      if (!length.has_value ())
        {
          return ctx.refused (length.error ().kind, length.error ().reason);
        }
      auto &factory = ctx.environment ().arranger_object_factory ();
      auto  clip_ref = detail::build_clip<structure::arrangement::ChordClip> (
        factory, start, *length);
      auto * clip = clip_ref.get_object_as<structure::arrangement::ChordClip> ();
      if (chords.value ().has_value ())
        {
          detail::populate_chord_clip (factory, *clip, *chords.value ());
        }
      detail::name_clip_after_track (*chord_track, *clip);
      constexpr auto key = detail::result_keys::chord_clip;
      detail::attach_object<structure::arrangement::ChordClip> (
        ctx, *chord_track, clip_ref, key);
      return detail::added (ctx, clip_ref, key);
    });
  return operation;
}

/**
 * Adds an automation clip to an automation track. Edit; takes the
 * track that owns the automation track, the automation track, the
 * position of the clip in ticks on the timeline and, optionally, its
 * length in ticks and its automation points (at least one, each with
 * its position in ticks from the start of the clip and its value from
 * 0 to 1). Without a length the clip gets the length of the last
 * object created on the timeline (a setting of the application).
 * Refuses an automation track that is not one of the track or that has
 * no parameter, a length below one tick or past the tick bound, and a
 * clip whose end lies past the tick bound. The clip takes its name
 * from the track and the automation track. Returns the clip's UUID in
 * result.automation_clip.
 */
inline const auto &
clip_add_automation_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "add_automation"
  },
    "Add an automation clip to an automation track",
    std::array<ParamSpec, 5>{
      { { "track", "UUID of the track that owns the automation track" },
        { "automation_track", "UUID of the automation track" },
        { "ticks",
          "Position of the clip on the timeline in ticks; 960 ticks per "
          "quarter note" },
        { "length_ticks",
          "Length of the clip in ticks; 960 ticks per quarter note. The "
          "length of the last object created on the timeline (an "
          "application setting) when absent" },
        { "points",
          "Automation points of the clip, each with its position in ticks "
          "from the start of the clip and its value" } } },
    "Returns the UUID of the new automation clip, under "
    "`automation_clip`.",
    [] (
      OperationContext &ctx, TrackParam track,
      AutomationTrackParam automation_track, detail::TimelineTicksParam ticks,
      OptionalParam<TickLengthParam>           length_ticks,
      OptionalParam<AutomationPointSpecsParam> points) -> OperationReport {
      auto * automation = automation_track.value ();
      auto * track_list = track.value ()->automationTracklist ();
      if (
        track_list == nullptr
        || !std::ranges::contains (track_list->automation_tracks (), automation))
        {
          return ctx.refused (
            utils::RefusalKind::InvalidParameter,
            "the automation track is not an automation track of this track");
        }
      if (automation->parameter () == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported,
            "the automation track has no parameter");
        }
      const auto start = ticks.value ().asQuantity ();
      const auto length =
        detail::accepted_length (start, length_ticks.value (), "clip");
      if (!length.has_value ())
        {
          return ctx.refused (length.error ().kind, length.error ().reason);
        }
      auto &factory = ctx.environment ().arranger_object_factory ();
      auto clip_ref = detail::build_clip<structure::arrangement::AutomationClip> (
        factory, start, *length);
      auto * clip =
        clip_ref.get_object_as<structure::arrangement::AutomationClip> ();
      if (points.value ().has_value ())
        {
          detail::populate_automation_clip (factory, *clip, *points.value ());
        }
      detail::name_clip_after_track (*track.value (), *clip, automation);
      constexpr auto key = detail::result_keys::automation_clip;
      detail::attach_object<structure::arrangement::AutomationClip> (
        ctx, *automation, clip_ref, key);
      return detail::added (ctx, clip_ref, key);
    });
  return operation;
}

/**
 * Makes clips longer or shorter at one edge while their loop points
 * stay. Edit; takes the clips (at least one, each named once), the
 * edge and a number of ticks; a positive number makes each clip longer
 * and a negative number shorter. A clip that ends past its loop end
 * repeats its loop, and the point the playback starts at moves with
 * the start of the clip. One call is one undo step, "Resize Objects",
 * and merges with a resize of the same clips at the same edge that
 * follows within a second. A resize by zero ticks is applied and
 * pushes no command. The report lists each clip as an object the call
 * changed.
 *
 * Refuses the whole call, and changes nothing, when the list names a
 * clip twice (InvalidParameter), a clip that no track, no automation
 * track and no lane holds (InvalidState), or when a clip would be
 * shorter than 1 tick, start before the timeline or end past the tick
 * bound (OutOfRange).
 */
inline const auto &
clip_resize_loop_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "resize_loop"
  },
    "Make clips longer or shorter; their loop points stay",
    std::array<ParamSpec, 3>{
      { { "clips", "UUIDs of the clips to resize (1 to 100000)" },
        { "edge", "The edge that moves: Start or End" },
        { "ticks",
          "Number of ticks to make each clip longer by; a negative "
          "number makes it shorter; 960 ticks per quarter note" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, ClipsParam clips, EnumParam<ResizeEdge> edge,
      TickDeltaParam ticks) -> OperationReport {
      return detail::resize_clips_keeping_loop (
        ctx, clips.value (), edge.value (), ticks.value ());
    });
  return operation;
}

/**
 * Makes the fades of audio clips longer or shorter. Edit; takes the
 * clips (at least one, each named once), the edge and a number of
 * ticks, and adds the number to the length of the fade-in (Start) or
 * the fade-out (End) of each clip; a positive number makes the fade
 * longer and a negative number shorter. One call is one undo step,
 * "Resize Objects", and merges with a resize of the same clips at the
 * same edge that follows within a second. A resize by zero ticks is
 * applied and pushes no command. The report lists each clip as an
 * object the call changed.
 *
 * Refuses the whole call, and changes nothing, when the list names a
 * clip twice (InvalidParameter), a clip that no lane, no automation
 * track and no track holds (InvalidState), or when a fade would be
 * shorter than 0 ticks (OutOfRange).
 */
inline const auto &
clip_resize_fade_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "resize_fade"
  },
    "Make the fade-in or the fade-out of audio clips longer or shorter",
    std::array<ParamSpec, 3>{
      { { "clips", "UUIDs of the audio clips whose fades change (1 to 100000)" },
        { "edge",
          "The fade that changes: Start for the fade-in, End for the fade-out" },
        { "ticks",
          "Number of ticks to make the fade longer by; a negative number "
          "makes it shorter; 960 ticks per quarter note" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, AudioClipsParam clips, EnumParam<ResizeEdge> edge,
      TickDeltaParam ticks) -> OperationReport {
      return detail::resize_fades (
        ctx, clips.value (), edge.value (), ticks.value ());
    });
  return operation;
}

/**
 * Sets the curve of the fade-in or the fade-out of audio clips. Edit;
 * takes the audio clips (at least one, each named once), the fade
 * (Start for the fade-in, End for the fade-out) and, optionally, the
 * curve algorithm and its curviness (-1 to 1); at least one of the two
 * must be given, and the one that is absent keeps its value. Applies
 * to audio clips on the timeline and in clip slots. A call that pushes
 * several commands is one undo step; the commands of the fade-in are
 * named "Change Fade-in Curve", those of the fade-out "Change Fade-out
 * Curve". A call that pushes one command lets it merge with a change
 * of the same property that follows within a second. A call that
 * changes nothing is applied and pushes no command. The report lists
 * each clip whose curve changed.
 *
 * Refuses the call, changing nothing, when neither the curve algorithm
 * nor the curviness is given (InvalidParameter), when the list names a
 * clip twice (InvalidParameter), or names a clip that no lane, no
 * automation track, no track and no clip slot holds (InvalidState).
 */
inline const auto &
clip_set_fade_curve_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "set_fade_curve"
  },
    "Set the curve of the fade-in or the fade-out of audio clips",
    std::array<ParamSpec, 4>{
      { { "clips",
          "UUIDs of the audio clips whose fade curve changes (1 to 100000)" },
        { "edge",
          "The fade whose curve changes: Start for the fade-in, End for the "
          "fade-out" },
        { "curve_algorithm",
          "Curve algorithm; keeps the current value when absent" },
        { "curviness",
          "Curviness of the curve, from -1 to 1; keeps the current value "
          "when absent" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, AudioClipsParam clips, EnumParam<ResizeEdge> edge,
      OptionalParam<EnumParam<dsp::CurveOptions::Algorithm>> curve_algorithm,
      OptionalParam<CurvinessParam> curviness) -> OperationReport {
      return detail::set_fade_curves (
        ctx, clips.value (), edge.value (), curve_algorithm.value (),
        curviness.value ());
    });
  return operation;
}

/**
 * Sets a custom color on clips. Edit; takes the clips (at least one,
 * each named once) and the color as a hex string. Applies to clips on
 * the timeline and in clip slots. One call is one undo step, "Set Color
 * of N Clip(s)". When every clip already carries that color, returns
 * applied without pushing a command. The report lists each clip whose
 * color changed.
 *
 * Refuses the whole call, and changes nothing, when the list names a
 * clip twice (InvalidParameter), or names a clip that no lane, no
 * automation track, no track and no clip slot holds (InvalidState).
 */
inline const auto &
clip_set_color_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "set_color"
  },
    "Set the color of one or more clips",
    std::array<ParamSpec, 2>{
      { { "clips", "UUIDs of the clips (1 to 100000)" },
        { "color", "New color as a hex string, e.g. \"#ff5588\"" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, ClipsParam clips, HexColorParam color)
      -> OperationReport {
      return detail::set_clips_color (ctx, clips.value (), color.value ());
    });
  return operation;
}

/**
 * Resets clips to inherit their owner's color. Edit; takes the clips
 * (at least one, each named once). Applies to clips on the timeline
 * and in clip slots. One call is one undo step, "Reset Color of N
 * Clip(s)". When no clip has a custom color, returns applied without
 * pushing a command. The report lists each clip whose color changed.
 *
 * Refuses the whole call, and changes nothing, when the list names a
 * clip twice (InvalidParameter), or names a clip that no lane, no
 * automation track, no track and no clip slot holds (InvalidState).
 */
inline const auto &
clip_unset_color_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "clip", "unset_color" },
    "Reset the color of one or more clips to their owner's color",
    std::array<ParamSpec, 1>{
      { { "clips", "UUIDs of the clips (1 to 100000)" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, ClipsParam clips) -> OperationReport {
      return detail::set_clips_color (ctx, clips.value (), std::nullopt);
    });
  return operation;
}

/**
 * Sets a per-clip timebase override on clips. Edit; takes the clips (at
 * least one, each named once) and the timebase. Applies to clips on the
 * timeline and in clip slots. One call is one undo step, "Set Timebase
 * Override on N Clip(s)". When every clip already carries that
 * override, returns applied without pushing a command. The report lists
 * each clip whose timebase override changed.
 *
 * Refuses the whole call, and changes nothing, when the list names a
 * clip twice (InvalidParameter), or names a clip that no lane, no
 * automation track, no track and no clip slot holds (InvalidState).
 */
inline const auto &
clip_set_timebase_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "set_timebase"
  },
    "Set a timebase override on one or more clips",
    std::array<ParamSpec, 2>{
      { { "clips", "UUIDs of the clips (1 to 100000)" },
        { "timebase", "New timebase override" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, ClipsParam clips,
      EnumParam<dsp::Timebase> timebase) -> OperationReport {
      return detail::set_clips_timebase (ctx, clips.value (), timebase.value ());
    });
  return operation;
}

/**
 * Clears the per-clip timebase override on clips so they inherit from
 * their parent. Edit; takes the clips (at least one, each named once).
 * Applies to clips on the timeline and in clip slots. One call is one
 * undo step, "Clear Timebase Override on N Clip(s)". When no clip has a
 * timebase override, returns applied without pushing a command. The
 * report lists each clip whose timebase override changed.
 *
 * Refuses the whole call, and changes nothing, when the list names a
 * clip twice (InvalidParameter), or names a clip that no lane, no
 * automation track, no track and no clip slot holds (InvalidState).
 */
inline const auto &
clip_clear_timebase_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "clip", "clear_timebase" },
    "Clear the timebase override on one or more clips",
    std::array<ParamSpec, 1>{
      { { "clips", "UUIDs of the clips (1 to 100000)" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, ClipsParam clips) -> OperationReport {
      return detail::set_clips_timebase (ctx, clips.value (), std::nullopt);
    });
  return operation;
}

/**
 * Sets the timestretch mode of audio clips. Edit; takes the audio clips
 * (at least one, each named once) and the mode. Applies to audio clips
 * on the timeline and in clip slots. One call is one undo step, "Set
 * Timestretch Mode on N Clip(s)". When every clip already uses that
 * mode, returns applied without pushing a command. The report lists
 * each clip whose mode changed.
 *
 * Refuses the whole call, and changes nothing, when it requests
 * Repitch (Unsupported), names a clip twice (InvalidParameter), or
 * names a clip that no lane and no clip slot holds (InvalidState).
 */
inline const auto &
clip_set_timestretch_mode_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "set_timestretch_mode"
  },
    "Set the timestretch mode of one or more audio clips",
    std::array<ParamSpec, 2>{
      { { "clips", "UUIDs of the audio clips (1 to 100000)" },
        { "mode", "New timestretch mode (Repitch is not supported yet)" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, AudioClipsParam clips,
      EnumParam<dsp::StretchOptions::Algorithm> mode) -> OperationReport {
      return detail::set_audio_clips_timestretch_mode (
        ctx, clips.value (), mode.value ());
    });
  return operation;
}

/**
 * Sets a clip's loop points in content ticks. Edit; takes the clip and
 * optional clip_start_ticks, loop_start_ticks and loop_end_ticks (at least
 * one must be given; omitted positions keep their current value). Applies to
 * clips on the timeline and in clip slots. Setting the positions to the
 * clip's default range (0, 0, content length) re-engages length-tracking; any
 * other range disables it. One call is one undo step, "Change Clip Loop
 * Points". When neither the positions nor length-tracking would change,
 * returns applied without pushing a command. The report lists the clip as
 * affected when it changes.
 *
 * Refuses the call, leaving the clip unchanged, when none of the three
 * positions is given (InvalidParameter), when the clip has no live owner
 * (InvalidState), or when the resulting loop_end_ticks is less than 1 tick
 * after clip_start_ticks or loop_start_ticks (OutOfRange).
 */
inline const auto &
clip_set_loop_points_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      .group = "clip",
      .function = "set_loop_points",
  },
    "Set the loop points of a clip",
    std::array<ParamSpec, 4>{
      { ParamSpec{ .name = "clip", .description = "UUID of the clip" },
        ParamSpec{
          .name = "clip_start_ticks",
          .description =
            "Start of playback in content ticks; keeps the current value when "
            "absent; 960 ticks per quarter note",
        },
        ParamSpec{
          .name = "loop_start_ticks",
          .description =
            "Start of the loop in content ticks; keeps the current value when "
            "absent; 960 ticks per quarter note",
        },
        ParamSpec{
          .name = "loop_end_ticks",
          .description =
            "End of the loop in content ticks; keeps the current value when "
            "absent; 960 ticks per quarter note",
        } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, AnyClipParam clip,
      OptionalParam<detail::ContentTicksParam> clip_start_ticks,
      OptionalParam<detail::ContentTicksParam> loop_start_ticks,
      OptionalParam<detail::ContentTicksParam> loop_end_ticks) -> OperationReport {
      return detail::set_clip_loop_points (
        ctx, *clip.value (), clip_start_ticks.value (),
        loop_start_ticks.value (), loop_end_ticks.value ());
    });
  return operation;
}

/**
 * Resets a clip's loop points to its content bounds (0, 0, content length)
 * and re-engages length-tracking. Edit; takes the clip. Applies to clips on
 * the timeline and in clip slots. One call is one undo step, "Reset Clip Loop
 * Points". When the clip already tracks its bounds at the default range,
 * returns applied without pushing a command. The report lists the clip as
 * affected when it changes.
 *
 * Refuses the call, leaving the clip unchanged, when the clip has no live
 * owner (InvalidState).
 */
inline const auto &
clip_reset_loop_points_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      .group = "clip",
      .function = "reset_loop_points",
    },
    "Reset the loop points of a clip to its bounds",
    std::array<ParamSpec, 1>{
      { ParamSpec{ .name = "clip", .description = "UUID of the clip" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, AnyClipParam clip) -> OperationReport {
      return detail::reset_clip_loop_points (ctx, *clip.value ());
    });
  return operation;
}

/** Largest transform entry index accepted by audio transform operations. */
inline constexpr int kMaxAudioTransformIndex =
  (std::numeric_limits<int>::max) ();

/**
 * Appends a non-destructive audio transform to an audio clip. Edit; takes the
 * clip, a transform object with a `kind` field naming the audio function and
 * any function parameters, and an optional content tick `range`
 * (`{ start_ticks, end_ticks }` with `end_ticks > start_ticks`). When `range`
 * is absent, the transform covers the clip's full audio source
 * (`[0, source_length_ticks)`), independently of the clip's bounds and loop
 * points. Applies to audio clips on the timeline and in clip slots. One call
 * is one undo step, "Apply <Function>". Returns `{ index, entry }` in result,
 * with the appended entry's zero-based index and its resolved fields
 * (including frozen `gain` for normalization). The report lists the clip as
 * affected.
 *
 * Refuses the call, leaving the project unchanged, when the clip has no live
 * owner or has no audio (InvalidState), or when the transform or range is
 * invalid. Returns an error report if reading the clip's audio fails.
 */
inline const auto &
clip_add_audio_transform_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "add_audio_transform"
  },
    "Append a non-destructive audio transform to an audio clip",
    std::array<ParamSpec, 3>{
      { { "clip", "UUID of the audio clip" },
        { "transform", "Audio transform to append, with its kind and options" },
        { "range",
          "Affected range in ticks from the start of the clip; covers the "
          "clip's full audio source when absent" } } },
    "Returns the zero-based `index` of the appended transform entry "
    "and the entry object under `entry`. The entry holds "
    "`start_ticks` and `end_ticks` in content ticks, `enabled`, the "
    "wire `kind` name, and the kind's parameters: `gain` for the "
    "normalization kinds, and `curve_algorithm` and `curviness` for "
    "the fade kinds.",
    [] (
      OperationContext &ctx, AudioClipParam clip, AudioFunctionParam transform,
      OptionalParam<ContentTickRangeParam> range) -> OperationReport {
      return detail::add_audio_transform (
        ctx, *clip.value (), transform.value (), range.value ());
    });
  return operation;
}

/**
 * Moves an audio transform entry to another position in an audio clip's
 * transform stack. Edit; takes the clip, `from_index` and `to_index` (both
 * zero-based). Applies to audio clips on the timeline and in clip slots.
 * One call is one undo step, "Reorder Transform Entries". When `from_index`
 * equals `to_index` and is in range, returns applied without pushing a
 * command. The report lists the clip as affected when the order changes.
 *
 * Refuses the call, leaving the project unchanged, when the clip has no live
 * owner (InvalidState), or when either index is out of range (OutOfRange).
 */
inline const auto &
clip_move_audio_transform_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "move_audio_transform"
  },
    "Move an audio transform entry within an audio clip's transform stack",
    std::array<ParamSpec, 3>{
      { { "clip", "UUID of the audio clip" },
        { "from_index", "Zero-based current index of the transform entry" },
        { "to_index", "Zero-based target index for the transform entry" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, AudioClipParam clip,
      BoundedIntParam<0, kMaxAudioTransformIndex> from_index,
      BoundedIntParam<0, kMaxAudioTransformIndex> to_index) -> OperationReport {
      return detail::move_audio_transform (
        ctx, *clip.value (), from_index.value (), to_index.value ());
    });
  return operation;
}

/**
 * Removes an audio transform entry from an audio clip. Edit; takes the clip
 * and the zero-based `index` of the entry. Applies to audio clips on the
 * timeline and in clip slots. One call is one undo step, "Remove <Function>".
 * The report lists the clip as affected.
 *
 * Refuses the call, leaving the project unchanged, when the clip has no live
 * owner (InvalidState), or when `index` is out of range (OutOfRange).
 */
inline const auto &
clip_remove_audio_transform_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "remove_audio_transform"
  },
    "Remove an audio transform entry from an audio clip",
    std::array<ParamSpec, 2>{
      { { "clip", "UUID of the audio clip" },
        { "index", "Zero-based index of the transform entry to remove" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, AudioClipParam clip,
      BoundedIntParam<0, kMaxAudioTransformIndex> index) -> OperationReport {
      return detail::remove_audio_transform (
        ctx, *clip.value (), index.value ());
    });
  return operation;
}

/**
 * Enables or bypasses an audio transform entry on an audio clip. Edit; takes
 * the clip, the zero-based `index` of the entry and `enabled`. Applies to
 * audio clips on the timeline and in clip slots. One call is one undo step,
 * "Enable <Function>" or "Bypass <Function>". When the entry already has that
 * state, returns applied without pushing a command. The report lists the clip
 * as affected when the state changes.
 *
 * Refuses the call, leaving the project unchanged, when the clip has no live
 * owner (InvalidState), or when `index` is out of range (OutOfRange).
 */
inline const auto &
clip_set_audio_transform_enabled_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "set_audio_transform_enabled"
  },
    "Enable or bypass an audio transform entry on an audio clip",
    std::array<ParamSpec, 3>{
      { { "clip", "UUID of the audio clip" },
        { "index", "Zero-based index of the transform entry" },
        { "enabled",
          "Whether the transform entry is applied when the clip is "
          "rendered" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, AudioClipParam clip,
      BoundedIntParam<0, kMaxAudioTransformIndex> index,
      BoolParam                                   enabled) -> OperationReport {
      return detail::set_audio_transform_enabled (
        ctx, *clip.value (), index.value (), enabled.value ());
    });
  return operation;
}

/**
 * Bakes an audio clip's enabled transform entries into a new audio source and
 * clears its transform stack. Edit; takes the audio clip. Applies to audio
 * clips on the timeline and in clip slots. One call is one undo step, "Bake
 * Transform Entries"; undo restores both the original source and the
 * transform entries. The report lists the clip as affected.
 *
 * Refuses the call, leaving the project unchanged, when the clip has no live
 * owner, has no audio, has no transform entries, or has no enabled transform
 * entries (InvalidState). Returns an error report if rendering or storing the
 * baked audio fails.
 */
inline const auto &
clip_bake_audio_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, { "clip", "bake_audio" },
    "Bake an audio clip's transform stack into its audio source",
    std::array<ParamSpec, 1>{ { { "clip", "UUID of the audio clip" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, AudioClipParam clip) -> OperationReport {
      return detail::bake_audio_clip (ctx, *clip.value ());
    });
  return operation;
}

/**
 * Splits every splittable object inside a MIDI clip or a chord clip at
 * a content position. Edit; takes the clip and a content position of
 * the clip in ticks (a quarter note is 960 ticks). Splits MIDI
 * notes in a MIDI clip and chord objects in a chord clip without
 * splitting the clip itself; skips any MIDI note where a half would be
 * shorter than 1 tick. One call is one undo step, "Split N Object(s)".
 * Returns result.splits as an array of { left, right } UUID pairs. When
 * no object inside the clip can be split at ticks, returns applied with
 * an empty result.splits array and pushes no command.
 */
inline const auto &
clip_split_contents_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "split_contents"
  },
    "Split every MIDI note or chord object inside a clip at a position",
    std::array<ParamSpec, 2>{
      { { "clip", "UUID of the MIDI clip or chord clip" },
        { "ticks",
          "Content position to split at, in content ticks of the clip; "
          "960 ticks per quarter note" } } },
    "Returns the split pairs under `splits`, one object per split "
    "with the `left` and `right` UUIDs; the array is empty when "
    "nothing inside the clip can be split.",
    [] (OperationContext &ctx, SplittableClipParam clip, ContentTicksParam ticks)
      -> OperationReport {
      return detail::split_clip_contents (ctx, clip.value (), ticks.value ());
    });
  return operation;
}

/**
 * Pastes clip-content objects from the session clipboard into a MIDI,
 * automation or chord clip. Edit; takes the clip and the content position in
 * ticks from the start of the clip (a quarter note is 960 ticks) where the
 * copied group's anchor lands. Pastes MIDI notes and MIDI control events into
 * MIDI clips, automation points into automation clips, and chord objects into
 * chord clips; incompatible roots are skipped and swept. One call is one undo
 * step, "Paste N Object(s)". Returns result.objects as an array of the pasted
 * objects' UUIDs.
 *
 * Refuses the whole call, leaving the project unchanged, when this session
 * has no clipboard (Unavailable); when the clipboard is empty, holds another
 * object family, carries duplicate roots or unsupported buckets, has no
 * content resolvable in this project, or the clip is unowned or not
 * registered in the project registry (InvalidState); when none of the
 * clipboard objects can attach to the clip (Unsupported); or when any pasted
 * object would start before content tick 0 or end past the timeline tick
 * bound (OutOfRange).
 */
inline const auto &
clip_paste_contents_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "clip", "paste_contents"
  },
    "Paste arranger objects from the clipboard into a clip",
    std::array<ParamSpec, 2>{
      { { "clip", "UUID of the MIDI, automation or chord clip" },
        { "ticks",
          "Content position where the copied group's earliest object lands, "
          "in ticks from the start of the clip; 960 ticks per quarter note" } } },
    "Returns the UUIDs of the pasted objects, as an array under "
    "`objects`.",
    [] (OperationContext &ctx, PasteableClipParam clip, ContentTicksParam ticks)
      -> OperationReport {
      return detail::paste_clip_contents (ctx, clip.value (), ticks.value ());
    });
  return operation;
}

/**
 * Adds a scale object to the chord track. Edit; takes the chord track,
 * the position of the scale object in ticks on the timeline, its root
 * note and its scale type. Refuses a track that is not the chord
 * track. Returns the scale object's UUID in result.scale.
 */
inline const auto &
scale_add_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "scale", "add"
  },
    "Add a scale to the chord track",
    std::array<ParamSpec, 4>{
      { { "track", "UUID of the chord track" },
        { "ticks",
          "Position of the scale object on the timeline in ticks; 960 ticks "
          "per quarter note" },
        { "root_note", "Root note of the scale" },
        { "scale_type", "Type of the scale" } } },
    "Returns the UUID of the new scale object, under `scale`.",
    [] (
      OperationContext &ctx, TrackParam track, detail::TimelineTicksParam ticks,
      MusicalNoteParam                        root_note,
      EnumParam<dsp::MusicalScale::ScaleType> scale_type) -> OperationReport {
      auto * chord_track =
        qobject_cast<structure::tracks::ChordTrack *> (track.value ());
      if (chord_track == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unsupported, "the track is not the chord track");
        }
      auto scale_ref =
        ctx.environment ()
          .arranger_object_factory ()
          .get_builder<structure::arrangement::ScaleObject> ()
          .with_start_ticks (ticks.value ().asQuantity ())
          .with_scale (
            utils::make_qobject_unique<dsp::MusicalScale> (
              scale_type.value (), root_note.value ()))
          .build_in_registry ();
      constexpr auto key = detail::result_keys::scale;
      detail::attach_object<structure::arrangement::ScaleObject> (
        ctx, *chord_track, scale_ref, key);
      return detail::added (ctx, scale_ref, key);
    });
  return operation;
}

/**
 * Sets the root note and the scale type of a scale object. Edit; takes
 * the scale object and, optionally, the root note (spelled as in
 * scale.add) and the scale type; at least one must be given, and a part
 * that is absent keeps its value. A call that changes both parts is one
 * undo step, "Edit Scale"; a call that changes one part pushes one
 * command, which merges with a change of the same part of the same
 * scale object that follows within a second. A call that changes
 * nothing is applied and pushes no command. The report lists the scale
 * object when it changes.
 *
 * Refuses the call, changing nothing, when neither part is given
 * (InvalidParameter), or when no track of the project holds the scale
 * object (InvalidState).
 */
inline const auto &
scale_set_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "scale", "set"
  },
    "Set the root note and the scale type of a scale object",
    std::array<ParamSpec, 3>{
      { { "scale_object", "UUID of the scale object" },
        { "root_note",
          "Root note of the scale; keeps the current value when absent" },
        { "scale_type",
          "Type of the scale; keeps the current value when absent" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, ScaleObjectParam scale_object,
      OptionalParam<MusicalNoteParam>                        root_note,
      OptionalParam<EnumParam<dsp::MusicalScale::ScaleType>> scale_type)
      -> OperationReport {
      return detail::set_scale (
        ctx, *scale_object.value (), root_note.value (), scale_type.value ());
    });
  return operation;
}

/**
 * Adds a MIDI note to a MIDI clip. Edit; takes the clip, the start of
 * the note in ticks from the start of the clip, its pitch (0 to 127)
 * and, optionally, its length in ticks from the start of the note, its
 * velocity (0 to 127) and its MIDI channel (0 to 15). A note without a
 * length gets the length of the last object created in the editor (a
 * setting of the application). Refuses a length below one tick or past
 * the tick bound, and a note whose end lies past the tick bound.
 * Returns the note's UUID in result.midi_note.
 */
inline const auto &
note_add_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "note", "add"
  },
    "Add a MIDI note to a MIDI clip",
    std::array<ParamSpec, 6>{
      { { "clip", "UUID of the MIDI clip" },
        { "ticks",
          "Start of the note, in ticks from the start of the clip; "
          "960 ticks per quarter note" },
        { "pitch", "Pitch of the note (0 to 127)" },
        { "length_ticks",
          "Length of the note in ticks; 960 ticks per quarter note. The "
          "length of the last object created in the editor (an application "
          "setting) when absent" },
        { "velocity", "Velocity of the note (0 to 127)" },
        { "midi_channel", "MIDI channel of the note (0 to 15)" } } },
    "Returns the UUID of the new MIDI note, under `midi_note`.",
    [] (
      OperationContext &ctx, MidiClipParam clip, detail::ContentTicksParam ticks,
      BoundedIntParam<0, 127> pitch, OptionalParam<TickLengthParam> length_ticks,
      OptionalParam<BoundedIntParam<0, 127>> velocity,
      OptionalParam<BoundedIntParam<0, 15>>  midi_channel) -> OperationReport {
      const auto start = ticks.value ().asQuantity ();
      const auto length = length_ticks.value ();
      if (length.has_value ())
        {
          const auto end = detail::bounded_end (start, *length, "note");
          if (!end.has_value ())
            {
              return ctx.refused (end.error ().kind, end.error ().reason);
            }
        }
      auto builder = std::move (
        ctx.environment ()
          .arranger_object_factory ()
          .get_builder<structure::arrangement::MidiNote> ()
          .with_start_ticks (start)
          .with_pitch (pitch.value ()));
      if (length.has_value ())
        {
          builder.with_end_ticks (start + *length);
        }
      if (velocity.value ().has_value ())
        {
          builder.with_velocity (*velocity.value ());
        }
      if (midi_channel.value ().has_value ())
        {
          builder.with_midi_channel (*midi_channel.value ());
        }
      auto           note_ref = builder.build_in_registry ();
      constexpr auto key = detail::result_keys::midi_note;
      detail::attach_object<structure::arrangement::MidiNote> (
        ctx, *clip.value (), note_ref, key);
      return detail::added (ctx, note_ref, key);
    });
  return operation;
}

/**
 * Transposes MIDI notes. Edit; takes the notes (at least one, each
 * named once) and a number of semitones (-127 to 127), and raises or
 * lowers the pitch of each note by that number. One call is one undo
 * step, "Move Objects"; a transpose merges with the transpose of the
 * same notes before it when it follows within a second. A transpose by
 * zero semitones is applied and pushes no command. The report lists
 * each note as an object the call changed.
 *
 * Refuses the whole call, and changes nothing, when the list names a
 * note twice (InvalidParameter), names a note that no clip holds
 * (InvalidState), or when a note would leave the range of pitches, 0
 * to 127 (OutOfRange).
 */
inline const auto &
note_transpose_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "note", "transpose"
  },
    "Transpose MIDI notes",
    std::array<ParamSpec, 2>{
      { { "notes", "UUIDs of the MIDI notes to transpose (1 to 100000)" },
        { "semitones",
          "Number of semitones to raise the pitch of each note by; a "
          "negative number lowers it (-127 to 127)" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, ArrayParam<MidiNoteParam, 1, kMaxNotesPerCall> notes,
      BoundedIntParam<-127, 127> semitones) -> OperationReport {
      return detail::transpose_notes (ctx, notes.value (), semitones.value ());
    });
  return operation;
}

/**
 * Shifts the velocities of MIDI notes. Edit; takes the notes (at least one,
 * each named once) and an integer delta (-127 to 127), and adds delta to each
 * note's velocity, clamping each note independently to 0 to 127. Applies to
 * notes inside timeline clips and clip-slot clips. One call is one undo step,
 * "Move Objects"; a shift merges with the shift of the same notes before it
 * when that earlier shift clamped no note and the later one follows within a
 * second. When no note's velocity changes, returns applied without pushing a
 * command. The report lists each note whose velocity changed.
 *
 * Refuses the whole call, and changes nothing, when the list names a note
 * twice (InvalidParameter) or names a note that no live clip holds
 * (InvalidState).
 */
inline const auto &
note_shift_velocities_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "note", "shift_velocities"
  },
    "Shift the velocities of MIDI notes",
    std::array<ParamSpec, 2>{
      { { "notes", "UUIDs of the MIDI notes to shift (1 to 100000)" },
        { "delta",
          "Number to add to each note's velocity (-127 to 127); each velocity "
          "is clamped to 0 to 127" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, ArrayParam<MidiNoteParam, 1, kMaxNotesPerCall> notes,
      BoundedIntParam<-127, 127> delta) -> OperationReport {
      return detail::shift_note_velocities (ctx, notes.value (), delta.value ());
    });
  return operation;
}

/**
 * Ramps the velocities of MIDI notes linearly across a timeline span. Edit;
 * takes the notes (at least one, each named once), the start timeline position
 * and velocity (0 to 127), and the end timeline position and velocity (0 to
 * 127). Each note receives the rounded velocity of the line evaluated at its
 * timeline position; notes outside the span receive the nearest endpoint's
 * velocity. The endpoints may be given in either order. When start_ticks
 * equals end_ticks, every note receives end_velocity. Applies to notes inside
 * timeline clips and clip-slot clips. One call is one undo step, "Ramp
 * Velocities". When no note's velocity changes, returns applied without
 * pushing a command. The report lists each note whose velocity changed.
 *
 * Refuses the whole call, and changes nothing, when the list names a note
 * twice (InvalidParameter) or names a note that no live clip holds
 * (InvalidState).
 */
inline const auto &
note_ramp_velocities_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "note", "ramp_velocities"
  },
    "Ramp the velocities of MIDI notes linearly",
    std::array<ParamSpec, 5>{
      { { "notes", "UUIDs of the MIDI notes to ramp (1 to 100000)" },
        { "start_ticks",
          "Timeline position of the start of the ramp, in ticks; 960 ticks "
          "per quarter note" },
        { "start_velocity", "Velocity at the start of the ramp (0 to 127)" },
        { "end_ticks",
          "Timeline position of the end of the ramp, in ticks; 960 ticks per "
          "quarter note" },
        { "end_velocity", "Velocity at the end of the ramp (0 to 127)" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, ArrayParam<MidiNoteParam, 1, kMaxNotesPerCall> notes,
      detail::TimelineTicksParam start_ticks,
      BoundedIntParam<0, 127>    start_velocity,
      detail::TimelineTicksParam end_ticks,
      BoundedIntParam<0, 127>    end_velocity) -> OperationReport {
      return detail::ramp_note_velocities (
        ctx, notes.value (), start_ticks.value (), start_velocity.value (),
        end_ticks.value (), end_velocity.value ());
    });
  return operation;
}

/**
 * Adds an automation point to an automation clip. Edit; takes the
 * clip, the position of the point in ticks from the start of the clip
 * and its value (0 to 1). Returns the point's UUID in
 * result.automation_point.
 */
inline const auto &
automation_add_point_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "automation", "add_point"
  },
    "Add an automation point to an automation clip",
    std::array<ParamSpec, 3>{
      { { "clip", "UUID of the automation clip" },
        { "ticks",
          "Position of the point, in ticks from the start of the "
          "clip; 960 ticks per quarter note" },
        { "value", "Value of the point, from 0 to 1" } } },
    "Returns the UUID of the new automation point, under "
    "`automation_point`.",
    [] (
      OperationContext &ctx, AutomationClipParam clip,
      detail::ContentTicksParam   ticks,
      BoundedFloatParam<0.0, 1.0> value) -> OperationReport {
      auto point_ref =
        ctx.environment ()
          .arranger_object_factory ()
          .get_builder<structure::arrangement::AutomationPoint> ()
          .with_start_ticks (ticks.value ().asQuantity ())
          .with_automatable_value (value.value ())
          .build_in_registry ();
      constexpr auto key = detail::result_keys::automation_point;
      detail::attach_object<structure::arrangement::AutomationPoint> (
        ctx, *clip.value (), point_ref, key);
      return detail::added (ctx, point_ref, key);
    });
  return operation;
}

/**
 * Shifts the values of automation points. Edit; takes the points (at
 * least one, each named once) and a number from -1 to 1, and adds it
 * to the value of each point. One call is one undo step, "Move
 * Objects"; a shift merges with the shift of the same points before it
 * when it follows within a second. A shift by zero is applied and
 * pushes no command. The report lists each point as an object the call
 * changed.
 *
 * Refuses the whole call, and changes nothing, when the list names a
 * point twice (InvalidParameter), names a point that no clip holds
 * (InvalidState), or when a point would leave the range of values, 0
 * to 1 (OutOfRange).
 */
inline const auto &
automation_shift_values_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "automation", "shift_values"
  },
    "Shift the values of automation points",
    std::array<ParamSpec, 2>{
      { { "automation_points",
          "UUIDs of the automation points to shift (1 to 100000)" },
        { "value", "Number to add to the value of each point, from -1 to 1" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, AutomationPointsParam automation_points,
      BoundedFloatParam<-1.0, 1.0> value) -> OperationReport {
      return detail::shift_automation_values (
        ctx, automation_points.value (), value.value ());
    });
  return operation;
}

/**
 * Sets the curve from each of the given automation points to the next
 * one. Edit; takes the automation points (at least one, each named
 * once) and, optionally, the curve algorithm and its curviness (-1 to
 * 1); at least one of the two must be given, and the one that is
 * absent keeps its value. Applies to points inside timeline clips
 * and clip-slot clips. A call that pushes several commands is one undo
 * step; each command is named "Change Automation Curve". A call that
 * pushes one command lets it merge with a change of the same property
 * that follows within a second. A call that changes nothing is applied
 * and pushes no command. The report lists each point whose curve
 * changed.
 *
 * Refuses the call, changing nothing, when neither the curve algorithm
 * nor the curviness is given (InvalidParameter), when the list names a
 * point twice (InvalidParameter), or names a point that no live clip
 * holds (InvalidState).
 */
inline const auto &
automation_set_curve_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "automation", "set_curve"
  },
    "Set the curve from automation points to the next ones",
    std::array<ParamSpec, 3>{
      { { "automation_points",
          "UUIDs of the automation points whose curve changes (1 to 100000)" },
        { "curve_algorithm",
          "Curve algorithm; keeps the current value when absent" },
        { "curviness",
          "Curviness of the curve, from -1 to 1; keeps the current value "
          "when absent" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, AutomationPointsParam automation_points,
      OptionalParam<EnumParam<dsp::CurveOptions::Algorithm>> curve_algorithm,
      OptionalParam<CurvinessParam> curviness) -> OperationReport {
      return detail::set_automation_curves (
        ctx, automation_points.value (), curve_algorithm.value (),
        curviness.value ());
    });
  return operation;
}

/**
 * Applies a transformative editor function to automation points belonging to
 * one clip. Edit; takes the points (at least one, each named once) and the
 * wire name of the function. One call is one undo step, "Apply <Function>".
 * When the function changes nothing, returns applied without pushing a
 * command. The report lists each point that changed.
 *
 * Refuses the whole call, and changes nothing, when the list names a point
 * twice or spans different clips (InvalidParameter), or names a point that no
 * live clip holds (InvalidState).
 */
inline const auto &
automation_apply_function_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "automation", "apply_function"
  },
    "Apply an editor function to automation points",
    std::array<ParamSpec, 2>{
      { { "automation_points",
          "UUIDs of the automation points (1 to 100000); all points must "
          "belong to the same clip" },
        { "function", "Function to apply" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, AutomationPointsParam automation_points,
      AutomationFunctionParam function) -> OperationReport {
      return detail::apply_automation_function (
        ctx, automation_points.value (), function.value ());
    });
  return operation;
}

/**
 * Adds a chord object to a chord clip. Edit; takes the clip, the
 * position of the chord in ticks from the start of the clip, the root
 * note, the chord type, the chord accent, the bass note (optional: a
 * chord without a bass note has none) and the inversion (-16 to 16,
 * within the range of the chord). Returns the chord object's UUID in
 * result.chord_object.
 */
inline const auto &
chord_add_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "chord", "add"
  },
    "Add a chord object to a chord clip",
    std::array<ParamSpec, 7>{
      { { "clip", "UUID of the chord clip" },
        { "ticks",
          "Position of the chord, in ticks from the start of the "
          "clip; 960 ticks per quarter note" },
        { "root_note", "Root note of the chord" },
        { "chord_type", "Type of the chord" },
        { "chord_accent", "Accent of the chord" },
        { "bass_note",
          "Bass note of the chord; the chord has none when "
          "absent" },
        { "inversion", "Inversion of the chord (-16 to 16)" } } },
    "Returns the UUID of the new chord object, under `chord_object`.",
    [] (
      OperationContext &ctx, ChordClipParam clip, detail::ContentTicksParam ticks,
      MusicalNoteParam root_note, EnumParam<dsp::ChordType> chord_type,
      EnumParam<dsp::ChordAccent>     chord_accent,
      OptionalParam<MusicalNoteParam> bass_note,
      ChordInversionParam             inversion) -> OperationReport {
      const auto checked = detail::check_signed_chord_inversion (
        root_note.value (), chord_type.value (), chord_accent.value (),
        inversion.value ());
      if (!checked.has_value ())
        {
          return ctx.refused (checked.error ().kind, checked.error ().reason);
        }
      auto chord_ref =
        ctx.environment ()
          .arranger_object_factory ()
          .get_builder<structure::arrangement::ChordObject> ()
          .with_start_ticks (ticks.value ().asQuantity ())
          .with_chord_descriptor (
            root_note.value (), chord_type.value (), chord_accent.value (),
            inversion.value (), bass_note.value ())
          .build_in_registry ();
      constexpr auto key = detail::result_keys::chord_object;
      detail::attach_object<structure::arrangement::ChordObject> (
        ctx, *clip.value (), chord_ref, key);
      return detail::added (ctx, chord_ref, key);
    });
  return operation;
}

/**
 * Sets the chord of one or more chord objects. Edit; takes the chord
 * objects (at least one, each named once), the root note, the chord
 * type, the chord accent, the bass note and the inversion, as
 * chord.add, and refuses an inversion outside the range of the chord.
 * An edit of one chord object merges with the edit before it; an edit
 * of several is one undo step.
 */
inline const auto &
chord_set_descriptor_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "chord", "set_descriptor"
  },
    "Set the chord of one or more chord objects",
    std::array<ParamSpec, 6>{
      { { "chord_objects", "UUIDs of the chord objects (1 to 100000)" },
        { "root_note", "Root note of the chord" },
        { "chord_type", "Type of the chord" },
        { "chord_accent", "Accent of the chord" },
        { "bass_note",
          "Bass note of the chord; the chord has none when "
          "absent" },
        { "inversion", "Inversion of the chord (-16 to 16)" } } },
    "Returns nothing.",
    [] (
      OperationContext                                        &ctx,
      ArrayParam<ChordObjectParam, 1, kMaxChordObjectsPerCall> chord_objects,
      MusicalNoteParam root_note, EnumParam<dsp::ChordType> chord_type,
      EnumParam<dsp::ChordAccent>     chord_accent,
      OptionalParam<MusicalNoteParam> bass_note,
      ChordInversionParam             inversion) -> OperationReport {
      const auto &objects = chord_objects.value ();
      auto        sorted = objects | std::ranges::to<std::vector> ();
      std::ranges::sort (sorted, std::less{});
      if (std::ranges::adjacent_find (sorted) != sorted.end ())
        {
          return ctx.refused (
            utils::RefusalKind::InvalidParameter,
            "chord_objects names a chord object twice");
        }
      const auto checked = detail::check_signed_chord_inversion (
        root_note.value (), chord_type.value (), chord_accent.value (),
        inversion.value ());
      if (!checked.has_value ())
        {
          return ctx.refused (checked.error ().kind, checked.error ().reason);
        }
      dsp::ChordDescriptor target;
      target.setRootNote (root_note.value ());
      target.setChordType (chord_type.value ());
      target.setChordAccent (chord_accent.value ());
      target.setInversion (inversion.value ());
      if (bass_note.value ().has_value ())
        {
          target.setBassNote (*bass_note.value ());
        }
      else
        {
          target.setHasBass (false);
        }
      // Every command is built before the first one is pushed: a
      // command that throws leaves the history unchanged
      auto edits =
        objects
        | std::views::transform (
          [&] (structure::arrangement::ChordObject * object) {
            return std::make_unique<commands::EditChordObjectCommand> (
              object, target);
          })
        | std::ranges::to<std::vector> ();
      // One edit pushes no macro, so it merges with the edit before
      // it; several edits form one undo step
      std::optional<undo::UndoStack::ScopedMacro> macro;
      if (edits.size () > 1)
        {
          macro.emplace (
            ctx.environment ().undo_stack (), QObject::tr ("Edit chord"));
        }
      constexpr auto key = detail::result_keys::chord_object;
      for (auto &&[edit, object] : std::views::zip (edits, objects))
        {
          if (!ctx.push_command (std::move (edit)))
            {
              break;
            }
          ctx.note_affected (
            uuid_to_string (type_safe::get (object->get_uuid ())),
            std::string (key));
        }
      return ctx.applied ();
    });
  return operation;
}

/**
 * Adds a MIDI control event to a MIDI clip. Edit; takes the clip, the
 * position of the event in ticks from the start of the clip, its type,
 * its MIDI channel (0 to 15), its controller (0 to 127) and its value
 * (0 to 127; 0 to 16383 for a pitch bend). Refuses a value above the
 * limit of its type. Returns the event's UUID in
 * result.midi_control_event.
 */
inline const auto &
midi_add_control_event_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "midi", "add_control_event"
  },
    "Add a MIDI control event to a MIDI clip",
    std::array<ParamSpec, 6>{
      { { "clip", "UUID of the MIDI clip" },
        { "ticks",
          "Position of the event, in ticks from the start of the "
          "clip; 960 ticks per quarter note" },
        { "event_type", "Type of the event" },
        { "channel", "MIDI channel of the event (0 to 15)" },
        { "controller", "Controller number of the event (0 to 127)" },
        { "value",
          "Value of the event (0 to 127; 0 to 16383 for a pitch "
          "bend)" } } },
    "Returns the UUID of the new MIDI control event, under "
    "`midi_control_event`.",
    [] (
      OperationContext &ctx, MidiClipParam clip, detail::ContentTicksParam ticks,
      EnumParam<structure::arrangement::MidiControlEvent::EventType> event_type,
      BoundedIntParam<0, structure::arrangement::MidiControlEvent::kMaxChannel>
        channel,
      BoundedIntParam<
        0, structure::arrangement::MidiControlEvent::kMaxController> controller,
      BoundedIntParam<
        0, structure::arrangement::MidiControlEvent::kMaxValuePitchBend> value)
      -> OperationReport {
      using EventType = structure::arrangement::MidiControlEvent::EventType;
      const auto max_value =
        event_type.value () == EventType::PitchBend
          ? structure::arrangement::MidiControlEvent::kMaxValuePitchBend
          : structure::arrangement::MidiControlEvent::kMaxValue7Bit;
      if (value.value () > max_value)
        {
          return ctx.refused (
            utils::RefusalKind::OutOfRange,
            fmt::format (
              "value must be at most {} for this event type", max_value));
        }
      auto event_ref =
        ctx.environment ()
          .arranger_object_factory ()
          .get_builder<structure::arrangement::MidiControlEvent> ()
          .with_start_ticks (ticks.value ().asQuantity ())
          .build_in_registry ();
      auto * event =
        event_ref.get_object_as<structure::arrangement::MidiControlEvent> ();
      event->setControlType (event_type.value ());
      event->setChannel (channel.value ());
      event->setController (controller.value ());
      event->setValue (value.value ());
      constexpr auto key = detail::result_keys::midi_control_event;
      detail::attach_object<structure::arrangement::MidiControlEvent> (
        ctx, *clip.value (), event_ref, key);
      return detail::added (ctx, event_ref, key);
    });
  return operation;
}

/**
 * Applies a transformative editor function to MIDI notes belonging to one
 * clip. Edit; takes the notes (at least one, each named once) and a function
 * object keyed by kind. Applies to notes inside timeline clips and clip-slot
 * clips. One call is one undo step, "Apply <Function>". Flam adds one grace
 * note per input note to the owning clip; result.added_notes carries the new
 * notes' UUIDs (empty for other functions). When the function changes nothing
 * and adds no notes, returns applied with an empty result.added_notes array
 * and pushes no command. The report lists every modified or added note as
 * affected.
 *
 * Refuses the whole call, and changes nothing, when the list names a note
 * twice or spans different clips (InvalidParameter), names a note that no live
 * clip holds (InvalidState), when a modified or added note would end past the
 * tick bound (OutOfRange), or when the function's commands cannot be built
 * (InvalidState).
 */
inline const auto &
midi_apply_function_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    {
      "midi", "apply_function"
  },
    "Apply an editor function to MIDI notes",
    std::array<ParamSpec, 2>{
      { { "notes",
          "UUIDs of the MIDI notes (1 to 100000); all notes must belong to "
          "the same clip" },
        { "function", "Function to apply and its parameters" } } },
    "Returns the UUIDs of the notes the function added, as an array "
    "under `added_notes`; the array is empty when the function added "
    "no note.",
    [] (
      OperationContext &ctx, ArrayParam<MidiNoteParam, 1, kMaxNotesPerCall> notes,
      MidiFunctionParam function) -> OperationReport {
      return detail::apply_midi_function (
        ctx, notes.value (), function.value ());
    });
  return operation;
}

/** The operations on arranger objects: markers, tempo events, clips,
 * clip content, scales and chords. */
std::vector<Operation>
make_arranger_object_operations ();

} // namespace zrythm::operations
