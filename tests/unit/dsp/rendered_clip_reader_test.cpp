// SPDX-FileCopyrightText: © 2026-2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

#include "dsp/curve.h"
#include "dsp/graph_node.h"
#include "dsp/midi_event.h"
#include "dsp/midi_event_buffer.h"
#include "dsp/rendered_clip.h"
#include "dsp/rendered_clip_reader.h"
#include "dsp/tempo_map.h"
#include "dsp/tick_types.h"
#include "utils/midi.h"
#include "utils/units.h"

#include <gtest/gtest.h>

namespace zrythm::dsp
{

namespace
{

constexpr auto kSampleRate = units::sample_rate (44100.0);

/**
 * @brief Returns a stereo buffer with the left channel set to @p values and
 * the right channel set to their negatives.
 */
juce::AudioSampleBuffer
make_stereo_buffer (std::span<const float> values)
{
  juce::AudioSampleBuffer buffer (2, static_cast<int> (values.size ()));
  for (const auto i : std::views::iota (std::size_t{ 0 }, values.size ()))
    {
      buffer.setSample (0, static_cast<int> (i), values[i]);
      buffer.setSample (1, static_cast<int> (i), -values[i]);
    }
  return buffer;
}

struct AudioReadOutput
{
  juce::AudioSampleBuffer buffer;
};

/**
 * @brief Reads @p clip through read_audio_range() into a buffer that holds
 * the whole @p block.
 */
AudioReadOutput
read_audio (
  const RenderedAudioClip   &clip,
  units::sample_t            start_sample,
  ReadRange                  range,
  ReadBlock                  block,
  std::span<const AudioFade> fades = {})
{
  AudioReadOutput out;
  const auto      frames_i64 =
    static_cast<int64_t> (block.buffer_offset.in (units::samples))
    + (block.end - block.start).in (units::samples);
  const auto frames = static_cast<int> (frames_i64);
  out.buffer.setSize (2, frames);
  out.buffer.clear ();
  const auto left = std::span (
    out.buffer.getWritePointer (0), static_cast<std::size_t> (frames));
  const auto right = std::span (
    out.buffer.getWritePointer (1), static_cast<std::size_t> (frames));
  read_audio_range (
    clip, start_sample, range, block, fades,
    StereoOutput{ .left = left, .right = right });
  return out;
}

std::vector<midi_byte_t>
get_pitches (const MidiEventBuffer &events)
{
  return events | std::views::transform ([] (const MidiEventView &event) {
           return utils::midi::midi_get_note_number (event.data ());
         })
         | std::ranges::to<std::vector> ();
}

std::vector<int64_t>
get_event_times (const MidiEventBuffer &events)
{
  return events | std::views::transform ([] (const MidiEventView &event) {
           return static_cast<int64_t> (event.time ().in (units::samples));
         })
         | std::ranges::to<std::vector> ();
}

} // namespace

// ========== RenderedMidiClip::pass_at tests ==========

TEST (RenderedMidiClipTest, PassAtReturnsTheIntroPass)
{
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (4.0) };
  clip.loop_length = TimelineTick{ units::ticks (2.0) };
  clip.intro_events.push_back (
    midi_event::make_note_on (0, 60, 100, units::ticks (1.0)));

  const auto pass = clip.pass_at (TimelineTick{ units::ticks (1.0) });

  ASSERT_TRUE (pass.has_value ());
  EXPECT_EQ (pass->start, TimelineTick{ units::ticks (0.0) });
  EXPECT_EQ (pass->end, TimelineTick{ units::ticks (4.0) });
  ASSERT_EQ (pass->events.size (), 1u);
  EXPECT_EQ (pass->events[0].time_, units::ticks (1.0));
}

TEST (RenderedMidiClipTest, PassAtReturnsTheLoopPassAndRepeats)
{
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (4.0) };
  clip.loop_length = TimelineTick{ units::ticks (2.0) };
  clip.loop_events.push_back (
    midi_event::make_note_on (0, 64, 100, units::ticks (0.0)));

  // First loop pass.
  const auto first = clip.pass_at (TimelineTick{ units::ticks (5.0) });
  ASSERT_TRUE (first.has_value ());
  EXPECT_EQ (first->start, TimelineTick{ units::ticks (4.0) });
  EXPECT_EQ (first->end, TimelineTick{ units::ticks (6.0) });
  ASSERT_EQ (first->events.size (), 1u);

  // A later loop pass.
  const auto later = clip.pass_at (TimelineTick{ units::ticks (9.0) });
  ASSERT_TRUE (later.has_value ());
  EXPECT_EQ (later->start, TimelineTick{ units::ticks (8.0) });
  EXPECT_EQ (later->end, TimelineTick{ units::ticks (10.0) });
  ASSERT_EQ (later->events.size (), 1u);
}

TEST (RenderedMidiClipTest, PassAtBeforeTheClipStartUsesTheLoopPass)
{
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (4.0) };
  clip.loop_length = TimelineTick{ units::ticks (2.0) };
  clip.loop_events.push_back (
    midi_event::make_note_on (0, 64, 100, units::ticks (0.0)));

  // One tick before the clip start lies in the loop pass that ends there.
  const auto pass = clip.pass_at (TimelineTick{ units::ticks (-1.0) });

  ASSERT_TRUE (pass.has_value ());
  EXPECT_EQ (pass->start, TimelineTick{ units::ticks (-2.0) });
  EXPECT_EQ (pass->end, TimelineTick{ units::ticks (0.0) });
  ASSERT_EQ (pass->events.size (), 1u);
}

TEST (RenderedMidiClipTest, PassAtJustBeforeTheClipStartEndsAtTheClipStart)
{
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (300.0) };
  clip.loop_length = TimelineTick{ units::ticks (200.0) };

  // The loop pass that holds a position just before the clip start also
  // covers the start of the first pass. It ends at the clip start.
  const auto pass = clip.pass_at (TimelineTick{ units::ticks (-0.02) });

  ASSERT_TRUE (pass.has_value ());
  EXPECT_EQ (pass->start, TimelineTick{ units::ticks (-100.0) });
  EXPECT_EQ (pass->end, TimelineTick{ units::ticks (0.0) });
}

TEST (RenderedMidiClipTest, PassAtWithoutALoopPassReturnsTheFirstPass)
{
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (4.0) };
  clip.loop_length = TimelineTick{ units::ticks (0.0) };

  // A clip with no loop pass plays its first pass once.
  const auto pass = clip.pass_at (TimelineTick{ units::ticks (1.0) });
  ASSERT_TRUE (pass.has_value ());
  EXPECT_EQ (pass->start, TimelineTick{ units::ticks (0.0) });
  EXPECT_EQ (pass->end, TimelineTick{ units::ticks (4.0) });

  EXPECT_FALSE (clip.pass_at (TimelineTick{ units::ticks (4.0) }).has_value ());
  EXPECT_FALSE (clip.pass_at (TimelineTick{ units::ticks (-1.0) }).has_value ());
}

// ========== RenderedAudioClip::pass_at tests ==========

TEST (RenderedAudioClipTest, PassAtReturnsTheIntroPass)
{
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (std::array{ 1.f, 2.f, 3.f, 4.f, 10.f, 20.f }),
    .intro_length = units::samples (4),
    .loop_length = units::samples (2),
  };

  const auto pass = clip.pass_at (units::samples (1));

  ASSERT_TRUE (pass.has_value ());
  EXPECT_EQ (pass->start, units::samples (0));
  EXPECT_EQ (pass->end, units::samples (4));
  EXPECT_EQ (pass->source_start, units::samples (0));
}

TEST (RenderedAudioClipTest, PassAtReturnsTheLoopPassAndRepeats)
{
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (std::array{ 1.f, 2.f, 3.f, 4.f, 10.f, 20.f }),
    .intro_length = units::samples (4),
    .loop_length = units::samples (2),
  };

  const auto first = clip.pass_at (units::samples (4));
  ASSERT_TRUE (first.has_value ());
  EXPECT_EQ (first->start, units::samples (4));
  EXPECT_EQ (first->end, units::samples (6));
  EXPECT_EQ (first->source_start, units::samples (4));

  const auto second = clip.pass_at (units::samples (6));
  ASSERT_TRUE (second.has_value ());
  EXPECT_EQ (second->start, units::samples (6));
  EXPECT_EQ (second->end, units::samples (8));
  EXPECT_EQ (second->source_start, units::samples (4));

  const auto later = clip.pass_at (units::samples (9));
  ASSERT_TRUE (later.has_value ());
  EXPECT_EQ (later->start, units::samples (8));
  EXPECT_EQ (later->end, units::samples (10));
  EXPECT_EQ (later->source_start, units::samples (4));
}

TEST (RenderedAudioClipTest, PassAtBeforeTheClipStartUsesTheLoopPass)
{
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (std::array{ 1.f, 2.f, 3.f, 4.f, 10.f, 20.f }),
    .intro_length = units::samples (4),
    .loop_length = units::samples (2),
  };

  const auto pass = clip.pass_at (units::samples (-1));

  ASSERT_TRUE (pass.has_value ());
  EXPECT_EQ (pass->start, units::samples (-2));
  EXPECT_EQ (pass->end, units::samples (0));
  EXPECT_EQ (pass->source_start, units::samples (4));
}

TEST (RenderedAudioClipTest, PassAtJustBeforeTheClipStartEndsAtTheClipStart)
{
  // The first pass holds 4 samples and the loop pass 200.
  std::vector<float> values (204, 10.f);
  values[0] = 1.f;
  values[1] = 2.f;
  values[2] = 3.f;
  values[3] = 4.f;
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (values),
    .intro_length = units::samples (4),
    .loop_length = units::samples (200),
  };

  // The loop pass that holds a position just before the clip start also
  // covers the start of the first pass. It ends at the clip start.
  const auto pass = clip.pass_at (units::samples (-1));

  ASSERT_TRUE (pass.has_value ());
  EXPECT_EQ (pass->start, units::samples (-196));
  EXPECT_EQ (pass->end, units::samples (0));
}

TEST (RenderedAudioClipTest, PassAtUnrolledClip)
{
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (std::array{ 1.f, 2.f, 3.f, 4.f }),
    .intro_length = units::samples (4),
    .loop_length = units::samples (0),
  };
  EXPECT_FALSE (clip.repeats ());

  const auto pass = clip.pass_at (units::samples (1));
  ASSERT_TRUE (pass.has_value ());
  EXPECT_EQ (pass->start, units::samples (0));
  EXPECT_EQ (pass->end, units::samples (4));
  EXPECT_EQ (pass->source_start, units::samples (0));

  EXPECT_FALSE (clip.pass_at (units::samples (4)).has_value ());
  EXPECT_FALSE (clip.pass_at (units::samples (-1)).has_value ());
}

// ========== read_midi_range tests ==========

TEST (RenderedClipReaderTest, ReadMidiRangePlacesEventsWithTheTempoMap)
{
  const TempoMap   tempo_map (kSampleRate);
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (1.0) };
  clip.loop_length = TimelineTick{ units::ticks (1.0) };
  clip.intro_events.push_back (
    midi_event::make_note_on (0, 60, 100, units::ticks (0.0)));
  clip.loop_events.push_back (
    midi_event::make_note_on (0, 64, 100, units::ticks (0.0)));

  const auto sample_of_tick = [&tempo_map] (double ticks) {
    return tempo_map.tick_to_samples_rounded (
      TimelineTick{ units::ticks (ticks) });
  };
  const auto block = ReadBlock{
    .start = units::samples (0),
    .end = units::samples (100),
    .buffer_offset = units::samples (0u),
  };
  MidiEventBuffer out = MidiEventBuffer::make_reserved ();
  const auto      emitted_note_on = read_midi_range (
    clip, TimelineTick{}, tempo_map,
    ReadRange{
      .from = units::samples (0),
      .to = units::samples (100),
      .end = std::nullopt },
    block, out);

  // The intro note at tick 0 and the loop note at ticks 1 to 4.
  ASSERT_EQ (out.size (), 5u);
  const auto times = get_event_times (out);
  for (const auto i : std::views::iota (std::size_t{ 0 }, times.size ()))
    {
      EXPECT_EQ (
        times[i], sample_of_tick (static_cast<double> (i)).in (units::samples))
        << "Event " << i;
    }
  EXPECT_EQ (
    get_pitches (out), (std::vector<midi_byte_t>{ 60, 64, 64, 64, 64 }));
  EXPECT_TRUE (emitted_note_on);
}

TEST (RenderedClipReaderTest, ReadMidiRangeTimestampsRelativeToTheBlock)
{
  const TempoMap   tempo_map (kSampleRate);
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (1.0) };
  clip.loop_length = TimelineTick{ units::ticks (1.0) };
  clip.intro_events.push_back (
    midi_event::make_note_on (0, 60, 100, units::ticks (0.0)));
  clip.loop_events.push_back (
    midi_event::make_note_on (0, 64, 100, units::ticks (0.0)));

  const auto sample_of_tick = [&tempo_map] (double ticks) {
    return tempo_map.tick_to_samples_rounded (
      TimelineTick{ units::ticks (ticks) });
  };
  const auto block = ReadBlock{
    .start = sample_of_tick (1.0),
    .end = sample_of_tick (6.0),
    .buffer_offset = units::samples (16u),
  };
  MidiEventBuffer out = MidiEventBuffer::make_reserved ();
  const auto      emitted_note_on = read_midi_range (
    clip, TimelineTick{}, tempo_map,
    ReadRange{ .from = block.start, .to = block.end, .end = std::nullopt },
    block, out);

  // One event at each of the ticks 1 to 5.
  ASSERT_EQ (out.size (), 5u);
  const auto times = get_event_times (out);
  for (const auto i : std::views::iota (std::size_t{ 0 }, times.size ()))
    {
      const auto tick = static_cast<double> (i + 1);
      const auto expected = int64_t{
        16
      } + (sample_of_tick (tick) - block.start).in (units::samples);
      EXPECT_EQ (times[i], expected) << "Event " << i;
    }
  EXPECT_TRUE (emitted_note_on);
}

TEST (RenderedClipReaderTest, ReadMidiRangeFollowsATempoChange)
{
  TempoMap tempo_map (kSampleRate);
  tempo_map.add_tempo_event (
    units::ticks (4), units::bpm (240.0), TempoMap::CurveType::Constant);

  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (2.0) };
  clip.loop_length = TimelineTick{ units::ticks (2.0) };
  clip.intro_events.push_back (
    midi_event::make_note_on (0, 60, 100, units::ticks (0.0)));
  clip.loop_events.push_back (
    midi_event::make_note_on (0, 64, 100, units::ticks (0.0)));

  const auto sample_of_tick = [&tempo_map] (double ticks) {
    return tempo_map.tick_to_samples_rounded (
      TimelineTick{ units::ticks (ticks) });
  };
  // End halfway between the events of ticks 6 and 8.
  const auto range_end =
    sample_of_tick (6.0) + (sample_of_tick (8.0) - sample_of_tick (6.0)) / 2;
  const auto block = ReadBlock{
    .start = units::samples (0),
    .end = range_end,
    .buffer_offset = units::samples (0u),
  };
  MidiEventBuffer out = MidiEventBuffer::make_reserved ();
  EXPECT_TRUE (read_midi_range (
    clip, TimelineTick{}, tempo_map,
    ReadRange{ .from = block.start, .to = block.end, .end = std::nullopt },
    block, out));

  // Events at ticks 0, 2, 4 and 6. Tick 4 lies at the tempo change.
  ASSERT_EQ (out.size (), 4u);
  EXPECT_EQ (get_pitches (out), (std::vector<midi_byte_t>{ 60, 64, 64, 64 }));
  const auto times = get_event_times (out);
  for (const auto i : std::views::iota (std::size_t{ 0 }, times.size ()))
    {
      const auto tick = static_cast<double> (i == 0 ? 0 : 2 * i);
      EXPECT_EQ (times[i], sample_of_tick (tick).in (units::samples))
        << "Event " << i;
    }
}

TEST (RenderedClipReaderTest, ReadMidiRangeAtTheClipStartPlaysTheFirstPass)
{
  const TempoMap   tempo_map (kSampleRate);
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (300.0) };
  clip.loop_length = TimelineTick{ units::ticks (200.0) };
  clip.intro_events.push_back (
    midi_event::make_note_on (0, 60, 100, units::ticks (5.0)));
  clip.loop_events.push_back (
    midi_event::make_note_on (0, 64, 100, units::ticks (105.0)));

  // The sample of the clip start converts back to a tick just before the
  // clip start.
  const auto start_tick = TimelineTick{ units::ticks (17.0) };
  const auto start_sample = tempo_map.tick_to_samples_rounded (start_tick);
  ASSERT_LT (
    tempo_map.samples_to_tick (
      static_cast<units::precise_sample_t> (start_sample)),
    start_tick);

  const auto block = ReadBlock{
    .start = start_sample,
    .end = start_sample + units::samples (256),
    .buffer_offset = units::samples (0u),
  };
  MidiEventBuffer out = MidiEventBuffer::make_reserved ();
  EXPECT_TRUE (read_midi_range (
    clip, start_tick, tempo_map,
    ReadRange{ .from = block.start, .to = block.end, .end = std::nullopt },
    block, out));

  // Only the event of the first pass plays, 5 ticks after the clip start.
  // The event of the loop pass lies at the same tick in the loop pass that
  // ends at the clip start.
  ASSERT_EQ (out.size (), 1u);
  EXPECT_EQ (utils::midi::midi_get_note_number (out.front ().data ()), 60);
}

TEST (RenderedClipReaderTest, ReadMidiRangeStartsASinglePassAtTheClipStart)
{
  const TempoMap   tempo_map (kSampleRate);
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (200.0) };
  clip.loop_length = TimelineTick{ units::ticks (0.0) };
  clip.intro_events.push_back (
    midi_event::make_note_on (0, 60, 100, units::ticks (0.0)));

  // The sample of the clip start converts back to a tick just before the
  // clip start.
  const auto start_tick = TimelineTick{ units::ticks (17.0) };
  const auto start_sample = tempo_map.tick_to_samples_rounded (start_tick);
  ASSERT_LT (
    tempo_map.samples_to_tick (
      static_cast<units::precise_sample_t> (start_sample)),
    start_tick);

  const auto block = ReadBlock{
    .start = start_sample,
    .end = start_sample + units::samples (256),
    .buffer_offset = units::samples (0u),
  };
  MidiEventBuffer out = MidiEventBuffer::make_reserved ();
  EXPECT_TRUE (read_midi_range (
    clip, start_tick, tempo_map,
    ReadRange{ .from = start_sample, .to = block.end, .end = std::nullopt },
    block, out));

  // The event at the start of the first pass plays.
  ASSERT_EQ (out.size (), 1u);
  EXPECT_EQ (utils::midi::midi_get_note_number (out.front ().data ()), 60);
}

TEST (RenderedClipReaderTest, ReadMidiRangeStopsAtTheRangeEnd)
{
  const TempoMap   tempo_map (kSampleRate);
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (1.0) };
  clip.loop_length = TimelineTick{ units::ticks (1.0) };
  clip.intro_events.push_back (
    midi_event::make_note_on (0, 60, 100, units::ticks (0.0)));
  clip.loop_events.push_back (
    midi_event::make_note_on (0, 64, 100, units::ticks (0.0)));

  const auto block = ReadBlock{
    .start = units::samples (0),
    .end = units::samples (200),
    .buffer_offset = units::samples (0u),
  };
  MidiEventBuffer out = MidiEventBuffer::make_reserved ();
  EXPECT_TRUE (read_midi_range (
    clip, TimelineTick{}, tempo_map,
    ReadRange{
      .from = units::samples (0),
      .to = units::samples (200),
      .end = units::samples (50) },
    block, out));

  // The events of ticks 0, 1 and 2 land before sample 50. The event of tick
  // 3 lands after it.
  ASSERT_EQ (out.size (), 3u);
  const auto times = get_event_times (out);
  ASSERT_EQ (times.size (), 3u);
  for (const auto i : std::views::iota (std::size_t{ 0 }, times.size ()))
    {
      const auto expected =
        tempo_map
          .tick_to_samples_rounded (
            TimelineTick{ units::ticks (static_cast<double> (i)) })
          .in (units::samples);
      EXPECT_EQ (times[i], expected) << "Event " << i;
      EXPECT_LT (times[i], int64_t{ 50 });
    }
}

TEST (RenderedClipReaderTest, ReadMidiRangeReportsControlEventsWithoutNoteOns)
{
  const TempoMap   tempo_map (kSampleRate);
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (4.0) };
  clip.loop_length = TimelineTick{ units::ticks (4.0) };
  clip.intro_events.push_back (
    midi_event::make_control_change (0, 7, 100, units::ticks (1.0)));

  const auto block = ReadBlock{
    .start = units::samples (0),
    .end = units::samples (100),
    .buffer_offset = units::samples (0u),
  };
  MidiEventBuffer out = MidiEventBuffer::make_reserved ();
  EXPECT_FALSE (read_midi_range (
    clip, TimelineTick{}, tempo_map,
    ReadRange{
      .from = units::samples (0), .to = units::samples (100), .end = std::nullopt },
    block, out));

  ASSERT_EQ (out.size (), 1u);
  EXPECT_TRUE (utils::midi::midi_is_controller (out.front ().data ()));
}

TEST (RenderedClipReaderTest, ReadMidiRangeWithEmptyRangeIsANoOp)
{
  const TempoMap   tempo_map (kSampleRate);
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (1.0) };
  clip.loop_length = TimelineTick{ units::ticks (1.0) };
  clip.intro_events.push_back (
    midi_event::make_note_on (0, 60, 100, units::ticks (0.0)));

  const auto block = ReadBlock{
    .start = units::samples (10),
    .end = units::samples (10),
    .buffer_offset = units::samples (0u),
  };
  MidiEventBuffer out = MidiEventBuffer::make_reserved ();
  // The empty range adds nothing and no note-on.
  EXPECT_FALSE (read_midi_range (
    clip, TimelineTick{}, tempo_map,
    ReadRange{
      .from = units::samples (10), .to = units::samples (10), .end = std::nullopt },
    block, out));

  EXPECT_TRUE (out.empty ());
}

// ========== get_note_offs_at tests ==========

TEST (RenderedClipReaderTest, GetNoteOffsAtReturnsTheSoundingNotes)
{
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (4.0) };
  clip.loop_length = TimelineTick{ units::ticks (4.0) };
  clip.intro_events.push_back (
    midi_event::make_note_on (0, 60, 100, units::ticks (0.0)));
  clip.intro_events.push_back (
    midi_event::make_note_off_with_default_velocity (0, 60, units::ticks (2.0)));
  clip.intro_events.push_back (
    midi_event::make_note_on (1, 64, 100, units::ticks (1.0)));

  // At tick 1, only the note of pitch 60 sounds.
  const auto at_one =
    get_note_offs_at (clip, TimelineTick{ units::ticks (1.0) });
  ASSERT_EQ (at_one.size (), 1u);
  EXPECT_EQ (at_one[0].time_, units::ticks (1.0));
  EXPECT_TRUE (utils::midi::midi_is_note_off (at_one[0].data ()));
  EXPECT_EQ (utils::midi::midi_get_note_number (at_one[0].data ()), 60);

  // At tick 4, only the note of channel 1 and pitch 64 sounds.
  const auto at_four =
    get_note_offs_at (clip, TimelineTick{ units::ticks (4.0) });
  ASSERT_EQ (at_four.size (), 1u);
  EXPECT_EQ (at_four[0].time_, units::ticks (4.0));
  EXPECT_TRUE (utils::midi::midi_is_note_off (at_four[0].data ()));
  EXPECT_EQ (utils::midi::midi_get_note_number (at_four[0].data ()), 64);
  EXPECT_EQ (utils::midi::midi_get_channel_0_to_15 (at_four[0].data ()), 1);

  EXPECT_TRUE (
    get_note_offs_at (clip, TimelineTick{ units::ticks (0.0) }).empty ());
}

TEST (RenderedClipReaderTest, GetNoteOffsAtReturnsOnePerSoundingNoteOn)
{
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (4.0) };
  clip.loop_length = TimelineTick{ units::ticks (4.0) };
  clip.intro_events.push_back (
    midi_event::make_note_on (0, 60, 100, units::ticks (0.0)));
  clip.intro_events.push_back (
    midi_event::make_note_on (0, 60, 100, units::ticks (2.0)));

  const auto offs = get_note_offs_at (clip, TimelineTick{ units::ticks (3.0) });

  ASSERT_EQ (offs.size (), 2u);
  for (const auto &off : offs)
    {
      EXPECT_EQ (off.time_, units::ticks (3.0));
      EXPECT_TRUE (utils::midi::midi_is_note_off (off.data ()));
      EXPECT_EQ (utils::midi::midi_get_note_number (off.data ()), 60);
    }
}

TEST (RenderedClipReaderTest, GetNoteOffsAtForgetsNotesAfterAnAllNotesOff)
{
  RenderedMidiClip clip;
  clip.intro_length = TimelineTick{ units::ticks (4.0) };
  clip.loop_length = TimelineTick{ units::ticks (4.0) };
  clip.intro_events.push_back (
    midi_event::make_note_on (0, 60, 100, units::ticks (0.0)));
  clip.intro_events.push_back (
    midi_event::make_all_notes_off (0, units::ticks (1.0)));

  EXPECT_TRUE (
    get_note_offs_at (clip, TimelineTick{ units::ticks (3.0) }).empty ());
}

// ========== read_audio_range tests ==========

TEST (RenderedClipReaderTest, ReadAudioRangePlaysTheIntroAndLoopPasses)
{
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (std::array{ 1.f, 2.f, 3.f, 4.f, 10.f, 20.f }),
    .intro_length = units::samples (4),
    .loop_length = units::samples (2),
  };
  const auto out = read_audio (
    clip, units::samples (0),
    ReadRange{
      .from = units::samples (0), .to = units::samples (8), .end = std::nullopt },
    ReadBlock{
      .start = units::samples (0),
      .end = units::samples (8),
      .buffer_offset = units::samples (0u) });

  const std::vector<float> expected{
    1.f, 2.f, 3.f, 4.f, 10.f, 20.f, 10.f, 20.f
  };
  for (const auto i : std::views::iota (std::size_t{ 0 }, expected.size ()))
    {
      EXPECT_FLOAT_EQ (
        out.buffer.getSample (0, static_cast<int> (i)), expected[i]);
      EXPECT_FLOAT_EQ (
        out.buffer.getSample (1, static_cast<int> (i)), -expected[i]);
    }
}

TEST (RenderedClipReaderTest, ReadAudioRangeStopsAtTheRangeEnd)
{
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (std::array{ 1.f, 2.f, 3.f, 4.f, 10.f, 20.f }),
    .intro_length = units::samples (4),
    .loop_length = units::samples (2),
  };
  const auto out = read_audio (
    clip, units::samples (0),
    ReadRange{
      .from = units::samples (0),
      .to = units::samples (8),
      .end = units::samples (5) },
    ReadBlock{
      .start = units::samples (0),
      .end = units::samples (8),
      .buffer_offset = units::samples (0u) });

  const std::vector<float> expected{ 1.f, 2.f, 3.f, 4.f, 10.f, 0.f, 0.f, 0.f };
  for (const auto i : std::views::iota (std::size_t{ 0 }, expected.size ()))
    EXPECT_FLOAT_EQ (
      out.buffer.getSample (0, static_cast<int> (i)), expected[i]);
}

TEST (RenderedClipReaderTest, ReadAudioRangeHonorsBufferOffset)
{
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (std::array{ 1.f, 2.f, 3.f, 4.f }),
    .intro_length = units::samples (4),
    .loop_length = units::samples (0),
  };
  const auto out = read_audio (
    clip, units::samples (0),
    ReadRange{
      .from = units::samples (0), .to = units::samples (4), .end = std::nullopt },
    ReadBlock{
      .start = units::samples (0),
      .end = units::samples (4),
      .buffer_offset = units::samples (2u) });

  ASSERT_EQ (out.buffer.getNumSamples (), 6);
  for (const auto i : std::views::iota (0, 2))
    {
      EXPECT_FLOAT_EQ (out.buffer.getSample (0, i), 0.f);
      EXPECT_FLOAT_EQ (out.buffer.getSample (1, i), 0.f);
    }
  for (const auto i : std::views::iota (0, 4))
    {
      const auto expected = static_cast<float> (i + 1);
      EXPECT_FLOAT_EQ (out.buffer.getSample (0, 2 + i), expected);
      EXPECT_FLOAT_EQ (out.buffer.getSample (1, 2 + i), -expected);
    }
}

TEST (RenderedClipReaderTest, ReadAudioRangeAddsToTheOutput)
{
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (std::array{ 1.f, 2.f, 3.f, 4.f }),
    .intro_length = units::samples (4),
    .loop_length = units::samples (0),
  };
  juce::AudioSampleBuffer buffer (2, 4);
  buffer.clear ();
  for (const auto i : std::views::iota (0, 4))
    {
      buffer.setSample (0, i, 0.5f);
      buffer.setSample (1, i, 0.5f);
    }
  const auto left = std::span (buffer.getWritePointer (0), std::size_t{ 4 });
  const auto right = std::span (buffer.getWritePointer (1), std::size_t{ 4 });
  read_audio_range (
    clip, units::samples (0),
    ReadRange{
      .from = units::samples (0), .to = units::samples (4), .end = std::nullopt },
    ReadBlock{
      .start = units::samples (0),
      .end = units::samples (4),
      .buffer_offset = units::samples (0u) },
    {}, StereoOutput{ .left = left, .right = right });

  for (const auto i : std::views::iota (0, 4))
    {
      const auto expected = 0.5f + static_cast<float> (i + 1);
      EXPECT_FLOAT_EQ (buffer.getSample (0, i), expected);
      EXPECT_FLOAT_EQ (
        buffer.getSample (1, i), 0.5f - static_cast<float> (i + 1));
    }
}

TEST (RenderedClipReaderTest, ReadAudioRangePlaysBeforeTheClipStartAsLoopPasses)
{
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (std::array{ 1.f, 2.f, 3.f, 4.f, 10.f, 20.f }),
    .intro_length = units::samples (4),
    .loop_length = units::samples (2),
  };
  const auto out = read_audio (
    clip, units::samples (0),
    ReadRange{
      .from = units::samples (-3), .to = units::samples (4), .end = std::nullopt },
    ReadBlock{
      .start = units::samples (-3),
      .end = units::samples (4),
      .buffer_offset = units::samples (0u) });

  const std::vector<float> expected{ 20.f, 10.f, 20.f, 1.f, 2.f, 3.f, 4.f };
  ASSERT_EQ (out.buffer.getNumSamples (), static_cast<int> (expected.size ()));
  for (const auto i : std::views::iota (std::size_t{ 0 }, expected.size ()))
    EXPECT_FLOAT_EQ (
      out.buffer.getSample (0, static_cast<int> (i)), expected[i]);
}

// A loop pass that reaches past the clip start ends there, and the first
// pass plays from the clip start on.
TEST (RenderedClipReaderTest, ReadAudioRangePlaysTheFirstPassFromTheClipStart)
{
  // The first pass holds 1 to 4. Each sample of the loop pass holds its
  // index, so the output tells which sample of the loop pass plays.
  std::vector<float> values (204, 0.f);
  values[0] = 1.f;
  values[1] = 2.f;
  values[2] = 3.f;
  values[3] = 4.f;
  for (const auto i : std::views::iota (std::size_t{ 4 }, values.size ()))
    values[i] = static_cast<float> (i);
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (values),
    .intro_length = units::samples (4),
    .loop_length = units::samples (200),
  };
  const auto out = read_audio (
    clip, units::samples (0),
    ReadRange{
      .from = units::samples (-1), .to = units::samples (4), .end = std::nullopt },
    ReadBlock{
      .start = units::samples (-1),
      .end = units::samples (4),
      .buffer_offset = units::samples (0u) });

  const std::vector<float> expected{ 199.f, 1.f, 2.f, 3.f, 4.f };
  ASSERT_EQ (out.buffer.getNumSamples (), static_cast<int> (expected.size ()));
  for (const auto i : std::views::iota (std::size_t{ 0 }, expected.size ()))
    {
      EXPECT_FLOAT_EQ (
        out.buffer.getSample (0, static_cast<int> (i)), expected[i])
        << "Sample " << i;
      EXPECT_FLOAT_EQ (
        out.buffer.getSample (1, static_cast<int> (i)), -expected[i])
        << "Sample " << i;
    }
}

TEST (RenderedClipReaderTest, ReadAudioRangeUnrolledClipPlaysOnce)
{
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (std::array{ 1.f, 2.f, 3.f, 4.f }),
    .intro_length = units::samples (4),
    .loop_length = units::samples (0),
  };
  const auto out = read_audio (
    clip, units::samples (0),
    ReadRange{
      .from = units::samples (0), .to = units::samples (8), .end = std::nullopt },
    ReadBlock{
      .start = units::samples (0),
      .end = units::samples (8),
      .buffer_offset = units::samples (0u) });

  const std::vector<float> expected{ 1.f, 2.f, 3.f, 4.f, 0.f, 0.f, 0.f, 0.f };
  for (const auto i : std::views::iota (std::size_t{ 0 }, expected.size ()))
    {
      EXPECT_FLOAT_EQ (
        out.buffer.getSample (0, static_cast<int> (i)), expected[i]);
      EXPECT_FLOAT_EQ (
        out.buffer.getSample (1, static_cast<int> (i)), -expected[i]);
    }
}

TEST (RenderedClipReaderTest, ReadAudioRangeAppliesALinearFadeIn)
{
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (
      std::array{ 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f }),
    .intro_length = units::samples (10),
    .loop_length = units::samples (0),
  };
  const std::array<AudioFade, 1> fades{
    AudioFade{
              .start = units::samples (2),
              .end = units::samples (8),
              .curve = CurveOptions{},
              .start_higher = false,
              },
  };
  const auto out = read_audio (
    clip, units::samples (0),
    ReadRange{
      .from = units::samples (0), .to = units::samples (10), .end = std::nullopt },
    ReadBlock{
      .start = units::samples (0),
      .end = units::samples (10),
      .buffer_offset = units::samples (0u) },
    fades);

  const std::vector<float> expected{
    0.f, 0.f, 0.f, 0.2f, 0.4f, 0.6f, 0.8f, 1.f, 1.f, 1.f
  };
  for (const auto i : std::views::iota (std::size_t{ 0 }, expected.size ()))
    EXPECT_NEAR (
      out.buffer.getSample (0, static_cast<int> (i)), expected[i], 1e-6f)
      << "Sample " << i;
}

TEST (RenderedClipReaderTest, ReadAudioRangeAppliesALinearFadeOut)
{
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (
      std::array{ 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f }),
    .intro_length = units::samples (10),
    .loop_length = units::samples (0),
  };
  const std::array<AudioFade, 1> fades{
    AudioFade{
              .start = units::samples (2),
              .end = units::samples (8),
              .curve = CurveOptions{},
              .start_higher = true,
              },
  };
  const auto out = read_audio (
    clip, units::samples (0),
    ReadRange{
      .from = units::samples (0), .to = units::samples (10), .end = std::nullopt },
    ReadBlock{
      .start = units::samples (0),
      .end = units::samples (10),
      .buffer_offset = units::samples (0u) },
    fades);

  const std::vector<float> expected{
    1.f, 1.f, 1.f, 0.8f, 0.6f, 0.4f, 0.2f, 0.f, 0.f, 0.f
  };
  for (const auto i : std::views::iota (std::size_t{ 0 }, expected.size ()))
    EXPECT_NEAR (
      out.buffer.getSample (0, static_cast<int> (i)), expected[i], 1e-6f)
      << "Sample " << i;
}

TEST (RenderedClipReaderTest, ReadAudioRangeMultipliesOverlappingFades)
{
  const RenderedAudioClip clip{
    .samples = make_stereo_buffer (
      std::array{ 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f }),
    .intro_length = units::samples (10),
    .loop_length = units::samples (0),
  };
  const std::array<AudioFade, 2> fades{
    AudioFade{
              .start = units::samples (0),
              .end = units::samples (6),
              .curve = CurveOptions{},
              .start_higher = false,
              },
    AudioFade{
              .start = units::samples (4),
              .end = units::samples (10),
              .curve = CurveOptions{},
              .start_higher = true,
              },
  };
  const auto out = read_audio (
    clip, units::samples (0),
    ReadRange{
      .from = units::samples (0), .to = units::samples (10), .end = std::nullopt },
    ReadBlock{
      .start = units::samples (0),
      .end = units::samples (10),
      .buffer_offset = units::samples (0u) },
    fades);

  // The fade-in is at 0.8 at sample 4 and 1.0 from sample 5 on. The fade-out
  // is at 1.0 up to sample 4, 0.8 at sample 5 and 0.6 at sample 6.
  EXPECT_NEAR (out.buffer.getSample (0, 4), 0.8f, 1e-6f);
  EXPECT_NEAR (out.buffer.getSample (0, 5), 0.8f, 1e-6f);
  EXPECT_NEAR (out.buffer.getSample (0, 6), 0.6f, 1e-6f);
  EXPECT_NEAR (out.buffer.getSample (0, 9), 0.f, 1e-6f);
}

// ========== add_audio_run tests ==========

// The run lands at the index that the block gives its first timeline sample,
// gets the gains of the fades at each timeline sample, and is cut at the end
// of the output buffers.
TEST (RenderedClipReaderTest, AddAudioRunAppliesFadesAndStopsAtTheEnd)
{
  const std::array<float, 5> left{ 1.f, 2.f, 3.f, 4.f, 5.f };
  const std::array<float, 5> right{ -1.f, -2.f, -3.f, -4.f, -5.f };
  const AudioFade            fade{
    .start = units::samples (10),
    .end = units::samples (14),
    .curve = CurveOptions{},
    .start_higher = false,
  };
  juce::AudioSampleBuffer buffer (2, 6);
  buffer.clear ();
  // The block starts at timeline sample 10 at buffer index 1, so the run
  // starts at timeline sample 11 and buffer index 2. The last sample of the
  // run lies past the buffer and is left out.
  add_audio_run (
    left, right, units::samples (11),
    ReadBlock{
      .start = units::samples (10),
      .end = units::samples (14),
      .buffer_offset = units::samples (1u) },
    std::span<const AudioFade>{ &fade, 1 },
    StereoOutput{
      .left = std::span (buffer.getWritePointer (0), std::size_t{ 6 }),
      .right = std::span (buffer.getWritePointer (1), std::size_t{ 6 }) });

  EXPECT_FLOAT_EQ (buffer.getSample (0, 0), 0.f);
  EXPECT_FLOAT_EQ (buffer.getSample (0, 1), 0.f);
  for (const auto i : std::views::iota (std::size_t{ 0 }, std::size_t{ 4 }))
    {
      const auto gain =
        get_fade_gain (fade, units::samples (11 + static_cast<int64_t> (i)));
      EXPECT_NEAR (
        buffer.getSample (0, static_cast<int> (2 + i)), left[i] * gain, 1e-6f);
      EXPECT_NEAR (
        buffer.getSample (1, static_cast<int> (2 + i)), right[i] * gain, 1e-6f);
    }
}

// Adding a clip's samples as one run gives the same output as reading the
// clip through its passes.
TEST (RenderedClipReaderTest, AddAudioRunMatchesReadAudioRange)
{
  const auto clip = RenderedAudioClip{
    .samples = make_stereo_buffer (std::array{ 1.f, 2.f, 3.f, 4.f, 10.f, 20.f }),
    .intro_length = units::samples (4),
    .loop_length = units::samples (2),
  };
  const std::array<AudioFade, 2> fades{
    AudioFade{
              .start = units::samples (0),
              .end = units::samples (3),
              .curve = CurveOptions{},
              .start_higher = false,
              },
    AudioFade{
              .start = units::samples (4),
              .end = units::samples (6),
              .curve = CurveOptions{},
              .start_higher = true,
              },
  };
  const ReadBlock block{
    .start = units::samples (0),
    .end = units::samples (6),
    .buffer_offset = units::samples (1u),
  };
  const auto out = read_audio (
    clip, units::samples (0),
    ReadRange{
      .from = units::samples (0), .to = units::samples (6), .end = std::nullopt },
    block, fades);

  juce::AudioSampleBuffer direct (2, 7);
  direct.clear ();
  add_audio_run (
    std::span<const float> (clip.samples.getReadPointer (0), 6),
    std::span<const float> (clip.samples.getReadPointer (1), 6),
    units::samples (0), block, fades,
    StereoOutput{
      .left = std::span (direct.getWritePointer (0), std::size_t{ 7 }),
      .right = std::span (direct.getWritePointer (1), std::size_t{ 7 }) });

  for (const auto i : std::views::iota (0, 7))
    {
      EXPECT_FLOAT_EQ (direct.getSample (0, i), out.buffer.getSample (0, i))
        << "sample " << i;
      EXPECT_FLOAT_EQ (direct.getSample (1, i), out.buffer.getSample (1, i))
        << "sample " << i;
    }
}

// ========== ReadBlock tests ==========

TEST (ReadBlockTest, FromProcessBlockInfo)
{
  const auto info = graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (100), units::samples (256));

  const auto block = ReadBlock::from (info);

  EXPECT_EQ (block.start, units::samples (100));
  EXPECT_EQ (block.end, units::samples (356));
  EXPECT_EQ (block.buffer_offset, units::samples (0u));
}

TEST (ReadBlockTest, GetTimestampAtKeepsTheIndexInsideTheBlock)
{
  const ReadBlock block{
    .start = units::samples (100),
    .end = units::samples (356),
    .buffer_offset = units::samples (16u),
  };

  const auto timestamp_at = [&block] (int64_t at) {
    return static_cast<int64_t> (
      block.get_timestamp_at (units::samples (at)).in (units::samples));
  };
  EXPECT_EQ (timestamp_at (150), int64_t{ 66 });
  // A sample before the block gets the first index of the block.
  EXPECT_EQ (timestamp_at (99), int64_t{ 16 });
  // A sample at the end of the block or after it gets the last index.
  EXPECT_EQ (timestamp_at (356), int64_t{ 271 });
  EXPECT_EQ (timestamp_at (400), int64_t{ 271 });
}

} // namespace zrythm::dsp
