// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <map>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "dsp/graph_node.h"
#include "dsp/midi_event.h"
#include "dsp/midi_event_buffer.h"
#include "dsp/rendered_clip.h"
#include "dsp/rendered_clip_reader.h"
#include "dsp/tempo_map.h"
#include "dsp/tick_types.h"
#include "utils/float_ranges.h"
#include "utils/midi.h"
#include "utils/units.h"

#include <au/math.hh>
#include <au/quantity.hh>

namespace zrythm::dsp
{

namespace
{

/** Returns the gain of @p fade at the timeline sample @p at. */
float
get_fade_gain (const AudioFade &fade, units::sample_t at) noexcept
{
  if (at <= fade.start)
    return fade.start_higher ? 1.f : 0.f;
  if (at >= fade.end)
    return fade.start_higher ? 0.f : 1.f;
  // The position inside the ramp, from 0 at its first sample to 1 at its
  // last sample.
  const auto ramp_length = max (
    units::sample_t{ units::samples (1) },
    (fade.end - fade.start) - units::samples (1));
  const auto position = au::as_raw_number (
    static_cast<units::precise_sample_t> (at - fade.start) / ramp_length);
  return static_cast<float> (fade.curve.get_normalized_y (
    std::clamp (position, 0.0, 1.0), fade.start_higher));
}

/**
 * @brief Returns the end of the part of a run that starts at @p part_start.
 *
 * A run of samples is read in parts that end at the boundaries of its
 * fades. The part ends at @p run_end, or at the first start or end of a
 * fade of @p fades that lies after @p part_start and before @p run_end.
 */
units::sample_t
get_part_end (
  std::span<const AudioFade> fades,
  units::sample_t            part_start,
  units::sample_t            run_end) noexcept
{
  auto part_end = run_end;
  for (const auto &fade : fades)
    {
      for (const auto boundary : { fade.start, fade.end })
        {
          if (boundary > part_start && boundary < run_end)
            part_end = min (part_end, boundary);
        }
    }
  return part_end;
}

/**
 * @brief Returns whether every fade of @p fades has gain 1 over
 * [@p from, @p to).
 *
 * Outside its ramp, a fade-in has gain 0 before its start and gain 1 from
 * its end on. A fade-out has gain 1 up to its start and gain 0 from its end
 * on.
 */
bool
is_gain_one (
  std::span<const AudioFade> fades,
  units::sample_t            from,
  units::sample_t            to) noexcept
{
  return std::ranges::all_of (fades, [from, to] (const AudioFade &fade) {
    if (to <= fade.start)
      {
        return fade.start_higher;
      }
    if (from >= fade.end)
      {
        return !fade.start_higher;
      }
    return false;
  });
}

/**
 * @brief Adds @p count samples of @p clip to @p out, with the gains of
 * @p fades applied.
 *
 * The samples lie in @p clip from the buffer index @p source_index on. The
 * first of them is the timeline sample @p at and lands in @p out at the
 * buffer index @p dest_index.
 *
 * The samples are added in parts that end at the boundaries of the fades.
 * A part over which every fade has gain 1 is added with one vector
 * operation. Over any other part, each sample gets the product of the
 * gains of the fades.
 */
void
add_run (
  const RenderedAudioClip   &clip,
  units::sample_t            source_index,
  units::sample_t            count,
  units::sample_t            at,
  units::sample_t            dest_index,
  std::span<const AudioFade> fades,
  StereoOutput               out) noexcept
{
  const auto &samples = clip.samples;
  const auto source_offset = static_cast<int> (source_index.in (units::samples));
  const auto * left_source = samples.getReadPointer (0, source_offset);
  const auto * right_source = samples.getReadPointer (1, source_offset);
  auto *       left_dest = out.left.data () + dest_index.in (units::samples);
  auto *       right_dest = out.right.data () + dest_index.in (units::samples);

  const auto run_end = at + count;
  auto       part_start = at;
  while (part_start < run_end)
    {
      const auto part_end = get_part_end (fades, part_start, run_end);
      // Where the part starts inside the run, and how long it is.
      const auto part_offset = part_start - at;
      const auto part_length = part_end - part_start;

      if (is_gain_one (fades, part_start, part_end))
        {
          const auto first = static_cast<std::size_t> (
            (dest_index + part_offset).in (units::samples));
          const auto frames =
            static_cast<std::size_t> (part_length.in (units::samples));
          utils::float_ranges::add2 (
            out.left.subspan (first, frames),
            { left_source + part_offset.in (units::samples), frames });
          utils::float_ranges::add2 (
            out.right.subspan (first, frames),
            { right_source + part_offset.in (units::samples), frames });
        }
      else
        {
          for (
            const auto i : std::views::iota (
              std::size_t{ 0 },
              static_cast<std::size_t> (part_length.in (units::samples))))
            {
              const auto in_run =
                part_offset + units::samples (static_cast<std::int64_t> (i));
              float gain = 1.f;
              for (const auto &fade : fades)
                gain *= get_fade_gain (fade, at + in_run);
              const auto index =
                static_cast<std::size_t> (in_run.in (units::samples));
              left_dest[index] += left_source[index] * gain;
              right_dest[index] += right_source[index] * gain;
            }
        }

      part_start = part_end;
    }
}

} // anonymous namespace

ReadBlock
ReadBlock::from (const graph::ProcessBlockInfo &time_nfo) noexcept
{
  const auto start = static_cast<units::sample_t> (time_nfo.transport_position_);
  return ReadBlock{
    .start = start,
    .end = start + static_cast<units::sample_t> (time_nfo.nframes_),
    .buffer_offset = time_nfo.buffer_offset_,
  };
}

units::sample_u32_t
ReadBlock::get_timestamp_at (units::sample_t at) const noexcept
{
  const auto frames = max (units::samples (0), end - start);
  const auto in_block = clamp (
    at - start, units::samples (0),
    max (units::samples (0), frames - units::samples (1)));
  return (buffer_offset + in_block).as<std::uint32_t> (units::samples);
}

bool
read_midi_range (
  const RenderedMidiClip &clip,
  TimelineTick            start_tick,
  const TempoMap         &tempo_map,
  ReadRange               range,
  ReadBlock               block,
  MidiEventBuffer        &out) noexcept
{
  bool       emitted_note_on = false;
  const auto range_end = min (range.to, range.end.value_or (range.to));
  if (range_end <= range.from)
    return emitted_note_on;

  const auto tick_at = [&tempo_map] (units::sample_t at) {
    return tempo_map.samples_to_tick (static_cast<units::precise_sample_t> (at));
  };
  const auto position_at = [&tick_at, &start_tick] (units::sample_t at) {
    return tick_at (at) - start_tick;
  };
  // Events are placed at the whole sample their tick rounds to. A margin of
  // one sample's worth of ticks makes the pass reads cover the events whose
  // sample lies at the edge of the range.
  const auto margin = std::max (
    tick_at (range.from + units::samples (1)) - tick_at (range.from),
    tick_at (range_end + units::samples (1)) - tick_at (range_end));
  const auto first_position = position_at (range.from) - margin;
  const auto position_end = position_at (range_end) + margin;
  // The read starts inside the pass that plays at the start of the range,
  // also when the margin lies before that pass. A clip with one pass has
  // no pass before the clip start, so the read then starts at the clip
  // start at the earliest.
  const auto first_pass = clip.pass_at (position_at (range.from));
  auto       position =
    first_pass.has_value ()
      ? std::max (first_position, first_pass->start)
      : std::max (first_position, TimelineTick{});

  while (position < position_end)
    {
      const auto pass = clip.pass_at (position);
      if (!pass.has_value ())
        break;
      const auto piece_end = std::min (position_end, pass->end);
      const auto from_in_pass = position - pass->start;
      // The margin reaches past the end of the piece, and a pass holds no
      // event beyond its own end.
      const auto to_in_pass =
        std::min (piece_end - pass->start + margin, pass->end - pass->start);
      // The times of the events to read, in ticks from the start of the
      // pass.
      const auto from_time = (from_in_pass - margin).asQuantity ();
      const auto to_time = to_in_pass.asQuantity ();
      auto       it = std::ranges::lower_bound (
        pass->events, from_time, {}, &TickBasedMidiEvent::time_);
      for (; it != pass->events.end () && it->time_ < to_time; ++it)
        {
          const auto event_tick = TimelineTick{
            (start_tick + pass->start).asQuantity () + it->time_
          };
          // Events before the timeline start are left out.
          if (event_tick < TimelineTick{})
            continue;
          const auto event_sample =
            tempo_map.tick_to_samples_rounded (event_tick);
          if (event_sample < range.from || event_sample >= range_end)
            continue;
          const auto added =
            out.push_back (block.get_timestamp_at (event_sample), it->data ());
          if (
            added && it->data ().size () >= 3
            && utils::midi::midi_is_note_on (it->data ()))
            emitted_note_on = true;
        }
      position = piece_end;
    }
  return emitted_note_on;
}

std::vector<TickBasedMidiEvent>
get_note_offs_at (const RenderedMidiClip &clip, TimelineTick clip_offset)
{
  // Channel and pitch of every note that is on, with how many note-ons hold
  // it.
  std::map<std::pair<int, int>, int> sounding;
  auto                               position = TimelineTick{};
  while (position < clip_offset)
    {
      const auto pass = clip.pass_at (position);
      if (!pass.has_value ())
        break;
      const auto piece_end = std::min (clip_offset, pass->end);
      const auto from_in_pass = position - pass->start;
      const auto to_in_pass = piece_end - pass->start;
      const auto from_time = from_in_pass.asQuantity ();
      const auto to_time = to_in_pass.asQuantity ();
      auto       it = std::ranges::lower_bound (
        pass->events, from_time, {}, &TickBasedMidiEvent::time_);
      for (; it != pass->events.end () && it->time_ < to_time; ++it)
        {
          const auto data = it->data ();
          if (data.size () < 2)
            continue;
          const auto channel = data[0] & 0x0F;
          if (data.size () >= 3 && utils::midi::midi_is_note_on (data))
            {
              ++sounding[std::pair (channel, static_cast<int> (data[1]))];
            }
          else if (data.size () >= 3 && utils::midi::midi_is_note_off (data))
            {
              const auto key = std::pair (channel, static_cast<int> (data[1]));
              const auto found = sounding.find (key);
              if (found != sounding.end () && --found->second <= 0)
                sounding.erase (found);
            }
          else if (utils::midi::midi_is_all_notes_off (data))
            {
              std::erase_if (sounding, [channel] (const auto &entry) {
                return entry.first.first == channel;
              });
            }
        }
      position = piece_end;
    }

  // One note-off for each note-on that holds a sounding note.
  return sounding | std::views::transform ([clip_offset] (const auto &held_note) {
           const auto &[key, count] = held_note;
           return std::views::repeat (
             midi_event::make_note_off_with_default_velocity (
               static_cast<midi_byte_t> (key.first),
               static_cast<midi_byte_t> (key.second), clip_offset.asQuantity ()),
             static_cast<std::size_t> (count));
         })
         | std::views::join | std::ranges::to<std::vector> ();
}

void
read_audio_range (
  const RenderedAudioClip   &clip,
  units::sample_t            start_sample,
  ReadRange                  range,
  ReadBlock                  block,
  std::span<const AudioFade> fades,
  StereoOutput               out) noexcept
{
  assert (clip.samples.getNumChannels () == 2);

  const auto range_end = min (range.to, range.end.value_or (range.to));
  if (range_end <= range.from)
    return;

  const auto frames =
    units::samples (static_cast<int64_t> (clip.samples.getNumSamples ()));
  const auto span_frames = min (
    units::samples (static_cast<int64_t> (out.left.size ())),
    units::samples (static_cast<int64_t> (out.right.size ())));

  auto at = range.from;
  while (at < range_end)
    {
      const auto clip_offset = at - start_sample;
      const auto pass = clip.pass_at (clip_offset);
      if (!pass.has_value ())
        break;
      const auto piece_end = min (range_end, start_sample + pass->end);
      const auto source_index = pass->source_start + (clip_offset - pass->start);
      const auto available =
        min (piece_end - at, max (units::samples (0), frames - source_index));
      const auto dest_index = block.buffer_offset + (at - block.start);
      const auto room = max (units::samples (0), span_frames - dest_index);
      const auto count = min (available, room);
      if (count > units::samples (0))
        {
          add_run (clip, source_index, count, at, dest_index, fades, out);
        }
      at = piece_end;
    }
}

} // namespace zrythm::dsp
