// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/chord_pad_table.h"
#include "dsp/midi_event.h"
#include "dsp/midi_event_buffer.h"
#include "utils/midi.h"
#include "utils/units.h"

namespace zrythm::dsp
{

void
expand_chord_pad_notes (
  dsp::MidiEventBuffer                               &dest,
  const dsp::MidiEventBuffer                         &src,
  const ChordPadTable                                &pads,
  midi_byte_t                                         velocity,
  std::pair<units::sample_u32_t, units::sample_u32_t> range) noexcept
{
  // A note message has a status byte, a note number and a velocity
  constexpr auto note_message_size = 3uz;
  const auto [start, end] = range;
  for (const auto &src_ev : src)
    {
      const auto time = src_ev.time ();
      const auto data = src_ev.data ();
      const bool in_range = time >= start && time < end;
      if (!in_range || data.size () < note_message_size)
        {
          continue;
        }

      const bool is_note_on = utils::midi::midi_is_note_on (data);
      const bool is_note = is_note_on || utils::midi::midi_is_note_off (data);
      if (!is_note)
        {
          continue;
        }

      const auto pitches =
        pads.pitches_for_note (utils::midi::midi_get_note_number (data));
      if (!pitches.has_value ())
        {
          continue;
        }

      // A chord is appended whole when it fits into dest
      const bool chord_fits =
        dest.size_in_bytes ()
          + pitches->size ()
              * (dsp::MidiEventBuffer::kHeaderSize + note_message_size)
        <= dest.capacity ();
      if (!chord_fits)
        {
          continue;
        }

      for (const auto pitch : *pitches)
        {
          const auto ev =
            is_note_on
              ? dsp::midi_event::make_note_on (0, pitch, velocity, time)
              : dsp::midi_event::make_note_off_with_default_velocity (
                  0, pitch, time);
          dest.push_back (ev.time_, ev.data ());
        }
    }
}

} // namespace zrythm::dsp
