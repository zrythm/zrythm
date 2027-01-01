// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "dsp/tempo_map_qml_adapter.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/clip.h"
#include "structure/arrangement/tempo_object_manager.h"
#include "structure/tracks/chord_track.h"
#include "structure/tracks/marker_track.h"
#include "structure/tracks/singleton_tracks.h"
#include "structure/tracks/track.h"
#include "utils/utf8_string.h"

#include "operations/arranger_object_kinds.h"
#include "operations/operation.h"
#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/pagination.h"
#include "operations/param_types.h"
#include "operations/typed_operation.h"
#include <nlohmann/json.hpp>

namespace zrythm::operations::detail
{

/** @p text as a string in the string form of reports. */
inline std::string
utf8_of (const QString &text)
{
  return utils::Utf8String::from_qstring (text).str ();
}

/**
 * Describes @p clip: its UUID, its kind, its name, and its start and
 * its length in ticks on the timeline.
 */
[[nodiscard]] nlohmann::json
describe_clip (const structure::arrangement::Clip &clip);

/**
 * Describes @p clip in full: all fields of describe_clip() plus its
 * content length and loop points in content ticks, looped state,
 * muted state, custom color (hex string or null), timebase override
 * (or null), effective timebase, and for an audio clip its timestretch
 * mode and ordered transform entries.
 */
[[nodiscard]] nlohmann::json
describe_clip_details (const structure::arrangement::Clip &clip);

/**
 * Describes one non-destructive audio transform entry: its wire kind name,
 * content tick range (start_ticks and end_ticks), enabled state, declared
 * parameters, and frozen gain for normalization transforms.
 */
[[nodiscard]] nlohmann::json
describe_audio_transform_entry (
  const structure::arrangement::AudioFunction::Entry &entry);

/**
 * The clips of @p owner, each described by describe_clip(), ordered
 * by position.
 */
template <structure::arrangement::ClipObject ClipT>
[[nodiscard]] std::vector<nlohmann::json>
clips_of (const structure::arrangement::ArrangerObjectOwner<ClipT> &owner)
{
  return owner.get_sorted_children_view ()
         | std::views::transform ([] (const ClipT * clip) {
             return describe_clip (*clip);
           })
         | std::ranges::to<std::vector> ();
}

/** The clip that a value of ClipParam names. */
[[nodiscard]] inline const structure::arrangement::Clip &
clip_of (const ClipParam::ValueType &object)
{
  return *std::visit (
    [] (auto * clip) -> const structure::arrangement::Clip * { return clip; },
    object);
}

/**
 * Describes @p marker: its UUID, its kind, its name, its start in
 * ticks on the timeline and its type.
 */
[[nodiscard]] nlohmann::json
describe_marker (const structure::arrangement::Marker &marker);

/**
 * Describes @p scale_object: its UUID, its kind, its start in ticks
 * on the timeline, its root note, its scale type and whether it is
 * muted.
 */
[[nodiscard]] nlohmann::json
describe_scale (const structure::arrangement::ScaleObject &scale_object);

/**
 * Describes @p tempo: its UUID, its kind, its start in ticks on the
 * timeline, its bpm and its curve type.
 */
[[nodiscard]] nlohmann::json
describe_tempo (const structure::arrangement::TempoObject &tempo);

/**
 * Describes @p time_signature: its UUID, its kind, its start in ticks
 * on the timeline, its numerator and its denominator.
 */
[[nodiscard]] nlohmann::json
describe_time_signature (
  const structure::arrangement::TimeSignatureObject &time_signature);

/**
 * Describes @p note: its UUID, its kind, its start and its length in
 * ticks from the start of its clip, its pitch, its velocity, its MIDI
 * channel and whether it is muted.
 */
[[nodiscard]] nlohmann::json
describe_midi_note (const structure::arrangement::MidiNote &note);

/**
 * Describes @p event: its UUID, its kind, its start in ticks from the
 * start of its clip, its type, its MIDI channel, its controller and
 * its value.
 */
[[nodiscard]] nlohmann::json
describe_midi_control_event (
  const structure::arrangement::MidiControlEvent &event);

/**
 * Describes @p chord_object: its UUID, its kind, its start in ticks
 * from the start of its clip, and its chord: the root note, the chord
 * type, the chord accent, the bass note (null when the chord has
 * none), the inversion and whether it is muted.
 */
[[nodiscard]] nlohmann::json
describe_chord_object (const structure::arrangement::ChordObject &chord_object);

/**
 * Describes @p point: its UUID, its kind, its start in ticks from the
 * start of its clip, its value, its curve algorithm and its curve
 * curviness.
 */
[[nodiscard]] nlohmann::json
describe_automation_point (const structure::arrangement::AutomationPoint &point);

/**
 * One entry of a list: an object at a position, which @ref describe
 * describes when the list builds its page.
 */
struct ListEntry
{
  /**
   * An entry for an object at @p ticks with the UUID @p object_uuid,
   * whose description @p describe_fn builds.
   */
  ListEntry (
    double                           ticks,
    std::string                      object_uuid,
    std::function<nlohmann::json ()> describe_fn);

  /** The position of the object, in thousandths of a tick. */
  std::uint64_t key;
  /** The UUID of the object. */
  std::string uuid;
  /** Builds the description of the object. */
  std::function<nlohmann::json ()> describe;
};

/**
 * The children of @p owner as a range of list entries, one per child
 * at its position. @p describe builds the description of a child.
 */
template <
  structure::arrangement::FinalArrangerObjectSubclass ChildT,
  typename Describe>
auto
entries_of (
  const structure::arrangement::ArrangerObjectOwner<ChildT> &owner,
  Describe                                                   describe)
{
  return owner.get_sorted_children_view ()
         | std::views::transform ([describe] (const ChildT * child) {
             return ListEntry (
               child->position ()->ticks (), uuid_to_string (*child),
               [child, describe] { return describe (*child); });
           });
}

/**
 * Orders @p entries by position, then by UUID: the list order of every
 * query that lists arranger objects.
 */
void
sort_entries (std::vector<ListEntry> &entries);

/**
 * Returns one page of @p entries: the envelope of a list query
 * (items, next_cursor, total_count and revision_changed).
 */
[[nodiscard]] nlohmann::json
page_of (
  std::vector<ListEntry> entries,
  LimitParam             limit,
  const CursorParam     &cursor,
  std::uint64_t          revision);

/** The descriptions of @p entries, in list order. */
[[nodiscard]] std::vector<nlohmann::json>
items_of (std::vector<ListEntry> entries);

/**
 * The objects of @p clip as list entries: the notes and the control
 * events of a MIDI clip, the chord objects of a chord clip and the
 * automation points of an automation clip. The audio source objects
 * of an audio clip are not listed.
 */
[[nodiscard]] std::vector<ListEntry>
entries_of_clip (const structure::arrangement::Clip &clip);

/** The markers of @p track as list entries; none for another track. */
[[nodiscard]] std::vector<ListEntry>
marker_entries (const structure::tracks::Track &track);

/** The scale objects of @p track as list entries; none for another track. */
[[nodiscard]] std::vector<ListEntry>
scale_entries (const structure::tracks::Track &track);

/**
 * The tempo events and the time signature events of @p manager as
 * list entries.
 */
[[nodiscard]] std::vector<ListEntry>
tempo_entries (const structure::arrangement::TempoObjectManager &manager);

/**
 * The objects @p track owns itself, in list order: the markers of a
 * marker track and the chord clips and the scale objects of a chord
 * track. Any other track owns none.
 */
[[nodiscard]] std::vector<nlohmann::json>
owned_objects_of_track (const structure::tracks::Track &track);

} // namespace zrythm::operations::detail

namespace zrythm::operations
{

/**
 * Describes a clip and lists its objects. Query; takes the clip, an
 * optional page limit and an optional cursor from a previous
 * response's next_cursor. The result holds the clip under `clip` (its
 * UUID, kind, name, start and length in ticks on the timeline, content
 * length and loop points (`content_length_ticks`, `clip_start_ticks`,
 * `loop_start_ticks`, `loop_end_ticks`, `looped`), muted state, custom
 * color or null, timebase override or null, effective timebase, and for
 * an audio clip its timestretch mode and ordered `transform_entries`
 * list) and one page of the objects of the clip under `items`, with the
 * envelope of a
 * list query. The objects are in list order: by position, then by
 * UUID. Each holds its UUID, its kind and its start in ticks from the
 * start of the clip. A note also holds its length in ticks, its pitch,
 * its velocity, its MIDI channel and its muted state; a control event
 * its type, its MIDI channel, its controller and its value; a chord
 * object its root note, its chord type, its chord accent, its bass
 * note (null when the chord has none), its inversion and its muted
 * state; an automation point its value, its curve algorithm and its
 * curve curviness. The audio source objects of an audio clip are not
 * listed.
 */
inline const auto &
clip_get_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query,
    {
      "clip", "get"
  },
    "Describe a clip and list its objects",
    std::array<ParamSpec, 3>{
      { { "clip", "UUID of the clip" },
        { "limit", "Maximum number of objects to return" },
        { "cursor",
          "Opaque pagination cursor from a previous response's next_cursor" } } },
    "Returns the clip under `clip` with `uuid`, `kind`, `name`, "
    "`ticks`, `length_ticks`, `content_length_ticks`, "
    "`clip_start_ticks`, `loop_start_ticks`, `loop_end_ticks`, "
    "`looped`, `muted`, `color` (hex string or null), "
    "`timebase_override` (string or null) and `effective_timebase` "
    "(string or null), plus `timestretch_mode` and "
    "`transform_entries` for an audio clip. The result also holds one "
    "page of the clip's objects: `items` is an array of object "
    "descriptions, each with `uuid`, `kind` and `ticks`, plus "
    "`length_ticks`, `pitch`, `velocity`, `midi_channel` and `muted` "
    "for a MIDI note, `event_type`, `channel`, `controller` and "
    "`value` for a control event, `root_note`, `chord_type`, "
    "`chord_accent`, `bass_note` (string or null), `inversion` and "
    "`muted` for a chord object, or `value`, `curve_algorithm` and "
    "`curve_curviness` for an automation point; `total_count` is the "
    "total number of objects; `next_cursor` is the cursor of the next "
    "page or null; `revision_changed` states whether the revision "
    "moved since the cursor was made. A transform entry holds "
    "`start_ticks`, `end_ticks`, `enabled` and `kind`, with `gain` "
    "for a normalization entry and `curve_algorithm` and `curviness` "
    "for a fade entry.",
    [] (
      OperationContext &ctx, ClipParam clip, LimitParam limit,
      CursorParam cursor) -> OperationReport {
      const auto &object = clip.value ();
      auto        result = detail::page_of (
        detail::entries_of_clip (detail::clip_of (object)), limit, cursor,
        ctx.environment ().undo_stack ().revision ());
      result["clip"] = detail::describe_clip_details (detail::clip_of (object));
      return ctx.applied (std::move (result));
    });
  return operation;
}

/**
 * Lists the markers of the project. Query; takes an optional page
 * limit and an optional cursor from a previous response's
 * next_cursor. Returns one page of the markers of the marker track in
 * list order, with the envelope of a list query. Each marker holds
 * its UUID, its kind, its name, its start in ticks on the timeline
 * and its type (Start, End or Custom).
 */
inline const auto &
marker_list_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query,
    {
      "marker", "list"
  },
    "List the markers of the project",
    std::array<ParamSpec, 2>{
      { { "limit", "Maximum number of markers to return" },
        { "cursor",
          "Opaque pagination cursor from a previous response's next_cursor" } } },
    "Returns one page of markers: `items` is an array of objects with "
    "`uuid`, `kind` (`marker`), `name`, `ticks` and `marker_type` "
    "(`Start`, `End` or `Custom`); `total_count` is the total number "
    "of markers; `next_cursor` is the cursor of the next page or "
    "null; `revision_changed` states whether the revision moved since "
    "the cursor was made.",
    [] (OperationContext &ctx, LimitParam limit, CursorParam cursor)
      -> OperationReport {
      const auto * marker_track =
        ctx.environment ().singleton_tracks ().markerTrack ();
      if (marker_track == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable, "this session has no marker track");
        }
      return ctx.applied (
        detail::page_of (
          detail::marker_entries (*marker_track), limit, cursor,
          ctx.environment ().undo_stack ().revision ()));
    });
  return operation;
}

/**
 * Lists the scale objects of the project. Query; takes an optional
 * page limit and an optional cursor from a previous response's
 * next_cursor. Returns one page of the scale objects of the chord
 * track in list order, with the envelope of a list query. Each scale
 * object holds its UUID, its kind, its start in ticks on the timeline,
 * its root note, its scale type and its muted state.
 */
inline const auto &
scale_list_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query,
    {
      "scale", "list"
  },
    "List the scale objects of the project",
    std::array<ParamSpec, 2>{
      { { "limit", "Maximum number of scale objects to return" },
        { "cursor",
          "Opaque pagination cursor from a previous response's next_cursor" } } },
    "Returns one page of scale objects: `items` is an array of "
    "objects with `uuid`, `kind` (`scale`), `ticks`, `root_note`, "
    "`scale_type` and `muted`; `total_count` is the total number of "
    "scale objects; `next_cursor` is the cursor of the next page or "
    "null; `revision_changed` states whether the revision moved since "
    "the cursor was made.",
    [] (OperationContext &ctx, LimitParam limit, CursorParam cursor)
      -> OperationReport {
      const auto * chord_track =
        ctx.environment ().singleton_tracks ().chordTrack ();
      if (chord_track == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable, "this session has no chord track");
        }
      return ctx.applied (
        detail::page_of (
          detail::scale_entries (*chord_track), limit, cursor,
          ctx.environment ().undo_stack ().revision ()));
    });
  return operation;
}

/**
 * Lists the tempo events and the time signature events of the
 * project. Query; takes an optional page limit and an optional cursor
 * from a previous response's next_cursor. Returns one page of the
 * events of the tempo map in list order, with the envelope of a list
 * query. Each event holds its UUID, its kind, its start in ticks on
 * the timeline, and: a tempo event its bpm and its curve type; a time
 * signature event its numerator and its denominator. The result also
 * holds `base`: the bpm, the numerator and the denominator that hold
 * from tick 0 up to the first tempo event and the first time
 * signature event.
 */
inline const auto &
tempo_list_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query,
    {
      "tempo", "list"
  },
    "List the tempo events and the time signature events of the project",
    std::array<ParamSpec, 2>{
      { { "limit", "Maximum number of events to return" },
        { "cursor",
          "Opaque pagination cursor from a previous response's next_cursor" } } },
    "Returns one page of tempo and time signature events: `items` is "
    "an array of objects with `uuid`, `kind` (`tempo` or "
    "`time_signature`) and `ticks`, where a tempo event holds `bpm` "
    "and `curve_type` and a time signature event holds `numerator` "
    "and `denominator`; `total_count` is the total number of events; "
    "`next_cursor` is the cursor of the next page or null; "
    "`revision_changed` states whether the revision moved since the "
    "cursor was made; `base` holds the `bpm`, `numerator` and "
    "`denominator` that apply from tick 0 to the first event.",
    [] (OperationContext &ctx, LimitParam limit, CursorParam cursor)
      -> OperationReport {
      const auto &tempo_map = ctx.environment ().tempo_map ().get_tempo_map ();
      const auto &base_time_signature =
        tempo_map.base_time_signature ().time_signature;
      auto result = detail::page_of (
        detail::tempo_entries (ctx.environment ().tempo_object_manager ()),
        limit, cursor, ctx.environment ().undo_stack ().revision ());
      result["base"] = nlohmann::json{
        { "bpm",         tempo_map.base_bpm ().in (units::bpm) },
        { "numerator",   base_time_signature.numerator         },
        { "denominator", base_time_signature.denominator       },
      };
      return ctx.applied (std::move (result));
    });
  return operation;
}

/** The queries on arranger objects. */
std::vector<Operation>
make_arranger_object_queries ();

} // namespace zrythm::operations
