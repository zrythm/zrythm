// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <ranges>
#include <utility>
#include <vector>

#include "dsp/chord_descriptor.h"
#include "dsp/chord_pad_table.h"
#include "dsp/midi_event.h"
#include "dsp/midi_event_buffer.h"
#include "utils/midi.h"
#include "utils/units.h"

#include <gtest/gtest.h>

namespace zrythm::dsp
{
namespace
{
/** The notes of the note-on or note-off events in @p events, sorted. */
std::vector<midi_byte_t>
sorted_note_numbers (const MidiEventBuffer &events, bool note_on)
{
  auto notes =
    events | std::views::filter ([note_on] (const auto &event) {
      return utils::midi::midi_is_note_on (event.data ()) == note_on;
    })
    | std::views::transform ([] (const auto &event) {
        return utils::midi::midi_get_note_number (event.data ());
      })
    | std::ranges::to<std::vector> ();
  std::ranges::sort (notes);
  return notes;
}
} // namespace

TEST (ChordPadTableTest, PitchesForNoteReturnsTheChordOfTheTriggeredPad)
{
  const ChordDescriptor chord (MusicalNote::C, ChordType::Major);
  ChordPadTable         pads;
  pads.slots[11].has_chord = true;
  pads.slots[11].pitches = chord.getMidiPitches ();

  EXPECT_EQ (pads.pitches_for_note (71), chord.getMidiPitches ());
  // This pad has no chord
  EXPECT_FALSE (pads.pitches_for_note (70).has_value ());
  // Notes below the first pad and above the last pad trigger no pad
  EXPECT_FALSE (pads.pitches_for_note (59).has_value ());
  EXPECT_FALSE (pads.pitches_for_note (72).has_value ());
}

TEST (ChordPadTableTest, ExpandChordPadNotesReplacesANoteWithTheChordNotes)
{
  const ChordDescriptor chord (MusicalNote::C, ChordType::Major);
  ChordPadTable         pads;
  pads.slots[11].has_chord = true;
  pads.slots[11].pitches = chord.getMidiPitches ();

  auto src = MidiEventBuffer::make_reserved ();
  // Triggers the chord pad
  const auto note_on = midi_event::make_note_on (0, 71, 100, units::samples (0));
  src.push_back (note_on.time_, note_on.data ());
  const auto note_off = midi_event::make_note_off_with_default_velocity (
    0, 71, units::samples (10));
  src.push_back (note_off.time_, note_off.data ());
  // Triggers no chord pad
  const auto unassigned =
    midi_event::make_note_on (0, 61, 100, units::samples (15));
  src.push_back (unassigned.time_, unassigned.data ());
  // Lies outside the range below
  const auto late = midi_event::make_note_on (0, 71, 100, units::samples (30));
  src.push_back (late.time_, late.data ());

  auto dest = MidiEventBuffer::make_reserved ();
  expand_chord_pad_notes (
    dest, src, pads, 100,
    std::pair{ units::samples (0u), units::samples (20u) });

  // The chord has 3 notes: 3 note-ons and 3 note-offs
  ASSERT_EQ (dest.size (), 6u);
  const std::array chord_notes{ 48, 52, 55 };
  EXPECT_TRUE (
    std::ranges::equal (sorted_note_numbers (dest, true), chord_notes));
  EXPECT_TRUE (
    std::ranges::equal (sorted_note_numbers (dest, false), chord_notes));
  for (const auto &event : dest)
    {
      if (utils::midi::midi_is_note_on (event.data ()))
        {
          EXPECT_EQ (utils::midi::midi_get_velocity (event.data ()), 100);
        }
    }
}

TEST (ChordPadTableTest, ExpandChordPadNotesSkipsEventsThatAreNotNoteMessages)
{
  const ChordDescriptor chord (MusicalNote::C, ChordType::Major);
  ChordPadTable         pads;
  pads.slots[11].has_chord = true;
  pads.slots[11].pitches = chord.getMidiPitches ();

  auto src = MidiEventBuffer::make_reserved ();
  // Its controller number is the note number of a chord pad
  const auto control_change =
    midi_event::make_control_change (0, 71, 0, units::samples (0u));
  src.push_back (control_change.time_, control_change.data ());
  const std::array<midi_byte_t, 1> clock{ utils::midi::MIDI_CLOCK_BEAT };
  src.push_back (units::samples (1u), clock);
  // A note-on without its velocity byte
  const std::array<midi_byte_t, 2> short_note_on{
    utils::midi::MIDI_CH1_NOTE_ON, 71
  };
  src.push_back (units::samples (2u), short_note_on);
  const auto note_on =
    midi_event::make_note_on (0, 71, 100, units::samples (3u));
  src.push_back (note_on.time_, note_on.data ());

  auto dest = MidiEventBuffer::make_reserved ();
  expand_chord_pad_notes (
    dest, src, pads, 100,
    std::pair{ units::samples (0u), units::samples (20u) });

  // Only the note-on triggers its chord
  ASSERT_EQ (dest.size (), 3u);
  const std::array chord_notes{ 48, 52, 55 };
  EXPECT_TRUE (
    std::ranges::equal (sorted_note_numbers (dest, true), chord_notes));
}

TEST (ChordPadTableTest, ExpandChordPadNotesSkipsAChordThatDoesNotFitAsAWhole)
{
  ChordPadTable pads;
  pads.slots[11].has_chord = true;
  pads.slots[11].pitches.count = 3;
  pads.slots[11].pitches.data = { 48, 52, 55 };
  pads.slots[10].has_chord = true;
  pads.slots[10].pitches.count = 1;
  pads.slots[10].pitches.data = { 72 };

  auto src = MidiEventBuffer::make_reserved ();
  // Triggers the chord of 3 notes
  const auto triad = midi_event::make_note_on (0, 71, 100, units::samples (0u));
  src.push_back (triad.time_, triad.data ());
  // Triggers the chord of 1 note
  const auto single_note =
    midi_event::make_note_on (0, 70, 100, units::samples (5u));
  src.push_back (single_note.time_, single_note.data ());

  // The destination has room for 3 note events and holds one of them, so
  // the chord of 3 notes does not fit and the chord of 1 note fits
  constexpr auto note_event_bytes = MidiEventBuffer::kHeaderSize + 3;
  auto           dest = MidiEventBuffer{};
  dest.reserve (3 * note_event_bytes);
  ASSERT_EQ (dest.capacity (), 3 * note_event_bytes);
  const auto existing =
    midi_event::make_note_on (0, 40, 100, units::samples (0));
  ASSERT_TRUE (dest.push_back (existing.time_, existing.data ()));

  expand_chord_pad_notes (
    dest, src, pads, 100,
    std::pair{ units::samples (0u), units::samples (20u) });

  ASSERT_EQ (dest.size (), 2u);
  const std::array expected_notes{ 40, 72 };
  EXPECT_TRUE (
    std::ranges::equal (sorted_note_numbers (dest, true), expected_notes));
}

} // namespace zrythm::dsp
