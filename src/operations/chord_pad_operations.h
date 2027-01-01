// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <optional>
#include <span>
#include <vector>

#include "dsp/chord_descriptor.h"
#include "dsp/musical_scale.h"

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/pagination.h"
#include "operations/param_types.h"

namespace zrythm::operations
{

/** The id of chordpad.list. */
inline constexpr OperationId kChordPadListId{ "chordpad", "list" };

/** The id of chordpad.add. */
inline constexpr OperationId kChordPadAddId{ "chordpad", "add" };

/** The id of chordpad.set_descriptor. */
inline constexpr OperationId kChordPadSetDescriptorId{
  "chordpad", "set_descriptor"
};

/** The id of chordpad.remove. */
inline constexpr OperationId kChordPadRemoveId{ "chordpad", "remove" };

/** The id of chordpad.move. */
inline constexpr OperationId kChordPadMoveId{ "chordpad", "move" };

/** The id of chordpad.transpose. */
inline constexpr OperationId kChordPadTransposeId{ "chordpad", "transpose" };

/** The id of chordpad.apply_scale. */
inline constexpr OperationId kChordPadApplyScaleId{ "chordpad", "apply_scale" };

/** The id of chordpad.set_chords. */
inline constexpr OperationId kChordPadSetChordsId{ "chordpad", "set_chords" };

namespace detail
{

OperationReport
list_chord_pads (
  OperationContext  &ctx,
  LimitParam         limit,
  const CursorParam &cursor);

OperationReport
add_chord_pad (
  OperationContext               &ctx,
  dsp::MusicalNote                root_note,
  dsp::ChordType                  chord_type,
  std::optional<dsp::ChordAccent> chord_accent,
  std::optional<dsp::MusicalNote> bass_note,
  std::optional<int>              inversion,
  std::optional<int>              index);

OperationReport
set_chord_pad_descriptor (
  OperationContext               &ctx,
  int                             index,
  dsp::MusicalNote                root_note,
  dsp::ChordType                  chord_type,
  dsp::ChordAccent                chord_accent,
  std::optional<dsp::MusicalNote> bass_note,
  int                             inversion);

OperationReport
remove_chord_pad (OperationContext &ctx, int index);

OperationReport
move_chord_pad (OperationContext &ctx, int from, int to);

OperationReport
transpose_chord_pads (OperationContext &ctx, int semitones);

OperationReport
apply_scale_to_chord_pads (
  OperationContext            &ctx,
  dsp::MusicalScale::ScaleType scale_type,
  dsp::MusicalNote             root_note);

/**
 * Replaces every chord pad with @p pads, which ChordPadSpecParam
 * validated, so the inversion of each pad lies within the range of its
 * chord.
 */
OperationReport
set_chord_pads (OperationContext &ctx, std::span<const ChordPadSpec> pads);

} // namespace detail

/**
 * Lists the chord pads of the project. Query; takes an optional page
 * limit and an opaque cursor from a previous response's next_cursor.
 *
 * Returns one page of pads in bank order, each with `index`,
 * `root_note`, `chord_type`, `chord_accent`, `bass_note` (null when
 * absent) and `inversion`, with the total pad count, the cursor to the
 * next page and whether the project revision moved since the cursor
 * was minted. Refuses with Unavailable in a session that has no chord
 * pad bank.
 */
inline const auto &
chord_pad_list_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query, kChordPadListId, "List the chord pads of the project",
    std::array<ParamSpec, 2>{
      { { "limit", "Maximum number of chord pads to return" },
       { "cursor",
          "Opaque pagination cursor from a previous response's next_cursor" } }
  },
    "Returns one page of chord pads: `items` holds one object per pad "
    "with `index`, `root_note`, `chord_type`, `chord_accent`, "
    "`bass_note` (null when the pad has no bass note) and "
    "`inversion`; `total_count` is the number of pads; `next_cursor` "
    "is the cursor of the next page, or null on the last page; "
    "`revision_changed` states whether the revision changed since the "
    "cursor was made.",
    [] (OperationContext &ctx, LimitParam limit, CursorParam cursor)
      -> OperationReport {
      return detail::list_chord_pads (ctx, limit, cursor);
    });
  return operation;
}

/**
 * Adds a chord pad. Edit; takes the root note and chord type, and
 * optionally the chord accent (None when absent), bass note (none when
 * absent), inversion (0 when absent; -16 to 16, within the range of the
 * chord) and position `index` (absent appends). Returns the new pad's
 * position in `index`. One undo step, "Add Chord Pad".
 *
 * Refuses with OutOfRange when the position is past the number of pads
 * or the inversion is outside the range of the chord, and with
 * Unavailable in a session that has no chord pad bank.
 */
inline const auto &
chord_pad_add_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, kChordPadAddId, "Add a chord pad",
    std::array<ParamSpec, 6>{
      { { "root_note", "Root note of the chord" },
       { "chord_type", "Type of the chord" },
       { "chord_accent", "Accent of the chord; None when absent" },
       { "bass_note", "Bass note of the chord; the chord has none when absent" },
       { "inversion", "Inversion of the chord (-16 to 16); 0 when absent" },
       { "index",
          "Position of the new pad, counting from 0; absent appends it" } }
  },
    "Returns the position of the new chord pad under `index`, "
    "counting from 0.",
    [] (
      OperationContext &ctx, MusicalNoteParam root_note,
      EnumParam<dsp::ChordType>                  chord_type,
      OptionalParam<EnumParam<dsp::ChordAccent>> chord_accent,
      OptionalParam<MusicalNoteParam>            bass_note,
      OptionalParam<ChordInversionParam>         inversion,
      OptionalParam<IndexParam>                  index) -> OperationReport {
      return detail::add_chord_pad (
        ctx, root_note.value (), chord_type.value (), chord_accent.value (),
        bass_note.value (), inversion.value (), index.value ());
    });
  return operation;
}

/**
 * Sets the chord of one chord pad. Edit; takes the position of the
 * pad, its root note, chord type, chord accent, bass note (the pad has
 * none when absent) and inversion (-16 to 16, within the range of the
 * chord). When the pad already has that chord, returns applied
 * without pushing a command. One undo step, "Edit Chord Pad".
 *
 * Refuses with OutOfRange when the position does not name a pad or the
 * inversion is outside the range of the chord, and with Unavailable in
 * a session that has no chord pad bank.
 */
inline const auto &
chord_pad_set_descriptor_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, kChordPadSetDescriptorId,
    "Set the chord of one chord pad",
    std::array<ParamSpec, 6>{
      { { "index", "Position of the chord pad, counting from 0" },
       { "root_note", "Root note of the chord" },
       { "chord_type", "Type of the chord" },
       { "chord_accent", "Accent of the chord" },
       { "bass_note", "Bass note of the chord; the chord has none when absent" },
       { "inversion",
          "Inversion of the chord (-16 to 16), within the range of the chord" } }
  },
    "Returns nothing.",
    [] (
      OperationContext &ctx, IndexParam index, MusicalNoteParam root_note,
      EnumParam<dsp::ChordType>       chord_type,
      EnumParam<dsp::ChordAccent>     chord_accent,
      OptionalParam<MusicalNoteParam> bass_note,
      ChordInversionParam             inversion) -> OperationReport {
      return detail::set_chord_pad_descriptor (
        ctx, index.value (), root_note.value (), chord_type.value (),
        chord_accent.value (), bass_note.value (), inversion.value ());
    });
  return operation;
}

/**
 * Removes one chord pad. Edit; takes the position of the pad. Refuses
 * with OutOfRange when the position does not name a pad, and with
 * Unavailable in a session that has no chord pad bank. One undo step,
 * "Remove Chord Pad".
 */
inline const auto &
chord_pad_remove_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, kChordPadRemoveId, "Remove one chord pad",
    std::array<ParamSpec, 1>{
      { { "index", "Position of the chord pad, counting from 0" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, IndexParam index) -> OperationReport {
      return detail::remove_chord_pad (ctx, index.value ());
    });
  return operation;
}

/**
 * Moves one chord pad to another position. Edit; takes the current and
 * the new position. A move to the current position returns applied
 * without pushing a command. Refuses with OutOfRange when either
 * position does not name a pad, and with Unavailable in a session that
 * has no chord pad bank. One undo step, "Move Chord Pad".
 */
inline const auto &
chord_pad_move_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, kChordPadMoveId,
    "Move one chord pad to another position",
    std::array<ParamSpec, 2>{
      { { "from", "Current position of the chord pad, counting from 0" },
       { "to", "New position of the chord pad, counting from 0" } }
  },
    "Returns nothing.",
    [] (OperationContext &ctx, IndexParam from, IndexParam to) -> OperationReport {
      return detail::move_chord_pad (ctx, from.value (), to.value ());
    });
  return operation;
}

/**
 * Transposes every chord pad. Edit; takes a number of semitones (-127
 * to 127). Raises or lowers the root note and the bass note of each
 * pad, with wrap-around within an octave; chord types, accents and
 * inversions stay. Returns applied without pushing a command when the
 * bank is empty or the shift leaves every pad unchanged. Refuses with
 * Unavailable in a session that has no chord pad bank. One undo step,
 * "Transpose Chord Pads".
 */
inline const auto &
chord_pad_transpose_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, kChordPadTransposeId, "Transpose every chord pad",
    std::array<ParamSpec, 1>{
      { { "semitones",
          "Number of semitones to raise every chord by; "
          "a negative number lowers it (-127 to 127)" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, BoundedIntParam<-127, 127> semitones)
      -> OperationReport {
      return detail::transpose_chord_pads (ctx, semitones.value ());
    });
  return operation;
}

/**
 * Replaces every chord pad with the diatonic triads of a scale. Edit;
 * takes the scale type and root note. Each triad becomes a pad with
 * the triad's root and chord type, no accent, no bass and inversion 0.
 * Returns applied without pushing a command when the pads already have
 * that content. Refuses with Unsupported when the scale has no
 * diatonic triads, and with Unavailable in a session that has no chord
 * pad bank. One undo step, "Apply Scale Preset".
 */
inline const auto &
chord_pad_apply_scale_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, kChordPadApplyScaleId,
    "Replace the chord pads with the diatonic triads of a scale",
    std::array<ParamSpec, 2>{
      { { "scale_type", "Type of the scale" },
       { "root_note", "Root note of the scale" } }
  },
    "Returns nothing.",
    [] (
      OperationContext &ctx, EnumParam<dsp::MusicalScale::ScaleType> scale_type,
      MusicalNoteParam root_note) -> OperationReport {
      return detail::apply_scale_to_chord_pads (
        ctx, scale_type.value (), root_note.value ());
    });
  return operation;
}

/**
 * Replaces every chord pad. Edit; takes the new pads (0 to 1000), each
 * with a root note, chord type, chord accent, inversion (-16 to 16,
 * within the range of its chord) and optionally a bass note. An empty
 * list clears the bank. Returns applied without pushing a command when
 * the bank already has that content. Refuses with OutOfRange when an
 * inversion is outside the range of its chord, and with Unavailable in
 * a session that has no chord pad bank. One undo step, "Replace Chord
 * Pads".
 */
inline const auto &
chord_pad_set_chords_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit, kChordPadSetChordsId, "Replace every chord pad",
    std::array<ParamSpec, 1>{
      { { "chords", "The new chord pads (0 to 1000)" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, ChordPadSpecsParam chords) -> OperationReport {
      return detail::set_chord_pads (ctx, chords.value ());
    });
  return operation;
}

std::vector<Operation>
make_chord_pad_operations ();

} // namespace zrythm::operations
