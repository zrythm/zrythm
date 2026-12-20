// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <utility>

#include "dsp/chord_descriptor.h"
#include "dsp/midi_event_buffer.h"
#include "utils/midi.h"
#include "utils/units.h"

namespace zrythm::dsp
{

/**
 * @brief The notes that the chord pads play when a MIDI note triggers them.
 *
 * Slot i belongs to the note kBasePadNote + i. A slot without a chord
 * triggers no notes.
 */
struct ChordPadTable
{
  /** MIDI note number of the first chord pad that a note triggers (C3). */
  static constexpr midi_byte_t kBasePadNote = 60;

  /** Number of chord pads that MIDI notes trigger. */
  static constexpr int kTriggerablePadCount = 12;

  struct Slot
  {
    bool                          has_chord{};
    ChordDescriptor::ChordPitches pitches;
  };

  std::array<Slot, kTriggerablePadCount> slots{};

  /**
   * @brief The notes of the chord pad that @p note_number triggers.
   *
   * @return The notes, or std::nullopt when the note triggers no pad or the
   * pad has no chord.
   */
  std::optional<ChordDescriptor::ChordPitches>
  pitches_for_note (midi_byte_t note_number) const noexcept
  {
    if (
      note_number < kBasePadNote
      || note_number >= kBasePadNote + kTriggerablePadCount)
      return std::nullopt;

    const auto &slot = slots[note_number - kBasePadNote];
    if (!slot.has_chord)
      return std::nullopt;

    return slot.pitches;
  }
};

/**
 * @brief Appends to @p dest the notes of the chord pads that the note events
 * of @p src trigger.
 *
 * A note-on becomes a note-on of each note of its chord pad, with @p velocity.
 * A note-off becomes a note-off of each note, with the default release
 * velocity. Events outside @p range, events that are not note messages of
 * 3 bytes and events that trigger no chord pad are skipped. A chord whose
 * notes do not fit into @p dest together is skipped as a whole.
 */
void
expand_chord_pad_notes (
  dsp::MidiEventBuffer                               &dest,
  const dsp::MidiEventBuffer                         &src,
  const ChordPadTable                                &pads,
  midi_byte_t                                         velocity,
  std::pair<units::sample_u32_t, units::sample_u32_t> range) noexcept
  [[clang::nonblocking]];

} // namespace zrythm::dsp
