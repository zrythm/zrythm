// SPDX-FileCopyrightText: © 2025-2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "dsp/audio_block_store.h"
#include "dsp/curve.h"
#include "dsp/midi_event.h"
#include "dsp/rendered_clip.h"
#include "dsp/rendered_clip_reader.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/tick_types.h"
#include "dsp/timebase.h"
#include "dsp/timestretch_engine.h"
#include "structure/arrangement/clip_renderer.h"
#include "utils/io_utils.h"
#include "utils/midi.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <gtest/gtest.h>
#include <juce_audio_formats/juce_audio_formats.h>

namespace zrythm::structure::arrangement
{
class ClipRendererTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    tempo_map = std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
    tempo_map_wrapper = std::make_unique<dsp::TempoMapWrapper> (*tempo_map);

    // Set up MIDI clip
    midi_clip =
      std::make_unique<MidiClip> (*tempo_map_wrapper, registry, nullptr);
    midi_clip->position ()->setTicks (100);
    midi_clip->length ()->setTicks (200);
    midi_clip->loopStartPosition ()->setTicks (50);
    midi_clip->loopEndPosition ()->setTicks (150);
    midi_clip->clipStartPosition ()->setTicks (0);

    // Set up Audio clip with proper audio source
    setup_audio_clip ();

    // Set up Automation clip
    automation_clip =
      std::make_unique<AutomationClip> (*tempo_map_wrapper, registry, nullptr);
    automation_clip->position ()->setTicks (100);
    automation_clip->length ()->setTicks (200);

    // Set up Chord clip (no looping)
    chord_clip =
      std::make_unique<ChordClip> (*tempo_map_wrapper, registry, nullptr);
    chord_clip->position ()->setTicks (0);
    chord_clip->length ()->setTicks (200);
    chord_clip->loopStartPosition ()->setTicks (0);
    chord_clip->loopEndPosition ()->setTicks (200);
    chord_clip->clipStartPosition ()->setTicks (0);
  }

  void add_automation_point (float value, double position_ticks)
  {
    // Create AutomationPoint using registry
    auto ap_ref =
      utils::create_object<AutomationPoint> (registry, *tempo_map_wrapper);
    auto * ap = ap_ref.get_object_as<AutomationPoint> ();
    ap->setValue (value);
    ap->position ()->setTicks (position_ticks);

    // Add to clip
    automation_clip->add_object (ap_ref);
  }

  void add_midi_note (
    int    pitch,
    int    velocity,
    double position_ticks,
    double length_ticks)
  {
    // Create MidiNote using registry
    auto note_ref =
      utils::create_object<MidiNote> (registry, *tempo_map_wrapper);
    auto * note = note_ref.get_object_as<MidiNote> ();
    note->setPitch (pitch);
    note->setVelocity (velocity);
    note->position ()->setTicks (position_ticks);
    note->length ()->setTicks (length_ticks);

    // Add to clip
    midi_clip->ArrangerObjectOwner<MidiNote>::add_object (note_ref);
  }

  void add_chord_object (
    dsp::MusicalNote root,
    dsp::ChordType   type,
    double           position_ticks)
  {
    auto chord_ref = utils::create_object<ChordObject> (
      registry, *tempo_map_wrapper, chord_clip.get ());
    auto * descr = chord_ref.get_object_as<ChordObject> ()->chordDescriptor ();
    descr->setRootNote (root);
    descr->setChordType (type);
    chord_ref.get_object_as<ChordObject> ()->position ()->setTicks (
      position_ticks);
    chord_clip->add_object (chord_ref);
  }

  void setup_audio_clip ()
  {
    // Create a sine wave audio source
    auto audio_source_object_ref = create_sine_wave_audio_source (4096);

    // Create audio clip
    audio_clip =
      std::make_unique<AudioClip> (*tempo_map_wrapper, registry, nullptr);

    audio_clip->set_source (audio_source_object_ref);
    audio_clip->position ()->setTicks (
      tempo_map->samples_to_tick (units::samples (1000)).asDouble ());
    audio_clip->length ()->setTicks (
      tempo_map->samples_to_tick (units::samples (500)).asDouble ());
    audio_clip->loopStartPosition ()->setTicks (
      tempo_map->samples_to_tick (units::samples (250)).asDouble ());
    audio_clip->loopEndPosition ()->setTicks (
      tempo_map->samples_to_tick (units::samples (750)).asDouble ());
    audio_clip->clipStartPosition ()->setTicks (
      tempo_map->samples_to_tick (units::samples (0)).asDouble ());
  }

  // Helper function to create a sine wave audio source
  ArrangerObjectUuidReference create_sine_wave_audio_source (
    int    num_samples,
    double frequency_hz = 441.0, // 441 Hz divides evenly into 44100 Hz (100
                                 // samples per period)
    double phase_offset = M_PI / 4.0) // Start at 45 degrees to avoid zero
  {
    auto sample_buffer =
      std::make_unique<utils::audio::AudioBuffer> (2, num_samples);
    const double sample_rate = 44100.0;
    const double phase_increment = 2.0 * M_PI * frequency_hz / sample_rate;

    for (int i = 0; i < num_samples; ++i)
      {
        const double phase = phase_offset + i * phase_increment;
        const float  sample_value = static_cast<float> (std::sin (phase));

        // Left channel: sine wave
        sample_buffer->setSample (0, i, sample_value);
        // Right channel: cosine wave (90 degrees phase shift)
        sample_buffer->setSample (1, i, static_cast<float> (std::cos (phase)));
      }

    auto source_ref = utils::create_object<dsp::FileAudioSource> (
      registry, *sample_buffer, utils::audio::BitDepth::BIT_DEPTH_32,
      units::sample_rate (44100), units::bpm (120.0), u8"SineTestSource");

    return utils::create_object<AudioSourceObject> (
      registry, *tempo_map_wrapper, registry, source_ref);
  }

  /**
   * @brief Creates a musical-mode AudioClip with a sine source at the given
   * BPM, positioned at @p position_ticks on the timeline.
   *
   * The source holds @p frames frames of the sine from its frame @p first_frame
   * on. When @p amplitude_ramp is true, the source carries a linear amplitude
   * envelope (0→1) so that stretched vs. truncated output can be distinguished
   * by checking the amplitude at known positions.
   */
  std::unique_ptr<AudioClip> create_musical_test_clip (
    units::bpm_t source_bpm = units::bpm (100.0),
    int64_t      frames = 44100,
    int          channels = 2,
    double       position_ticks = 0.0,
    bool         amplitude_ramp = false,
    int64_t      first_frame = 0)
  {
    utils::audio::AudioBuffer src (channels, static_cast<int> (frames));
    for (int c = 0; c < channels; ++c)
      for (int64_t i = 0; i < frames; ++i)
        {
          const float amp =
            amplitude_ramp
              ? static_cast<float> (i) / static_cast<float> (frames)
              : 1.0f;
          src.setSample (
            c, static_cast<int> (i),
            amp
              * static_cast<float> (std::sin (
                2.0 * std::numbers::pi * 441.0
                * static_cast<double> (first_frame + i) / 44100.0)));
        }

    auto source_ref = utils::create_object<dsp::FileAudioSource> (
      registry, src, utils::audio::BitDepth::BIT_DEPTH_32,
      units::sample_rate (44100), source_bpm, u8"musical_src");
    auto aso_ref = utils::create_object<AudioSourceObject> (
      registry, *tempo_map_wrapper, registry, source_ref);

    auto clip =
      std::make_unique<AudioClip> (*tempo_map_wrapper, registry, nullptr);
    clip->set_source (aso_ref);
    clip->position ()->setTicks (position_ticks);
    return clip;
  }

  /**
   * Adds a source of @p frames that holds @p level in both channels in every
   * frame to @p clip, at @p position_ticks of content.
   */
  void add_constant_source (
    AudioClip   &clip,
    float        level,
    int64_t      frames,
    units::bpm_t bpm,
    double       position_ticks = 0.0)
  {
    utils::audio::AudioBuffer src (2, static_cast<int> (frames));
    for (const auto channel : std::views::iota (0, 2))
      {
        for (const auto i : std::views::iota (0, frames))
          {
            src.setSample (channel, static_cast<int> (i), level);
          }
      }

    auto source_ref = utils::create_object<dsp::FileAudioSource> (
      registry, src, utils::audio::BitDepth::BIT_DEPTH_32,
      units::sample_rate (44100), bpm, u8"constant_src");
    auto aso_ref = utils::create_object<AudioSourceObject> (
      registry, *tempo_map_wrapper, registry, source_ref);
    aso_ref.get_object_as<AudioSourceObject> ()->position ()->setTicks (
      position_ticks);
    // The first source is set as the source of the clip, which configures
    // the content map of the clip.
    if (clip.get_children_view ().empty ())
      clip.set_source (aso_ref);
    else
      clip.ArrangerObjectOwner<AudioSourceObject>::add_object (aso_ref);
  }

  // Helper function to get expected sine wave value at a specific sample
  static std::pair<float, float> get_expected_sine_values (
    int    sample_index,
    double frequency_hz = 441.0, // 441 Hz divides evenly into 44100 Hz (100
                                 // samples per period)
    double phase_offset = M_PI / 4.0)
  {
    const double sample_rate = 44100.0;
    const double phase_increment = 2.0 * M_PI * frequency_hz / sample_rate;
    const double phase = phase_offset + sample_index * phase_increment;

    return {
      static_cast<float> (std::sin (phase)), // Left channel
      static_cast<float> (std::cos (phase))  // Right channel
    };
  }

  std::unique_ptr<dsp::TempoMap>        tempo_map;
  std::unique_ptr<dsp::TempoMapWrapper> tempo_map_wrapper;
  utils::ObjectRegistry                 registry;
  std::unique_ptr<MidiClip>             midi_clip;
  std::unique_ptr<AudioClip>            audio_clip;
  std::unique_ptr<AutomationClip>       automation_clip;
  std::unique_ptr<ChordClip>            chord_clip;
};

namespace
{

/**
 * @brief Returns the events of @p clip over @p clip_length ticks of
 * playback, in ticks from the clip start. The note-offs of the notes that
 * sound at the clip end are appended at @p clip_length.
 */
std::vector<dsp::TickBasedMidiEvent>
unroll_midi_events (
  const dsp::RenderedMidiClip &clip,
  dsp::TimelineTick            clip_length)
{
  std::vector<dsp::TickBasedMidiEvent> events;
  auto                                 position = dsp::TimelineTick{};
  while (position < clip_length)
    {
      const auto pass = clip.pass_at (position);
      if (!pass.has_value ())
        break;
      const auto piece_end = std::min (clip_length, pass->end);
      const auto from_in_pass = position - pass->start;
      const auto to_in_pass = piece_end - pass->start;
      const auto from_time = from_in_pass.asQuantity ();
      const auto to_time = to_in_pass.asQuantity ();
      auto       it = std::ranges::lower_bound (
        pass->events, from_time, {}, &dsp::TickBasedMidiEvent::time_);
      for (; it != pass->events.end () && it->time_ < to_time; ++it)
        {
          dsp::TickBasedMidiEvent event = *it;
          event.time_ = pass->start.asQuantity () + it->time_;
          events.push_back (event);
        }
      position = piece_end;
    }
  for (const auto &note_off : dsp::get_note_offs_at (clip, clip_length))
    events.push_back (note_off);
  return events;
}

/** Copies @p events into JUCE messages at their tick timestamps. */
std::vector<juce::MidiMessage>
to_messages (const std::vector<dsp::TickBasedMidiEvent> &events)
{
  std::vector<juce::MidiMessage> messages;
  messages.reserve (events.size ());
  for (const auto &event : events)
    {
      const auto data = event.data ();
      messages.push_back (
        juce::MidiMessage (
          data.data (), static_cast<int> (data.size ()),
          event.time_.in (units::ticks)));
    }
  return messages;
}

/** Renders @p clip and returns its messages over its timeline length. */
template <typename ClipT>
std::vector<juce::MidiMessage>
render_midi_messages (const ClipT &clip)
{
  const auto rendered =
    ClipRenderer::render_midi (clip, ClipRenderMode::Timeline);
  if (!rendered.has_value ())
    {
      ADD_FAILURE () << "The clip cannot be rendered";
      return {};
    }
  return to_messages (unroll_midi_events (
    **rendered,
    dsp::TimelineTick{ units::ticks (clip.timelineLengthTicks ()) }));
}

/**
 * @brief Reads @p clip over its whole timeline span through its rendered
 * audio, with the built-in fades of timeline playback applied.
 */
juce::AudioSampleBuffer
read_clip_playback (const AudioClip &clip)
{
  const auto rendered =
    ClipRenderer::render_audio (clip, ClipRenderMode::Timeline);
  if (!rendered.has_value ())
    {
      ADD_FAILURE () << "The clip cannot be rendered";
      return {};
    }

  const auto &tempo_map = clip.get_tempo_map ();
  const auto  start_sample =
    tempo_map.tick_to_samples_rounded (clip.position ()->asTick ());
  const auto end_sample = clip.get_end_position_samples (true);
  const auto total_frames =
    static_cast<std::size_t> ((end_sample - start_sample).in (units::samples));
  juce::AudioSampleBuffer buffer (2, static_cast<int> (total_frames));
  buffer.clear ();

  // The built-in fades at the clip start and end.
  std::vector<dsp::AudioFade> fades;
  const auto                  fade_length =
    units::samples (static_cast<int64_t> (AudioClip::BUILTIN_FADE_FRAMES));
  if (end_sample > start_sample)
    {
      fades.push_back (
        dsp::AudioFade{
          .start = start_sample,
          .end = min (end_sample, start_sample + fade_length),
          .curve = dsp::CurveOptions{},
          .start_higher = false,
        });
      fades.push_back (
        dsp::AudioFade{
          .start = max (start_sample, end_sample - fade_length),
          .end = end_sample,
          .curve = dsp::CurveOptions{},
          .start_higher = true,
        });
    }

  const auto block = dsp::ReadBlock{
    .start = start_sample,
    .end = end_sample,
    .buffer_offset = units::samples (0),
  };
  const auto left = std::span (buffer.getWritePointer (0), total_frames);
  const auto right = std::span (buffer.getWritePointer (1), total_frames);
  dsp::read_audio_range (
    **rendered, start_sample,
    dsp::ReadRange{ .from = start_sample, .to = end_sample, .end = end_sample },
    block, fades, dsp::StereoOutput{ .left = left, .right = right });
  return buffer;
}

/**
 * @brief Expects that sample @c i of @p part is sample @c first_frame + i
 * of @p whole, from the end of the built-in fade-in of a clip on.
 */
void
expect_samples_from (
  const juce::AudioSampleBuffer &part,
  const juce::AudioSampleBuffer &whole,
  int                            first_frame)
{
  for (const auto channel : std::views::iota (0, 2))
    {
      for (
        const auto i :
        std::views::iota (AudioClip::BUILTIN_FADE_FRAMES, part.getNumSamples ()))
        {
          EXPECT_NEAR (
            part.getSample (channel, i),
            whole.getSample (channel, first_frame + i), 1e-6)
            << "channel " << channel << ", frame " << i;
        }
    }
}

} // namespace

// ========== MIDI Clip Tests ==========

TEST_F (ClipRendererTest, RenderMidiEventsSimple)
{
  // Add a note within the clip
  add_midi_note (60, 90, 100, 50);

  const auto messages = render_midi_messages (*midi_clip);

  // The note-off at the loop end sounds again when the loop pass begins.
  ASSERT_EQ (messages.size (), 3u);

  // First event should be note on
  EXPECT_TRUE (messages[0].isNoteOn ());
  EXPECT_EQ (messages[0].getNoteNumber (), 60);
  EXPECT_EQ (messages[0].getVelocity (), 90);
  EXPECT_EQ (messages[0].getTimeStamp (), 100); // Note position

  // The note off
  EXPECT_TRUE (messages[1].isNoteOff ());
  EXPECT_EQ (messages[1].getNoteNumber (), 60);
  EXPECT_EQ (messages[1].getVelocity (), 90);
  EXPECT_EQ (messages[1].getTimeStamp (), 150); // Note position + length
  EXPECT_TRUE (messages[2].isNoteOff ());
  EXPECT_EQ (messages[2].getTimeStamp (), 150);
}

TEST_F (ClipRendererTest, RenderMidiEventsWithLooping)
{
  // Add a note within the loop range
  add_midi_note (60, 90, 50, 50);

  const auto messages = render_midi_messages (*midi_clip);

  // Should create multiple events due to looping
  ASSERT_EQ (messages.size (), 4u);

  // First occurrence
  EXPECT_TRUE (messages[0].isNoteOn ());
  EXPECT_EQ (messages[0].getTimeStamp (), 50);

  // Second occurrence (loop repeat)
  EXPECT_TRUE (messages[2].isNoteOn ());
  EXPECT_EQ (messages[2].getTimeStamp (), 150);
}

TEST_F (
  ClipRendererTest,
  RenderMidiAdjacentSamePitchNotesReleaseBeforeTheNextNoteOn)
{
  // The clip ends at the loop end, so no loop pass plays.
  midi_clip->length ()->setTicks (150);
  add_midi_note (60, 90, 50, 50);
  add_midi_note (60, 90, 100, 40);

  const auto messages = render_midi_messages (*midi_clip);

  // Two notes with two events each, without a note-off that belongs to no
  // note.
  ASSERT_EQ (messages.size (), 4u);
  EXPECT_TRUE (messages[0].isNoteOn ());
  EXPECT_EQ (messages[0].getTimeStamp (), 50);
  // The first note is released before the second one starts.
  EXPECT_TRUE (messages[1].isNoteOff ());
  EXPECT_EQ (messages[1].getTimeStamp (), 100);
  EXPECT_TRUE (messages[2].isNoteOn ());
  EXPECT_EQ (messages[2].getTimeStamp (), 100);
  EXPECT_TRUE (messages[3].isNoteOff ());
  EXPECT_EQ (messages[3].getTimeStamp (), 140);
}

TEST_F (ClipRendererTest, RenderMidiAdjacentSamePitchNotesAtTheLoopBoundary)
{
  // The clip holds the first pass and one loop pass. Setting the length
  // moves the loop markers to the whole clip, so they are set after it.
  midi_clip->length ()->setTicks (250);
  midi_clip->loopStartPosition ()->setTicks (50);
  midi_clip->loopEndPosition ()->setTicks (150);
  add_midi_note (60, 90, 50, 50);
  add_midi_note (60, 90, 100, 50);

  const auto messages = render_midi_messages (*midi_clip);

  // Each note starts when the previous one ends, also at the loop boundary.
  // The note held to the end of a pass is released when the next pass
  // begins, and the clip releases the note that sounds at its end.
  const std::array<double, 9> expected_times{
    50, 100, 100, 150, 150, 150, 200, 200, 250
  };
  const std::array<bool, 9> expected_note_ons{
    true, false, true, false, false, true, false, true, false
  };
  ASSERT_EQ (messages.size (), expected_times.size ());
  for (
    const auto i : std::views::iota (std::size_t{ 0 }, expected_times.size ()))
    {
      EXPECT_EQ (messages[i].getNoteNumber (), 60) << "Event " << i;
      EXPECT_EQ (messages[i].getTimeStamp (), expected_times[i])
        << "Event " << i;
      EXPECT_EQ (messages[i].isNoteOn (), expected_note_ons[i]) << "Event " << i;
      // A release never follows a start at the same tick.
      if (
        i > 0 && messages[i].getTimeStamp () == messages[i - 1].getTimeStamp ())
        {
          EXPECT_FALSE (messages[i - 1].isNoteOn () && messages[i].isNoteOff ())
            << "Event " << i;
        }
    }
}

TEST_F (ClipRendererTest, MutedMidiNoteNotSerialized)
{
  // Add a note and mute it
  add_midi_note (60, 90, 100, 50);
  midi_clip->ArrangerObjectOwner<MidiNote>::get_children_view ()[0]
    ->mute ()
    ->setMuted (true);

  const auto messages = render_midi_messages (*midi_clip);

  // No events should be added for muted note
  EXPECT_TRUE (messages.empty ());
}

TEST_F (ClipRendererTest, MidiNoteOutsideLoopRangeNotSerialized)
{
  // Adjust clip start
  midi_clip->clipStartPosition ()->setTicks (50);

  // Add note before clip start and loop range
  add_midi_note (60, 90, 40, 10); // At 40-50 ticks, loop starts at 50

  const auto messages = render_midi_messages (*midi_clip);

  EXPECT_TRUE (messages.empty ());
}

TEST_F (ClipRendererTest, RenderMultipleMidiNotes)
{
  // Add multiple notes
  add_midi_note (60, 90, 50, 30);
  add_midi_note (64, 80, 80, 40);
  add_midi_note (67, 100, 120, 20);

  const auto messages = render_midi_messages (*midi_clip);

  // Should have events for all notes, including looped ones
  EXPECT_GT (messages.size (), 6u);

  // Verify note ordering (should be sorted by timestamp)
  for (size_t i = 1; i < messages.size (); ++i)
    {
      EXPECT_LE (messages[i - 1].getTimeStamp (), messages[i].getTimeStamp ());
    }
}

TEST_F (ClipRendererTest, RenderMidiWithoutClipStart)
{
  // Add a note
  add_midi_note (60, 90, 100, 50);

  const auto messages = render_midi_messages (*midi_clip);

  // Verify positions are relative to clip start (not global)
  ASSERT_GE (messages.size (), 2u);
  EXPECT_EQ (messages[0].getTimeStamp (), 100); // Just note position
  EXPECT_EQ (messages[1].getTimeStamp (), 150); // Note position + length
}

TEST_F (ClipRendererTest, MidiNoteChannelRendered)
{
  add_midi_note (60, 90, 50, 30);
  midi_clip->ArrangerObjectOwner<MidiNote>::get_children_view ()[0]
    ->setMidiChannel (4);

  const auto messages = render_midi_messages (*midi_clip);

  ASSERT_GE (messages.size (), 2u);
  EXPECT_EQ (messages[0].getChannel (), 5)
    << "MIDI channel should be stored value + 1";
  EXPECT_EQ (messages[1].getChannel (), 5);
}

// ========== Chord Clip Tests ==========

namespace
{
// Collects note-off timestamps keyed by pitch from rendered messages.
std::map<int, double>
collect_note_off_times (const std::vector<juce::MidiMessage> &messages)
{
  std::map<int, double> note_off_times;
  for (const auto &message : messages)
    {
      if (message.isNoteOff ())
        note_off_times[message.getNoteNumber ()] = message.getTimeStamp ();
    }
  return note_off_times;
}
} // namespace

// Regression test: when multiple chords follow each other in a chord clip,
// each chord's notes must be released (note-off) when the next chord begins,
// rather than sustaining until the end of the clip.
TEST_F (ClipRendererTest, ChordNotesStopAtNextChordStart)
{
  // C Major at tick 0 -> pitches {48, 52, 55}
  add_chord_object (dsp::MusicalNote::C, dsp::ChordType::Major, 0);
  // A Minor at tick 100 -> pitches {57, 60, 64}
  add_chord_object (dsp::MusicalNote::A, dsp::ChordType::Minor, 100);

  const auto messages = render_midi_messages (*chord_clip);

  const auto note_off_times = collect_note_off_times (messages);

  // C Major notes must stop at tick 100 (start of the next chord), not at the
  // clip end (200).
  for (int pitch : { 48, 52, 55 })
    {
      SCOPED_TRACE ("C Major pitch " + std::to_string (pitch));
      ASSERT_TRUE (note_off_times.count (pitch))
        << "missing note-off for C Major pitch";
      EXPECT_DOUBLE_EQ (note_off_times.at (pitch), 100.0)
        << "C Major should stop when A Minor begins";
    }

  // A Minor notes stop at the clip end (tick 200) since it is the last chord.
  for (int pitch : { 57, 60, 64 })
    {
      SCOPED_TRACE ("A Minor pitch " + std::to_string (pitch));
      ASSERT_TRUE (note_off_times.count (pitch))
        << "missing note-off for A Minor pitch";
      EXPECT_DOUBLE_EQ (note_off_times.at (pitch), 200.0)
        << "last chord should stop at clip end";
    }
}

// ========== Audio Clip Tests ==========

TEST_F (ClipRendererTest, RenderAudioClipSimple)
{
  const auto buffer = read_clip_playback (*audio_clip);

  // The clip timeline length is 500 samples.
  EXPECT_EQ (buffer.getNumSamples (), 500);
  EXPECT_EQ (buffer.getNumChannels (), 2);

  // Verify the buffer contains our sine wave pattern with built-in fades
  auto * left_channel = buffer.getReadPointer (0);
  auto * right_channel = buffer.getReadPointer (1);

  // First audio sample should be very quiet due to built-in fade in
  EXPECT_LT (std::abs (left_channel[0]), 0.1f);
  EXPECT_LT (std::abs (right_channel[0]), 0.1f);

  // Last samples will be affected by built-in fade out
  const int last_sample = buffer.getNumSamples () - 1;
  EXPECT_NEAR (left_channel[last_sample], 0.0f, 0.1f);  // Affected by fade out
  EXPECT_NEAR (right_channel[last_sample], 0.0f, 0.1f); // Affected by fade out

  // A sample in the middle matches the original sine wave.
  const int middle_sample = buffer.getNumSamples () / 2;
  auto [expected_left, expected_right] =
    get_expected_sine_values (middle_sample);
  EXPECT_NEAR (left_channel[middle_sample], expected_left, 0.01f);
  EXPECT_NEAR (right_channel[middle_sample], expected_right, 0.01f);

  // The sine wave pattern repeats every 100 samples away from the fades.
  const int     start_check = AudioClip::BUILTIN_FADE_FRAMES;
  const int     end_check = last_sample - AudioClip::BUILTIN_FADE_FRAMES;
  constexpr int samples_per_period = 100;
  if (end_check > start_check + samples_per_period)
    {
      for (
        int i = start_check;
        i < std::min (start_check + 10, end_check - samples_per_period); ++i)
        {
          auto [el, er] = get_expected_sine_values (i);
          EXPECT_NEAR (left_channel[i], el, 0.01f) << "At sample " << i;
          EXPECT_NEAR (right_channel[i], er, 0.01f) << "At sample " << i;
          EXPECT_NEAR (
            left_channel[i], left_channel[i + samples_per_period], 0.01f)
            << "At sample " << i;
          EXPECT_NEAR (
            right_channel[i], right_channel[i + samples_per_period], 0.01f)
            << "At sample " << i;
        }
    }
}

TEST_F (ClipRendererTest, RenderAudioClipWithLooping)
{
  const auto rendered =
    ClipRenderer::render_audio (*audio_clip, ClipRenderMode::Launcher);
  ASSERT_TRUE (rendered.has_value ());

  // The first pass is 500 samples long and the loop pass 250 samples.
  EXPECT_EQ ((*rendered)->intro_length, units::samples (500));
  EXPECT_EQ ((*rendered)->loop_length, units::samples (250));

  // Read twice the loop region so that the loop repeats.
  constexpr int           kFrames = 1000;
  juce::AudioSampleBuffer buffer (2, kFrames);
  buffer.clear ();
  const auto block = dsp::ReadBlock{
    .start = units::samples (0),
    .end = units::samples (kFrames),
    .buffer_offset = units::samples (0),
  };
  const auto left =
    std::span (buffer.getWritePointer (0), static_cast<std::size_t> (kFrames));
  const auto right =
    std::span (buffer.getWritePointer (1), static_cast<std::size_t> (kFrames));
  dsp::read_audio_range (
    **rendered, units::samples (0),
    dsp::ReadRange{
      .from = units::samples (0),
      .to = units::samples (kFrames),
      .end = std::nullopt },
    block, {}, dsp::StereoOutput{ .left = left, .right = right });

  // The loop pass reads from the loop start of the source and repeats.
  for (const auto i : std::views::iota (0, 250))
    {
      EXPECT_FLOAT_EQ (
        buffer.getSample (0, 500 + i), buffer.getSample (0, 250 + i));
      EXPECT_FLOAT_EQ (
        buffer.getSample (1, 500 + i), buffer.getSample (1, 250 + i));
      EXPECT_FLOAT_EQ (
        buffer.getSample (0, 750 + i), buffer.getSample (0, 250 + i));
      EXPECT_FLOAT_EQ (
        buffer.getSample (1, 750 + i), buffer.getSample (1, 250 + i));
    }
}

TEST_F (ClipRendererTest, RenderAudioClipAppliesWholeClipInvertEntry)
{
  // Baseline without entries
  const auto base = read_clip_playback (*audio_clip);

  // Invert the clip's audible span; the entry applies before gain and
  // fades, which are all multiplicative, so every sample negates exactly
  AudioFunction::Entry entry{
    .start = dsp::ContentTick{ units::ticks (0.) },
    .end =
      audio_clip->clipStartPosition ()->asTick ()
      + audio_clip->length ()->asTick (),
    .kind = AudioFunction::Invert{}
  };
  audio_clip->set_transform_entries ({ entry });

  const auto transformed = read_clip_playback (*audio_clip);

  ASSERT_EQ (transformed.getNumSamples (), base.getNumSamples ());
  for (const auto ch : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, base.getNumSamples ()))
        {
          EXPECT_NEAR (
            transformed.getSample (ch, i), -base.getSample (ch, i), 1e-6)
            << "ch " << ch << " frame " << i;
        }
    }
}

TEST_F (ClipRendererTest, RenderAudioClipSkipsDisabledEntries)
{
  // Baseline without entries
  const auto base = read_clip_playback (*audio_clip);

  // The same whole-clip invert as the test above, disabled
  AudioFunction::Entry entry{
    .start = dsp::ContentTick{ units::ticks (0.) },
    .end =
      audio_clip->clipStartPosition ()->asTick ()
      + audio_clip->length ()->asTick (),
    .enabled = false,
    .kind = AudioFunction::Invert{}
  };
  audio_clip->set_transform_entries ({ entry });

  const auto transformed = read_clip_playback (*audio_clip);

  ASSERT_EQ (transformed.getNumSamples (), base.getNumSamples ());
  for (const auto ch : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, base.getNumSamples ()))
        {
          EXPECT_FLOAT_EQ (transformed.getSample (ch, i), base.getSample (ch, i))
            << "ch " << ch << " frame " << i;
        }
    }
}

TEST_F (ClipRendererTest, RenderAudioClipRangedReverseRepeatsPerLoopIteration)
{
  // A dedicated clip long enough for two loop legs: first leg plays
  // [clip start, loop end), then the [loop start, loop end) region repeats
  auto looped_clip =
    std::make_unique<AudioClip> (*tempo_map_wrapper, registry, nullptr);
  looped_clip->set_source (create_sine_wave_audio_source (4096));
  looped_clip->position ()->setTicks (0.);
  looped_clip->length ()->setTicks (
    tempo_map->samples_to_tick (units::samples (2000)).asDouble ());
  looped_clip->clipStartPosition ()->setTicks (
    tempo_map->samples_to_tick (units::samples (0)).asDouble ());
  looped_clip->loopStartPosition ()->setTicks (
    tempo_map->samples_to_tick (units::samples (250)).asDouble ());
  looped_clip->loopEndPosition ()->setTicks (
    tempo_map->samples_to_tick (units::samples (750)).asDouble ());

  // Baseline without entries
  const auto base = read_clip_playback (*looped_clip);

  // Reverse the window up to the loop end. The first leg plays
  // [clip start, loop end) of the reversed window; every loop iteration
  // then repeats the reversed [loop start, loop end) span.
  constexpr int loop_end_frame = 750;
  constexpr int loop_start_frame = 250;

  AudioFunction::Entry entry{
    .start = looped_clip->clipStartPosition ()->asTick (),
    .end = looped_clip->loopEndPosition ()->asTick (),
    .kind = AudioFunction::Reverse{}
  };
  looped_clip->set_transform_entries ({ entry });

  const auto transformed = read_clip_playback (*looped_clip);

  // First leg (away from the builtin fades): sample i of the reversed
  // window is window[loop end - 1 - i]
  for (const auto i : std::views::iota (15, 700))
    {
      EXPECT_NEAR (
        transformed.getSample (0, i),
        base.getSample (0, loop_end_frame - 1 - i), 1e-6)
        << "first leg frame " << i;
    }

  // Second leg: each output sample j reads window[loop start + j] of the
  // entry window, which holds orig[loop end - 1 - (loop start + j)]
  constexpr int second_leg_start = loop_end_frame;
  constexpr int leg_span = loop_end_frame - loop_start_frame;
  for (const auto j : std::views::iota (15, leg_span - 15))
    {
      EXPECT_NEAR (
        transformed.getSample (0, second_leg_start + j),
        base.getSample (0, (loop_end_frame - 1 - loop_start_frame) - j), 1e-6)
        << "second leg frame " << j;
    }
}

TEST_F (ClipRendererTest, RenderAudioClipWithGain)
{
  // Set gain to 0.5
  audio_clip->setGain (0.5f);

  const auto buffer = read_clip_playback (*audio_clip);

  // Verify gain was applied
  auto * left_channel = buffer.getReadPointer (0);
  auto * right_channel = buffer.getReadPointer (1);

  // First audio sample should be affected by both built-in fade in and gain
  EXPECT_LT (std::abs (left_channel[0]),
             0.1f); // 0.5 * fade * 0.5

  // Last sample should be affected by both built-in fade out and gain
  // The built-in fade out reduces the last samples to near 0
  const int last_sample = buffer.getNumSamples () - 1;
  if (last_sample >= AudioClip::BUILTIN_FADE_FRAMES)
    {
      // Check a sample before the built-in fade out starts
      const int sample_before_fade_out =
        last_sample - AudioClip::BUILTIN_FADE_FRAMES;

      // Get expected value at this position
      auto [expected_left, expected_right] =
        get_expected_sine_values (sample_before_fade_out);

      // The value should be the original sine wave value multiplied by gain
      EXPECT_NEAR (
        left_channel[sample_before_fade_out], expected_left * 0.5f, 0.01f);
      EXPECT_NEAR (
        right_channel[sample_before_fade_out], expected_right * 0.5f, 0.01f);
    }
}

TEST_F (ClipRendererTest, RenderAudioClipWithClipStart)
{
  // Set clip start to 50 samples
  audio_clip->clipStartPosition ()->setTicks (
    tempo_map->samples_to_tick (units::samples (50)).asDouble ());

  const auto buffer = read_clip_playback (*audio_clip);

  // Buffer should be created with clip start offset applied
  EXPECT_EQ (buffer.getNumSamples (), 500);
  EXPECT_EQ (buffer.getNumChannels (), 2);

  // With clip start at 50 samples, playback should start 50 samples into our
  // buffer
  auto * left_channel = buffer.getReadPointer (0);
  auto * right_channel = buffer.getReadPointer (1);

  // The first sample will be 0 due to built-in fade in
  EXPECT_FLOAT_EQ (left_channel[0], 0.0f);
  EXPECT_FLOAT_EQ (right_channel[0], 0.0f);

  // After the built-in fade, we should see the clip start position
  if (buffer.getNumSamples () > AudioClip::BUILTIN_FADE_FRAMES)
    {
      // Get expected value at this position (accounting for clip start offset)
      const int clip_start_samples = 50;
      auto [expected_left, expected_right] = get_expected_sine_values (
        AudioClip::BUILTIN_FADE_FRAMES + clip_start_samples);

      // The value should be close to the expected sine wave value
      EXPECT_NEAR (
        left_channel[AudioClip::BUILTIN_FADE_FRAMES], expected_left, 0.05f);
      EXPECT_NEAR (
        right_channel[AudioClip::BUILTIN_FADE_FRAMES], expected_right, 0.05f);
    }
}

// ========== Ported FillStereoPorts Tests ==========

TEST_F (ClipRendererTest, RenderAudioClipGainAndFades)
{
  // Set gain to 0.5
  audio_clip->setGain (0.5f);

  const auto buffer = read_clip_playback (*audio_clip);

  // Verify gain was applied to our test pattern
  auto * left_channel = buffer.getReadPointer (0);
  auto * right_channel = buffer.getReadPointer (1);

  // First sample: 0.5 * fade * 0.5, should be very quiet
  EXPECT_LT (std::abs (left_channel[0]), 0.1f);
  // Right channel first sample: -0.5 * fade * 0.5, should be very quiet
  EXPECT_LT (std::abs (right_channel[0]), 0.1f);

  // Check samples after the built-in fade in
  if (buffer.getNumSamples () > AudioClip::BUILTIN_FADE_FRAMES)
    {
      const int sample_after_fade = AudioClip::BUILTIN_FADE_FRAMES;
      auto [expected_left, expected_right] =
        get_expected_sine_values (sample_after_fade);

      // Values should be the original sine wave values multiplied by gain
      EXPECT_NEAR (left_channel[sample_after_fade], expected_left * 0.5f, 0.01f);
      EXPECT_NEAR (
        right_channel[sample_after_fade], expected_right * 0.5f, 0.01f);
    }

  // Last samples will be affected by built-in fade out
  const int last_sample = buffer.getNumSamples () - 1;
  EXPECT_NEAR (left_channel[last_sample], 0.0f, 0.1f);  // Affected by fade out
  EXPECT_NEAR (right_channel[last_sample], 0.0f, 0.1f); // Affected by fade out
}

// ========== Edge Case Tests ==========

TEST_F (ClipRendererTest, RenderEmptyMidiClip)
{
  const auto messages = render_midi_messages (*midi_clip);

  // No events should be added for empty clip
  EXPECT_TRUE (messages.empty ());
}

TEST_F (ClipRendererTest, RenderAudioClipBeyondSourceLength)
{
  // Create a small audio source with sine wave (100 samples)
  auto audio_source_object_ref = create_sine_wave_audio_source (100);

  // Create a clip that extends beyond the source length
  auto large_clip =
    std::make_unique<AudioClip> (*tempo_map_wrapper, registry, nullptr);
  large_clip->set_source (audio_source_object_ref);
  large_clip->position ()->setTicks (
    tempo_map->samples_to_tick (units::samples (0)).asDouble ());
  large_clip->length ()->setTicks (
    tempo_map->samples_to_tick (units::samples (200))
      .asDouble ()); // 200 samples > 100 source

  const auto buffer = read_clip_playback (*large_clip);

  // Buffer should be created
  EXPECT_EQ (buffer.getNumSamples (), 200);
  EXPECT_EQ (buffer.getNumChannels (), 2);

  auto * left_channel = buffer.getReadPointer (0);
  auto * right_channel = buffer.getReadPointer (1);

  // First part should contain the audio source data
  for (int i = 0; i < 100; ++i)
    {
      // First samples are affected by built-in fade in
      if (i < AudioClip::BUILTIN_FADE_FRAMES)
        {
          // The built-in fade in reduces the amplitude of the first samples.
          auto [expected_left, expected_right] = get_expected_sine_values (i);
          EXPECT_LT (
            std::abs (left_channel[i]), std::abs (expected_left) + 0.01f);
          EXPECT_LT (
            std::abs (right_channel[i]), std::abs (expected_right) + 0.01f);
        }
      else
        {
          auto [expected_left, expected_right] = get_expected_sine_values (i);
          EXPECT_NEAR (left_channel[i], expected_left, 0.01f);
          EXPECT_NEAR (right_channel[i], expected_right, 0.01f);
        }
    }

  // Second part should be silent (padded with zeros)
  for (int i = 100; i < buffer.getNumSamples (); ++i)
    {
      EXPECT_FLOAT_EQ (left_channel[i], 0.0f);
      EXPECT_FLOAT_EQ (right_channel[i], 0.0f);
    }
}

// Musical mode stretches the clip to follow the project tempo. With source_bpm
// 100 and project tempo 120, a 1 s clip (44100 samples) is sped up to match 120
// BPM: its musical length is 1600 ticks, which at 120 BPM is 0.833 s = 36750
// samples. Non-musical mode plays at the native 1 s duration instead.
TEST_F (ClipRendererTest, RenderAudioClipMusicalModeStretchesToTempo)
{
  // 1 s sine source at source_bpm 100 (≠ project tempo 120).
  constexpr int             kFrames = 44100;
  utils::audio::AudioBuffer src (2, kFrames);
  for (int i = 0; i < kFrames; ++i)
    {
      const float v =
        static_cast<float> (std::sin (2.0 * M_PI * 441.0 * i / 44100.0));
      src.setSample (0, i, v);
      src.setSample (1, i, v);
    }
  auto source_ref = utils::create_object<dsp::FileAudioSource> (
    registry, src, utils::audio::BitDepth::BIT_DEPTH_32,
    units::sample_rate (44100), units::bpm (100.0), u8"src100");
  auto aso_ref = utils::create_object<AudioSourceObject> (
    registry, *tempo_map_wrapper, registry, source_ref);

  auto clip =
    std::make_unique<AudioClip> (*tempo_map_wrapper, registry, nullptr);
  clip->set_source (
    aso_ref); // musical on + source_bpm 100 => length = 1600 ticks
  clip->position ()->setTicks (
    tempo_map->samples_to_tick (units::samples (0)).asDouble ());

  // Musical mode: 1600 ticks @ 120 BPM = 36750 samples (sped up 100 -> 120).
  const auto buffer = read_clip_playback (*clip);
  EXPECT_EQ (buffer.getNumChannels (), 2);
  EXPECT_EQ (buffer.getNumSamples (), 36750);
  // Sped-up content should still carry energy (not silent).
  EXPECT_GT (
    std::abs (buffer.getSample (0, buffer.getNumSamples () / 2)), 0.01f);

  // Non-musical mode: native duration (no stretch).
  clip->timebaseProvider ()->setOverride (dsp::Timebase::Absolute);
  const auto native_buffer = read_clip_playback (*clip);
  EXPECT_EQ (native_buffer.getNumSamples (), kFrames);
}

// Looping + musical mode: a clip extended beyond the clip via looping is
// stretched to the correct output length and carries energy in the looped
// portion (not silence).
TEST_F (ClipRendererTest, RenderAudioClipMusicalModeWithLooping)
{
  auto clip = create_musical_test_clip (units::bpm (100.0));
  // Default length after set_source: 1600 musical ticks (full clip).
  // Extend to 2400 ticks with a loop at [800, 1200] ticks.
  clip->length ()->setTicks (2400); // tracking resets loop pts
  clip->loopStartPosition ()->setTicks (800);
  clip->loopEndPosition ()->setTicks (1200);

  const auto buf = read_clip_playback (*clip);

  // 2400 musical ticks @ 120 BPM => tick_to_samples(2400) output samples.
  const int expected = static_cast<int> (
    tempo_map
      ->tick_to_samples_rounded (dsp::TimelineTick{ units::ticks (2400.0) })
      .in (units::samples));
  EXPECT_EQ (buf.getNumSamples (), expected);
  EXPECT_EQ (buf.getNumChannels (), 2);

  // Energy in the second half (loops should fill it, not silence).
  bool has_energy = false;
  for (int i = buf.getNumSamples () / 2; i < buf.getNumSamples (); ++i)
    {
      if (std::abs (buf.getSample (0, i)) > 0.001f)
        {
          has_energy = true;
          break;
        }
    }
  EXPECT_TRUE (has_energy);
}

// Unknown source BPM (0): musical mode is inert — no stretch, no crash,
// native duration.  With no DSP in the path the output is an exact copy of
// the source sine, so we verify sample-level correctness.
TEST_F (ClipRendererTest, RenderAudioClipUnknownSourceBpm)
{
  auto clip = create_musical_test_clip (units::bpm (0.0));

  const auto buf = read_clip_playback (*clip);

  // Native duration: 44100 samples (1 s @ 44.1 kHz), no stretch.
  EXPECT_EQ (buf.getNumSamples (), 44100);
  EXPECT_EQ (buf.getNumChannels (), 2);

  // The source is a 441 Hz sine at 44100 Hz (100 samples/period, phase 0).
  // With default fades (offset 0) the only modification is the 10-sample
  // builtin fade-in/out at the buffer edges.  Verify exact values at peaks
  // well clear of the fades.
  // Sample 25:  sin(2*pi*0.25) = 1.0  (quarter period)
  EXPECT_NEAR (buf.getSample (0, 25), 1.0f, 1e-5f);
  // Sample 75:  sin(2*pi*0.75) = -1.0 (three-quarter period)
  EXPECT_NEAR (buf.getSample (0, 75), -1.0f, 1e-5f);
  // Sample 125: sin(2*pi*1.25) = 1.0  (next peak)
  EXPECT_NEAR (buf.getSample (0, 125), 1.0f, 1e-5f);
  // Sample 22075: sin(2*pi*220.75) = -1.0 (well past fades, ~halfway)
  EXPECT_NEAR (buf.getSample (0, 22075), -1.0f, 1e-5f);
}

// Mono source + musical mode: stretch must handle mono input correctly.
TEST_F (ClipRendererTest, RenderAudioClipMusicalModeMono)
{
  auto clip =
    create_musical_test_clip (units::bpm (100.0), 44100, /*channels=*/1);

  const auto buf = read_clip_playback (*clip);

  // Stretched length: 1600 ticks @ 120 BPM = 36750 samples.
  EXPECT_EQ (buf.getNumSamples (), 36750);
  // Renderer always creates stereo output buffer.
  EXPECT_EQ (buf.getNumChannels (), 2);
  // Channel 0 should have stretched energy.
  EXPECT_GT (std::abs (buf.getSample (0, buf.getNumSamples () / 2)), 0.01f);
}

// Verifies that a musical-mode stretch actually compresses the source content
// — not just truncates it.  Uses a source with a linear amplitude ramp (0→1):
// in a correct stretch (44100→36750, ratio 0.833), the amplitude at 75% of the
// output corresponds to ~75% of the source ramp, whereas a truncation would
// show only ~62.5%.
TEST_F (ClipRendererTest, RenderAudioClipMusicalModeStretchContent)
{
  // 441 Hz sine with linear amplitude ramp, source_bpm 100 (≠ project 120).
  auto clip = create_musical_test_clip (
    units::bpm (100.0), 44100, 2, 0.0, /*amplitude_ramp=*/true);

  const auto buf = read_clip_playback (*clip);
  ASSERT_EQ (buf.getNumSamples (), 36750);

  // Helper: find the peak amplitude in a ±half-period window around a
  // position.  For 441 Hz at 44100 Hz the period is 100 samples.
  const auto peak_around = [&] (int center) {
    const int half = 50;
    float     peak = 0.0f;
    for (
      int i = std::max (0, center - half);
      i < std::min (buf.getNumSamples (), center + half); ++i)
      peak = std::max (peak, std::abs (buf.getSample (0, i)));
    return peak;
  };

  // At 75% of output (sample ~27562):
  //   Stretched:  source maps to ~33075 → amplitude ≈ 0.75 → peak ≈ 0.75
  //   Truncated:  sample 27562 → amplitude ≈ 0.625 → peak ≈ 0.625
  // Threshold 0.69 separates the two cases.
  const float peak_75 = peak_around (buf.getNumSamples () * 3 / 4);
  EXPECT_GT (peak_75, 0.69f)
    << "Amplitude at 75% too low — stretch likely didn't happen (truncated?)";

  // At 25% of output (sample ~9187):
  //   Stretched:  source maps to ~11025 → amplitude ≈ 0.25 → peak ≈ 0.25
  //   Truncated:  sample 9187 → amplitude ≈ 0.208 → peak ≈ 0.208
  // The gap is narrower, threshold 0.23 separates them.
  const float peak_25 = peak_around (buf.getNumSamples () / 4);
  EXPECT_GT (peak_25, 0.23f)
    << "Amplitude at 25% too low — stretch likely didn't happen (truncated?)";
}

// ========== Automation Clip Tests ==========

namespace
{
// Finds the first rendered automation point at (approximately) the given tick
// position relative to clip start, or nullptr if none.
const ClipRenderer::RenderedAutomationPoint *
find_rendered_point_at (
  const std::vector<ClipRenderer::RenderedAutomationPoint> &points,
  double                                                    tick)
{
  for (const auto &p : points)
    if (std::abs (p.position.asDouble () - tick) < 1e-6)
      return &p;
  return nullptr;
}
} // namespace

TEST_F (ClipRendererTest, SerializeAutomationClipSimple)
{
  // Add a simple automation point
  add_automation_point (0.5f, 100);

  std::vector<ClipRenderer::RenderedAutomationPoint> points;

  ClipRenderer::serialize_to_points (*automation_clip, points);

  // No boundary point before the first AP — automation doesn't apply until the
  // first point is reached.
  ASSERT_EQ (points.size (), 1u);
  EXPECT_NEAR (points[0].position.asDouble (), 100.0, 1e-6);
  EXPECT_FLOAT_EQ (points[0].value, 0.5f);
}

// Two points: the rendered output is the set of control points (per-sample
// interpolation is now the consumer's responsibility), so we verify the points
// are emitted at the correct tick positions and values.
TEST_F (ClipRendererTest, SerializeAutomationClipWithInterpolation)
{
  // Add two automation points
  add_automation_point (0.0f, 50);
  add_automation_point (1.0f, 150);

  std::vector<ClipRenderer::RenderedAutomationPoint> points;

  ClipRenderer::serialize_to_points (*automation_clip, points);

  // The two user points — no boundary at clip start since the first AP is at
  // 50 (>0).
  ASSERT_EQ (points.size (), 2u);
  EXPECT_NEAR (points[0].position.asDouble (), 50.0, 1e-6);
  EXPECT_FLOAT_EQ (points[0].value, 0.0f);
  EXPECT_NEAR (points[1].position.asDouble (), 150.0, 1e-6);
  EXPECT_FLOAT_EQ (points[1].value, 1.0f);
}

/**
 * @brief Verifies that rendered automation points land at the correct tick
 * positions even when tempo changes exist within the segment.
 *
 * Point positions are emitted in tick space (relative to clip start), so a
 * tempo change — which only warps the tick→sample mapping, not the ticks
 * themselves — must not shift them.
 */
TEST_F (ClipRendererTest, SerializeAutomationClipLinearWithTempoChange)
{
  // Place clip at timeline position 0 with a 4-beat length (3840 ticks).
  automation_clip->position ()->setTicks (0);
  automation_clip->length ()->setTicks (3840);

  // Tempo change at the tick midpoint (1920 ticks = 2 beats):
  //   120 BPM for ticks 0..1920  -> 44100 samples (1 second)
  //    60 BPM for ticks 1920..3840 -> 88200 samples (2 seconds)
  tempo_map->add_tempo_event (
    units::ticks (1920), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

  // Linear ramp: 0.0 at start, 1.0 at end.
  add_automation_point (0.0f, 0);
  add_automation_point (1.0f, 3840);

  std::vector<ClipRenderer::RenderedAutomationPoint> points;
  ClipRenderer::serialize_to_points (*automation_clip, points);

  ASSERT_GE (points.size (), 2u);

  // No two co-located points should disagree on curve params (would indicate
  // a boundary/AP mismatch from eval_at_virt_tick returning the wrong AP).
  for (size_t i = 0; i + 1 < points.size (); ++i)
    {
      if (
        std::abs (
          points[i].position.asDouble () - points[i + 1].position.asDouble ())
        < 1e-6)
        {
          EXPECT_EQ (points[i].curve_algo, points[i + 1].curve_algo);
          EXPECT_FLOAT_EQ (
            points[i].curve_curviness, points[i + 1].curve_curviness);
        }
    }

  // Start point at tick 0 with value 0.0.
  const auto * start = find_rendered_point_at (points, 0.0);
  ASSERT_NE (start, nullptr);
  EXPECT_FLOAT_EQ (start->value, 0.0f);

  // End point exactly at tick 3840 with value 1.0 — the tempo change must not
  // move it in tick space.
  const auto * end = find_rendered_point_at (points, 3840.0);
  ASSERT_NE (end, nullptr);
  EXPECT_FLOAT_EQ (end->value, 1.0f);

  // Every emitted point lies within the clip's tick span.
  for (const auto &p : points)
    {
      EXPECT_GE (p.position.asDouble (), 0.0);
      EXPECT_LE (p.position.asDouble (), 3840.0);
    }
}

TEST_F (ClipRendererTest, SerializeAutomationClipWithLooping)
{
  // One automation point inside the loop range.
  add_automation_point (0.7f, 75);

  // Loop the clip 50..150 ticks (a 100-tick loop), total length 200 ticks.
  automation_clip->setTrackBounds (false);
  automation_clip->loopStartPosition ()->setTicks (50);
  automation_clip->loopEndPosition ()->setTicks (150);

  std::vector<ClipRenderer::RenderedAutomationPoint> points;

  ClipRenderer::serialize_to_points (*automation_clip, points);

  // The point at content tick 75 must be unwrapped to both 75 and 175
  // (75 + one loop length of 100 ticks).
  const auto * first_occurrence = find_rendered_point_at (points, 75.0);
  ASSERT_NE (first_occurrence, nullptr);
  EXPECT_FLOAT_EQ (first_occurrence->value, 0.7f);

  const auto * second_occurrence = find_rendered_point_at (points, 175.0);
  ASSERT_NE (second_occurrence, nullptr);
  EXPECT_FLOAT_EQ (second_occurrence->value, 0.7f);

  // No boundary at clip start 0 or at loop-wrap 150 — first AP is at 75,
  // automation doesn't apply before the first point in the current segment.

  // No point is emitted past the clip end (200 ticks).
  for (const auto &p : points)
    EXPECT_LE (p.position.asDouble (), 200.0);
}

TEST_F (ClipRendererTest, SerializeAutomationClipEmpty)
{
  // Don't add any automation points

  std::vector<ClipRenderer::RenderedAutomationPoint> points;

  ClipRenderer::serialize_to_points (*automation_clip, points);

  // With no automation points there is nothing to render.
  EXPECT_TRUE (points.empty ());
}

// Verifies that curve parameters (algorithm + curviness) propagate from each
// AutomationPoint into the rendered control point for the region it drives.
TEST_F (ClipRendererTest, SerializeAutomationClipWithCurve)
{
  // Add two automation points
  add_automation_point (0.0f, 50);
  add_automation_point (1.0f, 150);

  // Set curve options on the first point
  auto * first_ap = automation_clip->get_children_view ()[0];
  first_ap->curveOpts ()->setCurviness (0.5);
  first_ap->curveOpts ()->setAlgorithm (dsp::CurveOptions::Algorithm::Exponent);

  std::vector<ClipRenderer::RenderedAutomationPoint> points;

  ClipRenderer::serialize_to_points (*automation_clip, points);

  // The first point carries its curve parameters (no boundary at clip start
  // since the first AP is at 50 > 0).
  const auto * first = find_rendered_point_at (points, 50.0);
  ASSERT_NE (first, nullptr);
  EXPECT_FLOAT_EQ (first->value, 0.0f);
  EXPECT_EQ (first->curve_algo, dsp::CurveOptions::Algorithm::Exponent);
  EXPECT_FLOAT_EQ (first->curve_curviness, 0.5f);

  // The second point carries its own (default) curve parameters.
  const auto * second = find_rendered_point_at (points, 150.0);
  ASSERT_NE (second, nullptr);
  EXPECT_FLOAT_EQ (second->value, 1.0f);
  EXPECT_EQ (second->curve_algo, dsp::CurveOptions::Algorithm::Exponent);
  EXPECT_FLOAT_EQ (second->curve_curviness, 0.0f);
}

TEST_F (ClipRendererTest, SerializeAutomationClipWithClipStart)
{
  // Play back from clip-start tick 25 (stop tracking bounds so it sticks).
  automation_clip->setTrackBounds (false);
  automation_clip->clipStartPosition ()->setTicks (25);

  // A point before the clip start and one after.
  add_automation_point (0.0f, 10);
  add_automation_point (1.0f, 50);

  std::vector<ClipRenderer::RenderedAutomationPoint> points;

  ClipRenderer::serialize_to_points (*automation_clip, points);

  // With clip_start=25, the intro segment plays virt [25, 200) → timeline
  // delta [0, 175). Content position ct maps to delta (ct - 25).
  // The clip also wraps (clip_start > 0 ⇒ looped), producing a second
  // segment virt [0, 25) → delta [175, 200).

  // A boundary control point at delta 0 (= clip-start content tick 25)
  // carrying the interpolated value between the two surrounding points
  // ((25-10)/(50-10) = 0.375 of the way from 0.0 to 1.0).
  const auto * boundary = find_rendered_point_at (points, 0.0);
  ASSERT_NE (boundary, nullptr);
  EXPECT_NEAR (boundary->value, 0.375f, 0.01f);

  // The in-range AP@50 appears at delta 25 (= 50 - clip_start 25).
  const auto * after = find_rendered_point_at (points, 25.0);
  ASSERT_NE (after, nullptr);
  EXPECT_FLOAT_EQ (after->value, 1.0f);

  // AP@10 reappears in the loop-wrap segment at delta 185 (= 175 + 10).
  const auto * wrapped = find_rendered_point_at (points, 185.0);
  ASSERT_NE (wrapped, nullptr);
  EXPECT_FLOAT_EQ (wrapped->value, 0.0f);
}

// The clip ends before the second point: only the first point (and the
// clip-start boundary) are rendered; the out-of-range point is dropped.
TEST_F (ClipRendererTest, SerializeAutomationClipEndingMidCurve)
{
  // First point at 50 ticks, second point at 250 ticks (beyond the clip end).
  add_automation_point (0.0f, 50);
  add_automation_point (1.0f, 250);

  // Clip length 200 ticks: ends before the second point.
  automation_clip->length ()->setTicks (200);

  std::vector<ClipRenderer::RenderedAutomationPoint> points;

  ClipRenderer::serialize_to_points (*automation_clip, points);

  // First AP at 50, plus a closing boundary at 200 (clip end) that carries
  // the interpolated curve toward AP@250.
  ASSERT_EQ (points.size (), 2u);
  EXPECT_FLOAT_EQ (find_rendered_point_at (points, 50.0)->value, 0.0f);

  // The point beyond the clip end is not rendered.
  EXPECT_EQ (find_rendered_point_at (points, 250.0), nullptr);
}

// A looped clip whose tail ends mid-curve: the rendered points must unwrap the
// loop, repeating the in-loop points at the correct offsets and inserting an
// interpolated boundary control point at each loop wrap-around.
TEST_F (ClipRendererTest, SerializeAutomationClipLoopedEndingMidCurve)
{
  add_automation_point (0.0f, 25);  // Before loop
  add_automation_point (0.5f, 75);  // Inside loop
  add_automation_point (1.0f, 125); // Inside loop
  add_automation_point (
    0.2f, 175); // After loop (outside the played region — never reached)

  // Loop 50..150 ticks (100-tick loop), total length 200 ticks.
  automation_clip->setTrackBounds (false);
  automation_clip->loopStartPosition ()->setTicks (50);
  automation_clip->loopEndPosition ()->setTicks (150);
  automation_clip->length ()->setTicks (200);

  std::vector<ClipRenderer::RenderedAutomationPoint> points;

  ClipRenderer::serialize_to_points (*automation_clip, points);

  // Segment 1 (intro, virt [0,150)): 3 APs @25/@75/@125 + closing @150
  // (curve from AP@125 toward AP@175, which lies beyond the loop).
  // Segment 2 (loop, virt [50,100)): start boundary @150, AP@75 @175,
  // closing @200.
  // Total: 3 + 1 + 1 + 1 + 1 = 7 points.
  ASSERT_EQ (points.size (), 7u);
  EXPECT_FLOAT_EQ (find_rendered_point_at (points, 25.0)->value, 0.0f);
  EXPECT_FLOAT_EQ (find_rendered_point_at (points, 75.0)->value, 0.5f);
  EXPECT_FLOAT_EQ (find_rendered_point_at (points, 125.0)->value, 1.0f);

  // At the loop-wrap position (150) two points co-exist:
  //  - closing from segment 1 (curve toward AP@175=0.2)
  //  - start boundary from segment 2 (interpolated at loop-start tick 50,
  //    halfway between AP@25=0.0 and AP@75=0.5 -> 0.25)
  bool found_wrap_start = false;
  for (const auto &p : points)
    {
      if (
        std::abs (p.position.asDouble () - 150.0) < 1e-6
        && std::abs (p.value - 0.25f) < 0.01f)
        found_wrap_start = true;
    }
  EXPECT_TRUE (found_wrap_start);

  // The point at 75 (0.5) repeats one loop length later at 175.
  EXPECT_FLOAT_EQ (find_rendered_point_at (points, 175.0)->value, 0.5f);

  // The point at 175 (0.2) lies outside the played region and must not appear.
  for (const auto &p : points)
    EXPECT_NE (p.value, 0.2f);
}

TEST_F (ClipRendererTest, SerializeAutomationClipWithPointBeforeClip)
{
  // Add an automation point before the clip start (negative position)
  add_automation_point (0.2f, -25); // 25 ticks before clip start
  add_automation_point (0.8f, 150); // 150 ticks after clip start

  std::vector<ClipRenderer::RenderedAutomationPoint> points;

  ClipRenderer::serialize_to_points (*automation_clip, points);

  // The pre-clip point (tick -25) is outside the played region and is not
  // emitted on its own...
  EXPECT_EQ (find_rendered_point_at (points, -25.0), nullptr);

  // ...but its influence is captured by the clip-start boundary control point,
  // which holds the value interpolated between the two points at tick 0:
  // (0 - (-25)) / (150 - (-25)) = 25/175 ~= 0.1429 of the way from 0.2 to 0.8.
  ASSERT_EQ (points.size (), 2u);
  EXPECT_NEAR (points[0].position.asDouble (), 0.0, 1e-6);
  EXPECT_NEAR (points[0].value, 0.2857f, 0.01f);

  // The in-range point is rendered at its own position with its exact value.
  EXPECT_NEAR (points[1].position.asDouble (), 150.0, 1e-6);
  EXPECT_FLOAT_EQ (points[1].value, 0.8f);
}

// Loop start falls in the middle of a curve. The rendered points must unwrap
// the loop: in-loop points repeat at each iteration's offset, and an
// interpolated boundary control point is emitted at every loop wrap-around.
TEST_F (ClipRendererTest, SerializeAutomationClipLoopStartMidCurve)
{
  add_automation_point (0.0f, 25);  // Before loop start
  add_automation_point (1.0f, 75);  // After loop start
  add_automation_point (0.5f, 125); // Inside loop

  // Loop 50..150 ticks (100-tick loop), total length 300 ticks (3 iterations).
  automation_clip->setTrackBounds (false);
  automation_clip->loopStartPosition ()->setTicks (50);
  automation_clip->loopEndPosition ()->setTicks (150);
  automation_clip->length ()->setTicks (300);

  std::vector<ClipRenderer::RenderedAutomationPoint> points;

  ClipRenderer::serialize_to_points (*automation_clip, points);

  // Segment 1 (intro, virt [0,150)): 3 APs. No closing boundary (last AP
  // held flat to end).
  // Segment 2 (loop,  virt [50,150)): start boundary @150, 2 APs. No closing
  // (last AP held flat).
  // Segment 3 (loop,  virt [50,100)): start boundary @250, 1 AP + closing
  // @300 (next AP@125 provides curve info).
  // Total: 3 + 1 + 2 + 1 + 1 + 1 = 9 points.
  ASSERT_EQ (points.size (), 9u);
  EXPECT_FLOAT_EQ (find_rendered_point_at (points, 25.0)->value, 0.0f);
  EXPECT_FLOAT_EQ (find_rendered_point_at (points, 75.0)->value, 1.0f);
  EXPECT_FLOAT_EQ (find_rendered_point_at (points, 125.0)->value, 0.5f);

  // Each loop wrap start carries the interpolated value at the loop start
  // (tick 50), halfway between the point at 25 (0.0) and the point at 75
  // (1.0) -> 0.5.
  EXPECT_NEAR (find_rendered_point_at (points, 150.0)->value, 0.5f, 0.01f);
  EXPECT_NEAR (find_rendered_point_at (points, 250.0)->value, 0.5f, 0.01f);

  // The point at 75 (1.0) repeats in every loop iteration.
  EXPECT_FLOAT_EQ (find_rendered_point_at (points, 175.0)->value, 1.0f);
  EXPECT_FLOAT_EQ (find_rendered_point_at (points, 275.0)->value, 1.0f);
  // The point at 125 (0.5) repeats in the second iteration.
  EXPECT_FLOAT_EQ (find_rendered_point_at (points, 225.0)->value, 0.5f);

  // No point is emitted past the clip end (300 ticks).
  for (const auto &p : points)
    EXPECT_LE (p.position.asDouble (), 300.0);
}

// When an automation point sits exactly at the loop-start position, the
// second loop iteration starts playback at that AP's virtual tick. Because
// eval_at_virt_tick returns the AP directly on an exact match (no synthetic
// boundary point is emitted), the only rendered point at the loop-wrap
// position is the AP itself, which naturally carries its own curve params.
TEST_F (ClipRendererTest, SerializeAutomationClipPointAtLoopBoundary)
{
  add_automation_point (0.0f, 25);
  add_automation_point (0.5f, 50); // exactly at loop_start
  add_automation_point (1.0f, 100);

  // Give AP1 and AP2 different curviness so we can tell them apart.
  auto * ap1 = automation_clip->get_children_view ()[0];
  ap1->curveOpts ()->setCurviness (0.8);
  ap1->curveOpts ()->setAlgorithm (dsp::CurveOptions::Algorithm::Exponent);

  auto * ap2 = automation_clip->get_children_view ()[1];
  ap2->curveOpts ()->setCurviness (-0.3);
  ap2->curveOpts ()->setAlgorithm (dsp::CurveOptions::Algorithm::Exponent);

  automation_clip->setTrackBounds (false);
  automation_clip->loopStartPosition ()->setTicks (50);
  automation_clip->loopEndPosition ()->setTicks (150);

  std::vector<ClipRenderer::RenderedAutomationPoint> points;
  ClipRenderer::serialize_to_points (*automation_clip, points);

  // The second loop iteration starts at virtual tick 50 (= AP2's position).
  // The playback position of the loop wrap is 150 (first iteration length).
  // The segment-2 start point at 150 must carry AP2's curve params.
  // (A closing boundary from the previous segment may also sit at 150 —
  // that one carries the last AP's curve, not AP2's.)
  for (const auto &p : points)
    {
      if (
        std::abs (p.position.asDouble () - 150.0) < 1e-6
        && std::abs (p.value - 0.5f) < 1e-6)
        {
          EXPECT_FLOAT_EQ (p.curve_curviness, -0.3f)
            << "Loop-start point at 150 should carry AP2's curve (curviness "
               "-0.3), got "
            << p.curve_curviness;
        }
    }
}

// ========== MIDI Control Event Rendering Tests ==========

TEST_F (ClipRendererTest, RenderMidiControlChange)
{
  auto ev_ref =
    utils::create_object<MidiControlEvent> (registry, *tempo_map_wrapper);
  auto * ev = ev_ref.get_object_as<MidiControlEvent> ();
  ev->setControlType (MidiControlEvent::EventType::ControlChange);
  ev->setChannel (2);
  ev->setController (74);
  ev->setValue (100);
  ev->position ()->setTicks (120);
  midi_clip->ArrangerObjectOwner<MidiControlEvent>::add_object (ev_ref);

  add_midi_note (60, 90, 100, 50);

  const auto messages = render_midi_messages (*midi_clip);

  // Note on, CC, and the note-offs at the loop end.
  ASSERT_EQ (messages.size (), 4u);
  EXPECT_TRUE (messages[0].isNoteOn ());

  const auto &cc_event = messages[1];
  EXPECT_TRUE (cc_event.isController ());
  EXPECT_EQ (cc_event.getControllerNumber (), 74);
  EXPECT_EQ (cc_event.getControllerValue (), 100);
  EXPECT_TRUE (messages[2].isNoteOff ());
}

TEST_F (ClipRendererTest, RenderMidiPitchBend)
{
  auto ev_ref =
    utils::create_object<MidiControlEvent> (registry, *tempo_map_wrapper);
  auto * ev = ev_ref.get_object_as<MidiControlEvent> ();
  ev->setControlType (MidiControlEvent::EventType::PitchBend);
  ev->setChannel (0);
  ev->setValue (8192);
  ev->position ()->setTicks (110);
  midi_clip->ArrangerObjectOwner<MidiControlEvent>::add_object (ev_ref);

  const auto messages = render_midi_messages (*midi_clip);

  ASSERT_EQ (messages.size (), 1u);
  EXPECT_TRUE (messages[0].isPitchWheel ());
  EXPECT_EQ (messages[0].getPitchWheelValue (), 8192);
}

TEST_F (ClipRendererTest, RenderMidiChannelPressure)
{
  auto ev_ref =
    utils::create_object<MidiControlEvent> (registry, *tempo_map_wrapper);
  auto * ev = ev_ref.get_object_as<MidiControlEvent> ();
  ev->setControlType (MidiControlEvent::EventType::ChannelPressure);
  ev->setChannel (3);
  ev->setValue (64);
  ev->position ()->setTicks (130);
  midi_clip->ArrangerObjectOwner<MidiControlEvent>::add_object (ev_ref);

  const auto messages = render_midi_messages (*midi_clip);

  ASSERT_EQ (messages.size (), 1u);
  EXPECT_TRUE (messages[0].isChannelPressure ());
  EXPECT_EQ (messages[0].getChannelPressureValue (), 64);
}

TEST_F (ClipRendererTest, RenderMidiProgramChange)
{
  auto ev_ref =
    utils::create_object<MidiControlEvent> (registry, *tempo_map_wrapper);
  auto * ev = ev_ref.get_object_as<MidiControlEvent> ();
  ev->setControlType (MidiControlEvent::EventType::ProgramChange);
  ev->setChannel (0);
  ev->setValue (42);
  ev->position ()->setTicks (100);
  midi_clip->ArrangerObjectOwner<MidiControlEvent>::add_object (ev_ref);

  const auto messages = render_midi_messages (*midi_clip);

  ASSERT_EQ (messages.size (), 1u);
  EXPECT_TRUE (messages[0].isProgramChange ());
  EXPECT_EQ (messages[0].getProgramChangeNumber (), 42);
}

TEST_F (ClipRendererTest, RenderMidiNotesAndControlEventsTogether)
{
  add_midi_note (60, 90, 100, 50);

  auto cc_ref =
    utils::create_object<MidiControlEvent> (registry, *tempo_map_wrapper);
  auto * cc = cc_ref.get_object_as<MidiControlEvent> ();
  cc->setControlType (MidiControlEvent::EventType::ControlChange);
  cc->setChannel (0);
  cc->setController (1);
  cc->setValue (127);
  cc->position ()->setTicks (105);
  midi_clip->ArrangerObjectOwner<MidiControlEvent>::add_object (cc_ref);

  const auto messages = render_midi_messages (*midi_clip);

  // Note on, CC, and the note-offs at the loop end.
  ASSERT_EQ (messages.size (), 4u);
  EXPECT_TRUE (messages[0].isNoteOn ());
  EXPECT_TRUE (messages[1].isController ());
  EXPECT_TRUE (messages[2].isNoteOff ());
}

// Source-mode clip with a tempo change: loop iterations must have non-uniform
// timeline spacing because the same source-BPM duration maps to different tick
// counts at different tempo positions.
//
// Setup: 120 BPM at tick 0, drops to 60 BPM at tick 1920. Source BPM 120.
// Loop [0, 1920) = 1 second of content at 120 BPM. Clip length 3840 (2
// iterations).
//
// Expected: note at content tick 960 appears at delta 960 (first iteration,
// before tempo change) and delta 2400 (second iteration, after tempo change).
// Spacing = 1440, NOT 1920 (which the old uniform-spacing bug would produce).
TEST_F (ClipRendererTest, RenderMidiClipSourceModeWithTempoChangeAndLoop)
{
  tempo_map->add_tempo_event (
    units::ticks (1920), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

  midi_clip->position ()->setTicks (0);
  midi_clip->length ()->setTicks (3840);
  midi_clip->setTrackBounds (false);
  midi_clip->loopStartPosition ()->setTicks (0);
  midi_clip->loopEndPosition ()->setTicks (1920);
  midi_clip->clipStartPosition ()->setTicks (0);
  midi_clip->contentWarp ()->configure_as_source (units::bpm (120.0));

  add_midi_note (60, 100, 960, 100);

  const auto messages = render_midi_messages (*midi_clip);

  std::vector<double> note_ons;
  for (const auto &message : messages)
    if (message.isNoteOn ())
      note_ons.push_back (message.getTimeStamp ());

  ASSERT_EQ (note_ons.size (), 2u)
    << "Note should appear once per loop iteration";

  EXPECT_NEAR (note_ons[0], 960.0, 1.0)
    << "First occurrence at 120 BPM: 0.5s -> 960 ticks";
  EXPECT_NEAR (note_ons[1], 2400.0, 1.0)
    << "Second occurrence: 1.5s -> 1920 + 480 = 2400 ticks";

  const auto spacing = note_ons[1] - note_ons[0];
  EXPECT_NEAR (spacing, 1440.0, 1.0)
    << "Non-uniform spacing (1440, not 1920) proves tempo change is respected";
}

// ========== First pass and loop pass ==========

namespace
{

// Returns the note-ons of @p events as (time, pitch), in order.
std::vector<std::pair<double, int>>
get_note_ons (const std::vector<dsp::TickBasedMidiEvent> &events)
{
  return events | std::views::filter ([] (const dsp::TickBasedMidiEvent &event) {
           return utils::midi::midi_is_note_on (event.data ());
         })
         | std::views::transform ([] (const dsp::TickBasedMidiEvent &event) {
             return std::make_pair (
               event.time_.in (units::ticks),
               static_cast<int> (
                 utils::midi::midi_get_note_number (event.data ())));
           })
         | std::ranges::to<std::vector> ();
}

// Returns the note-ons of @p clip over its timeline length, as (time,
// pitch) in ticks from the clip start. Reports a failure when the clip
// cannot be rendered.
std::vector<std::pair<double, int>>
timeline_note_ons_of (const MidiClip &clip)
{
  const auto rendered =
    ClipRenderer::render_midi (clip, ClipRenderMode::Timeline);
  if (!rendered.has_value ())
    {
      ADD_FAILURE () << "The clip cannot be rendered";
      return {};
    }
  return get_note_ons (unroll_midi_events (
    **rendered,
    dsp::TimelineTick{ units::ticks (clip.timelineLengthTicks ()) }));
}

} // namespace

// The MIDI clip of the fixture is 200 ticks long and loops over ticks 50 to
// 150. Its first pass covers ticks 0 to 150 and its loop pass ticks 50 to
// 150.
TEST_F (ClipRendererTest, RenderLoopingEvents)
{
  // Held across the loop start, ends at tick 140.
  add_midi_note (64, 90, 40, 100);
  // Ends at the loop end.
  add_midi_note (60, 90, 100, 50);

  const auto rendered =
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (rendered.has_value ());
  const auto &looping = **rendered;
  EXPECT_DOUBLE_EQ (looping.intro_length.asDouble (), 150.0);
  EXPECT_DOUBLE_EQ (looping.loop_length.asDouble (), 100.0);
  EXPECT_EQ (
    get_note_ons (looping.intro_events),
    (std::vector<std::pair<double, int>>{
      { 40.0,  64 },
      { 100.0, 60 }
  }));
  // In the loop pass, the note held across the loop start starts at tick 0.
  EXPECT_EQ (
    get_note_ons (looping.loop_events),
    (std::vector<std::pair<double, int>>{
      { 0.0,  64 },
      { 50.0, 60 }
  }));

  // The note-offs of the ends of both passes sound at tick 0 of the loop
  // pass, before the note-ons of that tick.
  ASSERT_EQ (looping.loop_events.size (), 5u);
  EXPECT_FALSE (utils::midi::midi_is_note_on (looping.loop_events[0].data ()));
  EXPECT_FALSE (utils::midi::midi_is_note_on (looping.loop_events[1].data ()));
  EXPECT_TRUE (utils::midi::midi_is_note_on (looping.loop_events[2].data ()));
  EXPECT_EQ (
    utils::midi::midi_get_note_number (looping.loop_events[2].data ()), 64);
}

TEST_F (ClipRendererTest, RenderLoopingEventsRefusesInvalidBounds)
{
  // The length setter enforces a minimum length.
  midi_clip->length ()->set_ticks_without_constraint (0.0);

  const auto rendered =
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Timeline);
  ASSERT_FALSE (rendered.has_value ());
  EXPECT_EQ (rendered.error (), ClipRenderError::InvalidLoopMarkers);
}

// A clip shorter than one tick is refused.
TEST_F (ClipRendererTest, RenderLoopingEventsRefusesAClipShorterThanOneTick)
{
  // The length setter enforces a minimum length.
  midi_clip->length ()->set_ticks_without_constraint (0.5);
  audio_clip->length ()->set_ticks_without_constraint (0.5);

  const auto midi_rendered =
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Timeline);
  ASSERT_FALSE (midi_rendered.has_value ());
  EXPECT_EQ (midi_rendered.error (), ClipRenderError::InvalidLoopMarkers);
  const auto audio_rendered =
    ClipRenderer::render_audio (*audio_clip, ClipRenderMode::Timeline);
  ASSERT_FALSE (audio_rendered.has_value ());
  EXPECT_EQ (audio_rendered.error (), ClipRenderError::InvalidLoopMarkers);
}

// A clip of one tick is long enough to hold its loop.
TEST_F (ClipRendererTest, RenderLoopingEventsRendersAClipOfOneTick)
{
  midi_clip->setTrackBounds (false);
  midi_clip->loopEndPosition ()->setTicks (1);
  midi_clip->loopStartPosition ()->setTicks (0);
  // The length setter enforces a minimum length.
  midi_clip->length ()->set_ticks_without_constraint (1.0);

  const auto rendered =
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Launcher);

  ASSERT_TRUE (rendered.has_value ());
  EXPECT_DOUBLE_EQ ((*rendered)->loop_length.asDouble (), 1.0);
}

// A loop that lies before the clip start is refused.
TEST_F (ClipRendererTest, RenderLoopingEventsRefusesALoopBeforeTheClipStart)
{
  midi_clip->setTrackBounds (false);
  midi_clip->clipStartPosition ()->setTicks (150);
  midi_clip->loopEndPosition ()->set_ticks_without_constraint (100.0);
  midi_clip->loopStartPosition ()->set_ticks_without_constraint (0.0);

  EXPECT_FALSE (
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Timeline)
      .has_value ());
}

// The first pass and the loop pass of an audio clip equal the source.
TEST_F (ClipRendererTest, RenderLoopingBuffer)
{
  // The clip is 1000 samples long and loops over samples 250 to 750 of its
  // source.
  audio_clip->setTrackBounds (false);
  audio_clip->length ()->setTicks (
    tempo_map->samples_to_tick (units::samples (1000)).asDouble ());
  audio_clip->loopEndPosition ()->setTicks (
    tempo_map->samples_to_tick (units::samples (750)).asDouble ());
  audio_clip->loopStartPosition ()->setTicks (
    tempo_map->samples_to_tick (units::samples (250)).asDouble ());

  const auto rendered =
    ClipRenderer::render_audio (*audio_clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (rendered.has_value ());
  const auto &looping = **rendered;
  EXPECT_EQ (looping.intro_length, units::samples (750));
  EXPECT_EQ (looping.loop_length, units::samples (500));
  EXPECT_EQ (looping.samples.getNumSamples (), 1250);

  EXPECT_FLOAT_EQ (
    looping.samples.getSample (0, 500), get_expected_sine_values (500).first);
  EXPECT_FLOAT_EQ (
    looping.samples.getSample (1, 749), get_expected_sine_values (749).second);
  EXPECT_FLOAT_EQ (
    looping.samples.getSample (0, 750), get_expected_sine_values (250).first);
  EXPECT_FLOAT_EQ (
    looping.samples.getSample (1, 1249), get_expected_sine_values (749).second);
}

// A clip whose loop covers the whole clip repeats that loop.
TEST_F (ClipRendererTest, RenderLoopingBufferRepeatsAWholeClipLoop)
{
  // 44100 frames at 100 BPM are 1600 ticks of content.
  auto clip = create_musical_test_clip (units::bpm (100.0), 44100);
  clip->length ()->setTicks (1600.0);
  ASSERT_FALSE (clip->looped ());

  const auto rendered =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Launcher);

  ASSERT_TRUE (rendered.has_value ());
  // 1600 ticks at the project tempo of 120 BPM are 36750 samples.
  EXPECT_EQ ((*rendered)->intro_length, units::samples (36750));
  EXPECT_EQ ((*rendered)->loop_length, units::samples (36750));
  EXPECT_EQ ((*rendered)->samples.getNumSamples (), 73500);
}

// A Launcher render stretches with the short analysis window and a Timeline
// render with the standard window. The two windows give different samples.
TEST_F (ClipRendererTest, LauncherAudioRenderUsesTheShortStretchWindow)
{
  auto clip = create_musical_test_clip (
    units::bpm (100.0), 44100, 2, 0.0, /*amplitude_ramp=*/true);
  clip->length ()->setTicks (1600.0);
  clip->loopStartPosition ()->setTicks (0.0);
  clip->loopEndPosition ()->setTicks (1600.0);
  clip->clipStartPosition ()->setTicks (0.0);

  auto launcher_inputs =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Launcher);
  ASSERT_TRUE (launcher_inputs.has_value ());
  EXPECT_EQ (launcher_inputs->window, dsp::StretchOptions::Window::Short);
  auto timeline_inputs =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (timeline_inputs.has_value ());
  EXPECT_EQ (timeline_inputs->window, dsp::StretchOptions::Window::Standard);

  auto launcher_prepared =
    ClipRenderer::prepare_audio_render (*clip, *launcher_inputs);
  ASSERT_TRUE (launcher_prepared.has_value ());
  EXPECT_EQ (launcher_prepared->window, dsp::StretchOptions::Window::Short);
  auto standard_prepared =
    ClipRenderer::prepare_audio_render (*clip, *launcher_inputs);
  ASSERT_TRUE (standard_prepared.has_value ());
  standard_prepared->window = dsp::StretchOptions::Window::Standard;

  const auto launcher =
    ClipRenderer::finish_audio_render (std::move (*launcher_prepared));
  const auto standard =
    ClipRenderer::finish_audio_render (std::move (*standard_prepared));
  ASSERT_EQ (
    launcher->samples.getNumSamples (), standard->samples.getNumSamples ());
  float max_difference = 0.f;
  for (const auto i : std::views::iota (0, launcher->samples.getNumSamples ()))
    {
      for (const auto channel : std::views::iota (0, 2))
        {
          max_difference =
            (std::max) (max_difference,
                        std::abs (
                          launcher->samples.getSample (channel, i)
                          - standard->samples.getSample (channel, i)));
        }
    }
  EXPECT_GT (max_difference, 0.f);
}

// A clip whose span holds only its first pass has no loop pass on the
// timeline.
TEST_F (ClipRendererTest, RenderAudioClipWithoutALoopPassRendersOnePass)
{
  // 44100 frames at 100 BPM are 1600 ticks of content.
  auto clip = create_musical_test_clip (units::bpm (100.0), 44100);
  clip->length ()->setTicks (1600.0);
  ASSERT_FALSE (clip->looped ());

  const auto rendered =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (rendered.has_value ());
  // 1600 ticks at the project tempo of 120 BPM are 36750 samples.
  EXPECT_EQ ((*rendered)->intro_length, units::samples (36750));
  EXPECT_EQ ((*rendered)->loop_length, units::samples (0));
  EXPECT_EQ ((*rendered)->samples.getNumSamples (), 36750);
}

// On the timeline a looped audio clip lies where the tempo map puts every
// pass of its span: one pass when the passes are stretched differently.
TEST_F (
  ClipRendererTest,
  RenderAudioClipRendersTheSpanAsOnePassAcrossATempoChange)
{
  // 44100 frames at 100 BPM are 1600 ticks of content.
  auto clip = create_musical_test_clip (units::bpm (100.0), 44100);
  clip->length ()->setTicks (4800.0);
  clip->loopStartPosition ()->setTicks (0.0);
  clip->loopEndPosition ()->setTicks (1600.0);
  clip->clipStartPosition ()->setTicks (0.0);
  // The third pass starts at tick 3200, where the tempo drops to 60 BPM.
  tempo_map_wrapper->addTempoEvent (
    3200, 60.0, dsp::TempoEventWrapper::CurveType::Constant);

  const auto rendered =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (rendered.has_value ());
  // The first two passes are 1600 ticks at 120 BPM each: 36750 samples.
  // The third pass is 1600 ticks at 60 BPM: 73500 samples.
  EXPECT_EQ ((*rendered)->intro_length, units::samples (36750 + 36750 + 73500));
  EXPECT_EQ ((*rendered)->loop_length, units::samples (0));
  EXPECT_EQ ((*rendered)->samples.getNumSamples (), 147000);
}

// A stretched clip whose start marker lies after the start of its source
// plays like a clip whose source starts at the marker: its render equals
// the render of that clip sample by sample. This holds for the first pass
// and loop pass of a clip at a constant tempo, for a launched clip, and for
// the one pass of a clip that a tempo change stretches in two ways.
TEST_F (
  ClipRendererTest,
  RenderAudioClipWithAClipStartPlaysLikeAClipWhoseSourceStartsThere)
{
  // 320 ticks of the source at 100 BPM are 8820 frames, and the whole
  // source of 44100 frames is 1600 ticks.
  constexpr int64_t k_marker_frames = 8820;
  constexpr double  k_marker_ticks = 320.0;
  constexpr double  k_loop_ticks = 1280.0;

  // Makes a clip of 1600 ticks that loops from its start marker to the end
  // of its source. The source of the clip either holds the whole sine and
  // the marker lies at tick 320, or it holds the sine from the marker on
  // and the marker lies at tick 0.
  const auto make_clip = [&] (bool marker_inside_source) {
    auto clip =
      marker_inside_source
        ? create_musical_test_clip (units::bpm (100.0))
        : create_musical_test_clip (
            units::bpm (100.0), 44100 - k_marker_frames, 2, 0.0, false,
            k_marker_frames);
    clip->setTrackBounds (false);
    const auto start = marker_inside_source ? k_marker_ticks : 0.0;
    clip->clipStartPosition ()->setTicks (start);
    clip->loopStartPosition ()->setTicks (start);
    clip->loopEndPosition ()->setTicks (start + k_loop_ticks);
    clip->length ()->setTicks (k_marker_ticks + k_loop_ticks);
    return clip;
  };

  // Asserts that the two clips render the same audio in @p mode, in a
  // first pass of @p intro_length samples and a loop pass of @p
  // loop_length samples.
  const auto expect_the_same_render =
    [&] (
      ClipRenderMode mode, units::sample_t intro_length,
      units::sample_t loop_length) {
      const auto with_marker = make_clip (true);
      const auto without_marker = make_clip (false);
      const auto inputs_with_marker =
        ClipRenderer::plan_audio_render (*with_marker, mode);
      ASSERT_TRUE (inputs_with_marker.has_value ());
      const auto inputs_without_marker =
        ClipRenderer::plan_audio_render (*without_marker, mode);
      ASSERT_TRUE (inputs_without_marker.has_value ());
      auto prepared_with_marker =
        ClipRenderer::prepare_audio_render (*with_marker, *inputs_with_marker);
      ASSERT_TRUE (prepared_with_marker.has_value ());
      auto prepared_without_marker = ClipRenderer::prepare_audio_render (
        *without_marker, *inputs_without_marker);
      ASSERT_TRUE (prepared_without_marker.has_value ());

      // Both prepared renders read the same stream through the same map
      // from the first sample of the render.
      ASSERT_EQ (prepared_with_marker->sources.size (), 1u);
      ASSERT_EQ (prepared_without_marker->sources.size (), 1u);
      const auto &source_with_marker = prepared_with_marker->sources.front ();
      const auto &source_without_marker =
        prepared_without_marker->sources.front ();
      EXPECT_EQ (source_with_marker.timeline_offset, units::samples (0));
      EXPECT_EQ (source_with_marker.warp, source_without_marker.warp);
      ASSERT_EQ (
        source_with_marker.native.getNumSamples (),
        source_without_marker.native.getNumSamples ());
      for (
        const auto channel :
        std::views::iota (0, source_with_marker.native.getNumChannels ()))
        {
          for (
            const auto i :
            std::views::iota (0, source_with_marker.native.getNumSamples ()))
            {
              EXPECT_FLOAT_EQ (
                source_with_marker.native.getSample (channel, i),
                source_without_marker.native.getSample (channel, i))
                << "Channel " << channel << ", sample " << i;
            }
        }

      const auto finished_with_marker =
        ClipRenderer::finish_audio_render (std::move (*prepared_with_marker));
      const auto finished_without_marker = ClipRenderer::finish_audio_render (
        std::move (*prepared_without_marker));
      for (
        const auto * finished :
        { &*finished_with_marker, &*finished_without_marker })
        {
          EXPECT_EQ (finished->intro_length, intro_length);
          EXPECT_EQ (finished->loop_length, loop_length);
          ASSERT_EQ (
            (intro_length + loop_length).in (units::samples),
            finished->samples.getNumSamples ());
        }
      for (
        const auto channel :
        std::views::iota (0, finished_with_marker->samples.getNumChannels ()))
        {
          for (
            const auto i :
            std::views::iota (0, finished_with_marker->samples.getNumSamples ()))
            {
              EXPECT_NEAR (
                finished_with_marker->samples.getSample (channel, i),
                finished_without_marker->samples.getSample (channel, i), 1e-4f)
                << "Channel " << channel << ", sample " << i;
            }
        }
    };

  // At the constant project tempo of 120 BPM, the first pass of 1280 ticks
  // takes 29400 samples, and so does the loop pass.
  expect_the_same_render (
    ClipRenderMode::Timeline, units::samples (29400), units::samples (29400));
  expect_the_same_render (
    ClipRenderMode::Launcher, units::samples (29400), units::samples (29400));

  // The tempo drops to 60 BPM at tick 800, inside the first pass. The
  // first 800 ticks take 18375 samples and the next 800 ticks take 36750
  // samples, so the clip renders its span as one pass.
  tempo_map_wrapper->addTempoEvent (
    800, 60.0, dsp::TempoEventWrapper::CurveType::Constant);
  expect_the_same_render (
    ClipRenderMode::Timeline, units::samples (18375 + 36750),
    units::samples (0));
}

// A clip renders every audio source it holds. Each source plays from its
// position in the content of the clip and ends with its last frame.
TEST_F (ClipRendererTest, RenderAudioClipRendersEachSourceFromItsPosition)
{
  auto clip =
    std::make_unique<AudioClip> (*tempo_map_wrapper, registry, nullptr);
  // 44100 frames at the project tempo of 120 BPM are 1920 ticks of content.
  add_constant_source (*clip, 0.5f, 44100, units::bpm (0.0));
  add_constant_source (*clip, 0.25f, 44100, units::bpm (0.0), 1920.0);
  clip->length ()->setTicks (3840.0);

  const auto rendered =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (rendered.has_value ());
  const auto &samples = (*rendered)->samples;
  ASSERT_EQ (samples.getNumSamples (), 2 * 44100);
  // The first half holds the first source alone.
  EXPECT_NEAR (samples.getSample (0, 22050), 0.5f, 1e-6f);
  EXPECT_NEAR (samples.getSample (1, 22050), 0.5f, 1e-6f);
  // The second half holds the second source alone.
  EXPECT_NEAR (samples.getSample (0, 66150), 0.25f, 1e-6f);
  EXPECT_NEAR (samples.getSample (1, 66150), 0.25f, 1e-6f);
}

// A source is silent before its position in the content of the clip.
TEST_F (ClipRendererTest, RenderAudioClipKeepsASourceSilentBeforeItsPosition)
{
  auto clip =
    std::make_unique<AudioClip> (*tempo_map_wrapper, registry, nullptr);
  // 44100 frames at the project tempo of 120 BPM are 1920 ticks of content.
  add_constant_source (*clip, 0.5f, 44100, units::bpm (0.0), 1920.0);
  clip->length ()->setTicks (3840.0);

  const auto rendered =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (rendered.has_value ());
  const auto &samples = (*rendered)->samples;
  ASSERT_EQ (samples.getNumSamples (), 2 * 44100);
  // The first half is silent.
  EXPECT_NEAR (samples.getSample (0, 22050), 0.0f, 1e-6f);
  EXPECT_NEAR (samples.getSample (1, 22050), 0.0f, 1e-6f);
  // The second half holds the source.
  EXPECT_NEAR (samples.getSample (0, 66150), 0.5f, 1e-6f);
  EXPECT_NEAR (samples.getSample (1, 66150), 0.5f, 1e-6f);
}

namespace
{

// Renders @p clip in @p mode, prepares its render, destroys the clip and
// finishes the prepared render. Asserts that the finished render equals
// the render of the clip sample by sample.
void
expect_finished_render_to_equal_render_before_the_clip_is_destroyed (
  std::unique_ptr<AudioClip> clip,
  ClipRenderMode             mode)
{
  const auto rendered = ClipRenderer::render_audio (*clip, mode);
  ASSERT_TRUE (rendered.has_value ());
  const auto inputs = ClipRenderer::plan_audio_render (*clip, mode);
  ASSERT_TRUE (inputs.has_value ());
  auto prepared = ClipRenderer::prepare_audio_render (*clip, *inputs);
  ASSERT_TRUE (prepared.has_value ());

  // The clip is gone before its render is finished.
  clip.reset ();
  const auto finished =
    ClipRenderer::finish_audio_render (std::move (*prepared));

  ASSERT_EQ (
    finished->samples.getNumSamples (), (*rendered)->samples.getNumSamples ());
  EXPECT_EQ (finished->intro_length, (*rendered)->intro_length);
  EXPECT_EQ (finished->loop_length, (*rendered)->loop_length);
  for (const auto channel : std::views::iota (0, 2))
    {
      for (
        const auto i : std::views::iota (0, finished->samples.getNumSamples ()))
        {
          EXPECT_FLOAT_EQ (
            finished->samples.getSample (channel, i),
            (*rendered)->samples.getSample (channel, i))
            << "Channel " << channel << ", sample " << i;
        }
    }
}

} // namespace

// The finish of a prepared render reads nothing from the clip: the clip
// can be destroyed after the preparation, and the finished render equals
// the render made before. This holds for a clip that is not stretched,
// for a stretched clip, and for the two layouts.
TEST_F (
  ClipRendererTest,
  FinishedPreparedRenderEqualsTheRenderMadeBeforeTheClipWasDestroyed)
{
  setup_audio_clip ();
  expect_finished_render_to_equal_render_before_the_clip_is_destroyed (
    std::move (audio_clip), ClipRenderMode::Timeline);
  setup_audio_clip ();
  expect_finished_render_to_equal_render_before_the_clip_is_destroyed (
    std::move (audio_clip), ClipRenderMode::Launcher);

  // 44100 frames at 100 BPM are stretched to 36750 samples at 120 BPM.
  auto stretched = create_musical_test_clip (units::bpm (100.0), 44100);
  stretched->length ()->setTicks (1600.0);
  expect_finished_render_to_equal_render_before_the_clip_is_destroyed (
    std::move (stretched), ClipRenderMode::Timeline);
  stretched = create_musical_test_clip (units::bpm (100.0), 44100);
  stretched->length ()->setTicks (1600.0);
  expect_finished_render_to_equal_render_before_the_clip_is_destroyed (
    std::move (stretched), ClipRenderMode::Launcher);

  auto stretched_with_loop =
    create_musical_test_clip (units::bpm (100.0), 44100);
  stretched_with_loop->length ()->setTicks (2400.0);
  stretched_with_loop->loopStartPosition ()->setTicks (800.0);
  stretched_with_loop->loopEndPosition ()->setTicks (1200.0);
  expect_finished_render_to_equal_render_before_the_clip_is_destroyed (
    std::move (stretched_with_loop), ClipRenderMode::Timeline);

  auto looped = create_musical_test_clip (units::bpm (0.0), 88200);
  looped->length ()->setTicks (3840.0);
  looped->loopEndPosition ()->setTicks (960.0);
  expect_finished_render_to_equal_render_before_the_clip_is_destroyed (
    std::move (looped), ClipRenderMode::Timeline);
}

// A prepared render holds a source only up to its last frame, so that the
// stretch sees the end of the audio and no silence after it.
TEST_F (ClipRendererTest, PreparedRenderHoldsASourceUpToItsLastFrame)
{
  // 44100 frames at 100 BPM are 1600 ticks of content. The clip is twice
  // as long, so its second half is silent.
  auto clip = create_musical_test_clip (units::bpm (100.0), 44100);
  clip->length ()->setTicks (3200.0);

  const auto inputs =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (inputs.has_value ());
  const auto prepared = ClipRenderer::prepare_audio_render (*clip, *inputs);

  ASSERT_TRUE (prepared.has_value ());
  // 3200 ticks at the project tempo of 120 BPM are 73500 samples.
  EXPECT_EQ (prepared->length, units::samples (73500));
  ASSERT_EQ (prepared->sources.size (), 1u);
  const auto &source = prepared->sources.front ();
  EXPECT_EQ (source.native.getNumSamples (), 44100);
  EXPECT_TRUE (source.needs_stretch);
  EXPECT_EQ (source.timeline_offset, units::samples (0));
  ASSERT_TRUE (source.warp.is_valid ());
  EXPECT_EQ (source.warp.source_length, units::samples (44100));
  // The source alone is stretched to 1600 ticks at 120 BPM.
  EXPECT_EQ (source.warp.output_length, units::samples (36750));
}

// A prepared render reads a source up to the number of frames of its
// plan, also when the source gained frames after the plan was made.
TEST_F (ClipRendererTest, PreparedRenderReadsASourceUpToTheFramesOfItsPlan)
{
  // 3840 ticks at the project tempo of 120 BPM are 88200 samples, so the
  // clip reads its whole source.
  auto clip = create_musical_test_clip (units::bpm (0.0), 44100);
  clip->length ()->setTicks (3840.0);
  const auto inputs =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (inputs.has_value ());
  ASSERT_EQ (inputs->sources.size (), 1u);
  ASSERT_EQ (inputs->sources.front ().frames, units::samples (44100));

  auto &source =
    clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  const auto temp_dir = utils::io::make_tmp_dir ();
  auto       store = std::make_shared<dsp::AudioBlockStore> (
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "blocks");
  source.set_store (store);
  source.flush_tail ();
  utils::audio::AudioBuffer appended (2, 2000);
  source.append_frames (appended);
  ASSERT_EQ (source.get_num_frames (), units::samples (46100));

  const auto prepared = ClipRenderer::prepare_audio_render (*clip, *inputs);

  ASSERT_TRUE (prepared.has_value ());
  ASSERT_EQ (prepared->sources.size (), 1u);
  EXPECT_EQ (prepared->sources.front ().native.getNumSamples (), 44100);
}

// A clip with a transform entry reads its source up to the number of
// frames of its plan, also when the source gained frames after the plan
// was made.
TEST_F (
  ClipRendererTest,
  PreparedRenderOfAClipWithATransformEntryReadsASourceUpToTheFramesOfItsPlan)
{
  // The source holds 88200 frames, and the clip plays its first 44100
  // frames (1920 ticks at the project tempo of 120 BPM).
  auto clip = create_musical_test_clip (units::bpm (0.0), 88200);
  clip->length ()->setTicks (1920.0);
  // The clip reverses a range that is longer than the source.
  clip->set_transform_entries (
    {
      AudioFunction::Entry{
                           .start = dsp::ContentTick{ units::ticks (0.0) },
                           .end = dsp::ContentTick{ units::ticks (7680.0) },
                           .kind = AudioFunction::Reverse{} }
  });
  const auto inputs =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (inputs.has_value ());
  ASSERT_EQ (inputs->sources.size (), 1u);
  ASSERT_EQ (inputs->sources.front ().frames, units::samples (88200));
  const auto before = ClipRenderer::prepare_audio_render (*clip, *inputs);
  ASSERT_TRUE (before.has_value ());
  ASSERT_EQ (before->sources.size (), 1u);
  ASSERT_EQ (before->sources.front ().native.getNumSamples (), 44100);

  // 2000 frames are appended to the source after the plan was made.
  auto &source =
    clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  const auto temp_dir = utils::io::make_tmp_dir ();
  auto       store = std::make_shared<dsp::AudioBlockStore> (
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "blocks");
  source.set_store (store);
  source.flush_tail ();
  utils::audio::AudioBuffer appended (2, 2000);
  for (const auto channel : std::views::iota (0, 2))
    {
      std::ranges::fill (
        appended.getWritePointer (channel),
        appended.getWritePointer (channel) + appended.getNumSamples (), 0.25f);
    }
  source.append_frames (appended);
  ASSERT_EQ (source.get_num_frames (), units::samples (90200));

  const auto after = ClipRenderer::prepare_audio_render (*clip, *inputs);

  ASSERT_TRUE (after.has_value ());
  ASSERT_EQ (after->sources.size (), 1u);
  const auto &native = after->sources.front ().native;
  const auto &earlier = before->sources.front ().native;
  ASSERT_EQ (native.getNumSamples (), earlier.getNumSamples ());
  for (const auto channel : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, native.getNumSamples ()))
        {
          EXPECT_FLOAT_EQ (
            native.getSample (channel, i), earlier.getSample (channel, i))
            << "Channel " << channel << ", sample " << i;
        }
    }
}

// A source that starts where the content of the render ends holds no
// frames in the render and is left out of the prepared render.
TEST_F (ClipRendererTest, PreparedRenderLeavesOutASourceWithoutFrames)
{
  auto clip =
    std::make_unique<AudioClip> (*tempo_map_wrapper, registry, nullptr);
  // 44100 frames at the project tempo of 120 BPM are 1920 ticks of content.
  add_constant_source (*clip, 0.5f, 44100, units::bpm (0.0), 1920.0);
  clip->length ()->setTicks (1920.0);

  const auto inputs =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (inputs.has_value ());
  auto prepared = ClipRenderer::prepare_audio_render (*clip, *inputs);

  ASSERT_TRUE (prepared.has_value ());
  EXPECT_TRUE (prepared->sources.empty ());
  const auto finished =
    ClipRenderer::finish_audio_render (std::move (*prepared));
  ASSERT_EQ (finished->samples.getNumSamples (), 44100);
  EXPECT_FLOAT_EQ (finished->samples.getSample (0, 22050), 0.0f);
}

// Each source of a clip is stretched through a warp at its own BPM.
TEST_F (ClipRendererTest, PreparedRenderStretchesEachSourceAtItsOwnBpm)
{
  auto clip =
    std::make_unique<AudioClip> (*tempo_map_wrapper, registry, nullptr);
  // 44100 frames at 100 BPM are 1600 ticks of content, and at 150 BPM
  // they are 2400 ticks.
  add_constant_source (*clip, 0.5f, 44100, units::bpm (100.0));
  add_constant_source (*clip, 0.25f, 44100, units::bpm (150.0), 1600.0);
  clip->length ()->setTicks (4000.0);

  const auto inputs =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (inputs.has_value ());
  auto prepared = ClipRenderer::prepare_audio_render (*clip, *inputs);

  ASSERT_TRUE (prepared.has_value ());
  // 4000 ticks at the project tempo of 120 BPM are 91875 samples.
  EXPECT_EQ (prepared->length, units::samples (91875));
  ASSERT_EQ (prepared->sources.size (), 2u);
  // The first source is stretched from 1600 ticks at 100 BPM to 1600 ticks
  // at 120 BPM.
  EXPECT_EQ (prepared->sources[0].timeline_offset, units::samples (0));
  EXPECT_EQ (prepared->sources[0].warp.output_length, units::samples (36750));
  // The second source starts where the first one ends and is stretched from
  // 2400 ticks at 150 BPM to 2400 ticks at 120 BPM.
  EXPECT_EQ (prepared->sources[1].timeline_offset, units::samples (36750));
  EXPECT_EQ (prepared->sources[1].warp.output_length, units::samples (55125));

  const auto finished =
    ClipRenderer::finish_audio_render (std::move (*prepared));
  const auto &samples = finished->samples;
  ASSERT_EQ (samples.getNumSamples (), 91875);
  EXPECT_NEAR (samples.getSample (0, 18000), 0.5f, 1e-2f);
  EXPECT_NEAR (samples.getSample (0, 36750 + 27000), 0.25f, 1e-2f);
}

// The inputs of a render are equal for a clip that did not change, and
// change with the gain of the clip and with the tempo of the project.
TEST_F (ClipRendererTest, RenderInputsFollowTheGainAndTheTempo)
{
  auto       clip = create_musical_test_clip (units::bpm (100.0), 44100);
  const auto before =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (before.has_value ());
  ASSERT_EQ (before->sources.size (), 1u);
  EXPECT_TRUE (before->sources.front ().needs_stretch);
  // 1600 ticks at the project tempo of 120 BPM are 36750 samples.
  EXPECT_EQ (before->length, units::samples (36750));

  const auto again =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (again.has_value ());
  EXPECT_EQ (*again, *before);

  // The gain of the clip is part of the inputs.
  clip->setGain (0.5f);
  const auto with_gain =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (with_gain.has_value ());
  EXPECT_NE (*with_gain, *before);

  // At 60 BPM the clip is twice as long on the timeline.
  tempo_map_wrapper->addTempoEvent (
    0, 60.0, dsp::TempoEventWrapper::CurveType::Constant);
  const auto at_other_tempo =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (at_other_tempo.has_value ());
  EXPECT_NE (*at_other_tempo, *with_gain);
  EXPECT_EQ (at_other_tempo->length, units::samples (73500));
}

// The inputs of a render change when a transform entry is added to the
// clip.
TEST_F (ClipRendererTest, RenderInputsFollowTheTransformEntries)
{
  auto       clip = create_musical_test_clip (units::bpm (100.0), 44100);
  const auto before =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (before.has_value ());
  EXPECT_TRUE (before->transform_entries.empty ());

  clip->set_transform_entries (
    {
      AudioFunction::Entry{
                           .start = dsp::ContentTick{ units::ticks (0.0) },
                           .end = dsp::ContentTick{ units::ticks (1600.0) },
                           .kind = AudioFunction::Invert{} }
  });
  const auto with_entry =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (with_entry.has_value ());
  ASSERT_EQ (with_entry->transform_entries.size (), 1u);
  EXPECT_NE (*with_entry, *before);
}

// A clip that grew keeps the audio of its render and gets the audio of the
// new part. The result is the render of the whole clip.
TEST_F (ClipRendererTest, ExtendAudioRenderOfAClipThatGrew)
{
  auto clip = create_musical_test_clip (
    units::bpm (0.0), 88200, 2, 0.0, /*amplitude_ramp=*/true);
  clip->length ()->setTicks (1920.0);
  ASSERT_FALSE (clip->looped ());
  const auto shorter =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (shorter.has_value ());
  ASSERT_EQ ((*shorter)->samples.getNumSamples (), 44100);

  // The clip grows to the length of its source.
  clip->length ()->setTicks (3840.0);
  const auto whole =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (whole.has_value ());

  const auto extended = ClipRenderer::extend_audio_render (*clip, **shorter);

  ASSERT_TRUE (extended.has_value ());
  EXPECT_EQ ((*extended)->intro_length, units::samples (88200));
  EXPECT_EQ ((*extended)->loop_length, units::samples (0));
  ASSERT_EQ ((*extended)->samples.getNumSamples (), 88200);
  for (const auto channel : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, 88200))
        {
          EXPECT_FLOAT_EQ (
            (*extended)->samples.getSample (channel, i),
            (*whole)->samples.getSample (channel, i))
            << "Channel " << channel << ", sample " << i;
        }
    }
  // The render of the shorter clip is unchanged.
  EXPECT_EQ ((*shorter)->samples.getNumSamples (), 44100);
}

// The new part of a clip that grew is read from its own blocks of the audio
// source. The first block of the source is missing here, so a read of the
// whole source fails.
TEST_F (ClipRendererTest, ExtendAudioRenderReadsOnlyTheNewPartOfTheSource)
{
  constexpr int64_t block_frames =
    dsp::AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float));
  const int64_t first_length = block_frames + 500;
  const int64_t frames = 2 * block_frames + 1000;
  auto          clip = create_musical_test_clip (units::bpm (0.0), frames);
  clip->length ()->setTicks (
    tempo_map->samples_to_tick (units::samples (first_length)).asDouble ());
  ASSERT_FALSE (clip->looped ());
  const auto shorter =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (shorter.has_value ());
  ASSERT_EQ ((*shorter)->samples.getNumSamples (), first_length);

  auto &source =
    clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  const auto temp_dir = utils::io::make_tmp_dir ();
  auto       store = std::make_shared<dsp::AudioBlockStore> (
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "blocks");
  source.set_store (store);
  source.flush_tail ();
  ASSERT_GE (source.get_spans ().size (), 2u);
  store->delete_block (source.get_spans ().front ().block);

  // The clip grows to the end of the source.
  clip->length ()->setTicks (
    tempo_map->samples_to_tick (units::samples (frames)).asDouble ());
  const auto extended = ClipRenderer::extend_audio_render (*clip, **shorter);

  ASSERT_TRUE (extended.has_value ());
  ASSERT_EQ ((*extended)->samples.getNumSamples (), frames);
  // The appended part holds the source: a 441 Hz sine that starts at 0.
  for (const auto i : { first_length + 25, first_length + 125, frames - 26 })
    {
      EXPECT_NEAR (
        (*extended)->samples.getSample (0, static_cast<int> (i)),
        static_cast<float> (std::sin (2.0 * M_PI * 441.0 * i / 44100.0)), 1e-4f)
        << "Sample " << i;
    }
}

// A clip whose span holds a loop pass after it grew is rendered again.
TEST_F (ClipRendererTest, ExtendAudioRenderOfAClipThatLoopsAfterItGrew)
{
  auto clip = create_musical_test_clip (units::bpm (0.0), 88200);
  clip->length ()->setTicks (1920.0);
  const auto shorter =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (shorter.has_value ());

  // The clip grows and repeats its first second.
  clip->length ()->setTicks (3840.0);
  clip->loopStartPosition ()->setTicks (0.0);
  clip->loopEndPosition ()->setTicks (960.0);
  const auto extended = ClipRenderer::extend_audio_render (*clip, **shorter);

  ASSERT_TRUE (extended.has_value ());
  // The render holds the first pass and one loop pass.
  EXPECT_EQ ((*extended)->intro_length, units::samples (22050));
  EXPECT_EQ ((*extended)->loop_length, units::samples (22050));
  EXPECT_EQ ((*extended)->samples.getNumSamples (), 44100);
}

// A stretched clip is rendered again after it grew, because the stretch of
// its new part depends on the audio before it.
TEST_F (ClipRendererTest, ExtendAudioRenderOfAStretchedClip)
{
  // 44100 frames at 100 BPM are 1600 ticks of content.
  auto clip = create_musical_test_clip (units::bpm (100.0), 44100);
  clip->length ()->setTicks (1600.0);
  ASSERT_FALSE (clip->looped ());
  const auto shorter =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (shorter.has_value ());
  ASSERT_EQ ((*shorter)->samples.getNumSamples (), 36750);

  clip->length ()->setTicks (3200.0);
  const auto extended = ClipRenderer::extend_audio_render (*clip, **shorter);

  ASSERT_TRUE (extended.has_value ());
  // 3200 ticks at the project tempo of 120 BPM are 73500 samples.
  EXPECT_EQ ((*extended)->intro_length, units::samples (73500));
  EXPECT_EQ ((*extended)->loop_length, units::samples (0));
  EXPECT_EQ ((*extended)->samples.getNumSamples (), 73500);
}

// A clip that gains a transform entry after its earlier render is rendered
// again as a whole when it grows.
TEST_F (
  ClipRendererTest,
  ExtendAudioRenderOfAClipWithATransformEntryRendersTheWholeClip)
{
  auto clip = create_musical_test_clip (units::bpm (0.0), 88200);
  clip->length ()->setTicks (1920.0);
  const auto before =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (before.has_value ());

  // The clip inverts its audio and grows to two seconds.
  clip->set_transform_entries (
    {
      AudioFunction::Entry{
                           .start = dsp::ContentTick{ units::ticks (0.0) },
                           .end = dsp::ContentTick{ units::ticks (3840.0) },
                           .kind = AudioFunction::Invert{} }
  });
  clip->length ()->setTicks (3840.0);
  const auto extended = ClipRenderer::extend_audio_render (*clip, **before);
  const auto whole =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (extended.has_value ());
  ASSERT_TRUE (whole.has_value ());
  // The whole render holds the inverted audio of the earlier render.
  EXPECT_NEAR (
    (*whole)->samples.getSample (0, 25), -(*before)->samples.getSample (0, 25),
    1e-6f);
  ASSERT_EQ (
    (*extended)->samples.getNumSamples (), (*whole)->samples.getNumSamples ());
  for (const auto channel : std::views::iota (0, 2))
    {
      for (
        const auto i : std::views::iota (0, (*whole)->samples.getNumSamples ()))
        {
          EXPECT_FLOAT_EQ (
            (*extended)->samples.getSample (channel, i),
            (*whole)->samples.getSample (channel, i))
            << "Channel " << channel << ", sample " << i;
        }
    }
}

// A clip plays its source once only when each position of the clip is a
// frame of the source: with one source at the start of its content,
// with its start marker at the start of its content, without transform
// entries, without a loop pass over its span, and not stretched.
TEST_F (
  ClipRendererTest,
  PlaysTheSourceOnceOnlyWithoutTransformEntriesALoopPassOrStretch)
{
  auto clip = create_musical_test_clip (units::bpm (0.0), 88200);
  clip->length ()->setTicks (1920.0);
  EXPECT_TRUE (ClipRenderer::plays_the_source_once (*clip));

  // The clip repeats its first second.
  clip->loopEndPosition ()->setTicks (960.0);
  EXPECT_FALSE (ClipRenderer::plays_the_source_once (*clip));

  // The loop ends with the clip again.
  clip->loopEndPosition ()->setTicks (1920.0);
  EXPECT_TRUE (ClipRenderer::plays_the_source_once (*clip));

  // A transform entry changes the audio of the clip.
  clip->set_transform_entries (
    {
      AudioFunction::Entry{
                           .start = dsp::ContentTick{ units::ticks (0.0) },
                           .end = dsp::ContentTick{ units::ticks (1920.0) },
                           .kind = AudioFunction::Invert{} }
  });
  EXPECT_FALSE (ClipRenderer::plays_the_source_once (*clip));

  // 44100 frames at 100 BPM are stretched to the project tempo of 120 BPM.
  auto stretched = create_musical_test_clip (units::bpm (100.0), 44100);
  stretched->length ()->setTicks (1600.0);
  EXPECT_FALSE (ClipRenderer::plays_the_source_once (*stretched));

  // The content of the clip starts inside its source, so the span of the
  // clip holds a loop pass.
  auto shifted = create_musical_test_clip (units::bpm (0.0), 88200);
  shifted->length ()->setTicks (2400.0);
  shifted->set_loop_range (
    dsp::ContentTick{ units::ticks (480.0) },
    dsp::ContentTick{ units::ticks (480.0) },
    dsp::ContentTick{ units::ticks (2400.0) });
  EXPECT_FALSE (ClipRenderer::plays_the_source_once (*shifted));

  // The content of the clip starts inside its source, and the clip holds
  // no loop pass.
  auto cut_clip = create_musical_test_clip (units::bpm (0.0), 88200);
  cut_clip->length ()->setTicks (1920.0);
  cut_clip->set_loop_range (
    dsp::ContentTick{ units::ticks (480.0) },
    dsp::ContentTick{ units::ticks (0.0) },
    dsp::ContentTick{ units::ticks (2400.0) });
  EXPECT_FALSE (ClipRenderer::plays_the_source_once (*cut_clip));

  // The source starts inside the content of the clip, so the samples
  // before its position are silent.
  auto positioned =
    std::make_unique<AudioClip> (*tempo_map_wrapper, registry, nullptr);
  add_constant_source (*positioned, 1.0f, 88200, units::bpm (0.0), 480.0);
  positioned->length ()->setTicks (1920.0);
  EXPECT_FALSE (ClipRenderer::plays_the_source_once (*positioned));

  // A clip without an audio source plays none.
  AudioClip clip_without_source (*tempo_map_wrapper, registry, nullptr);
  EXPECT_FALSE (ClipRenderer::plays_the_source_once (clip_without_source));
}

// A clip that starts at a cut inside its loop and keeps the loop range of
// the clip it was cut from plays the audio from the cut to the end of the
// loop.
TEST_F (
  ClipRendererTest,
  RenderAudioOfAClipThatStartsInsideItsLoopPlaysFromTheStartMarker)
{
  // 2 seconds at 120 BPM: 3840 ticks and 88200 frames.
  auto whole_clip = create_musical_test_clip (units::bpm (0.0), 88200);
  whole_clip->length ()->setTicks (3840.0);
  const auto whole = read_clip_playback (*whole_clip);
  ASSERT_EQ (whole.getNumSamples (), 88200);

  for (const auto cut : { 960.0, 2880.0 })
    {
      auto cut_clip = create_musical_test_clip (units::bpm (0.0), 88200);
      cut_clip->length ()->setTicks (3840.0 - cut);
      cut_clip->set_loop_range (
        dsp::ContentTick{ units::ticks (cut) }, dsp::ContentTick{},
        dsp::ContentTick{ units::ticks (3840.0) });
      const auto part = read_clip_playback (*cut_clip);

      const auto cut_frame = tempo_map->tick_to_samples_rounded (
        dsp::TimelineTick{ units::ticks (cut) });
      ASSERT_EQ (part.getNumSamples (), 88200 - cut_frame.in (units::samples))
        << "cut at tick " << cut;
      expect_samples_from (part, whole, cut_frame.in<int> (units::samples));
    }
}

// A clip that starts at a cut inside its loop and keeps the loop range of
// the clip it was cut from plays the events from the cut to the end of the
// loop.
TEST_F (
  ClipRendererTest,
  RenderMidiOfAClipThatStartsInsideItsLoopPlaysFromTheStartMarker)
{
  midi_clip->setTrackBounds (false);
  midi_clip->length ()->setTicks (3840);
  midi_clip->set_loop_range (
    dsp::ContentTick{}, dsp::ContentTick{},
    dsp::ContentTick{ units::ticks (3840.0) });
  add_midi_note (60, 100, 100, 200);
  add_midi_note (61, 100, 500, 200);
  add_midi_note (62, 100, 1500, 200);
  add_midi_note (63, 100, 3000, 400);
  const auto whole = timeline_note_ons_of (*midi_clip);
  ASSERT_EQ (
    whole,
    (std::vector<std::pair<double, int>>{
      { 100.0,  60 },
      { 500.0,  61 },
      { 1500.0, 62 },
      { 3000.0, 63 }
  }));

  for (const auto cut : { 960.0, 2880.0 })
    {
      midi_clip->length ()->setTicks (3840.0 - cut);
      midi_clip->set_loop_range (
        dsp::ContentTick{ units::ticks (cut) }, dsp::ContentTick{},
        dsp::ContentTick{ units::ticks (3840.0) });

      std::vector<std::pair<double, int>> expected;
      for (const auto &[time, pitch] : whole)
        {
          if (time >= cut)
            expected.emplace_back (time - cut, pitch);
        }
      EXPECT_EQ (timeline_note_ons_of (*midi_clip), expected)
        << "cut at tick " << cut;
    }
}

// A clip that holds no loop pass over its span plays its first pass only.
// The frames of the render past the first pass are silent.
TEST_F (
  ClipRendererTest,
  RenderAudioOfAClipThatHoldsNoLoopPassIsSilentAfterItsFirstPass)
{
  // At 120 BPM a tick is 22.96875 frames long. The clip starts at frame
  // 207 of its source and its first pass ends at frame 390. The render is
  // 184 frames long, so its last frame lies past the first pass. The
  // source starts at frame 25 of the sine, which holds 1 in both channels.
  auto clip =
    create_musical_test_clip (units::bpm (0.0), 88200, 2, 0.0, false, 25);
  clip->length ()->setTicks (8.0);
  clip->set_loop_range (
    dsp::ContentTick{ units::ticks (9.0) },
    dsp::ContentTick{ units::ticks (0.0) },
    dsp::ContentTick{ units::ticks (17.0) });

  const auto rendered =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (rendered.has_value ());
  const auto &samples = (*rendered)->samples;
  ASSERT_EQ (samples.getNumSamples (), 184);
  for (const auto channel : std::views::iota (0, 2))
    {
      EXPECT_FLOAT_EQ (samples.getSample (channel, 183), 0.0f);
    }
}

// The render after an append reads only the frames of the source from the
// first appended frame on. The first block of the source is missing here,
// so a read of the whole source fails.
TEST_F (ClipRendererTest, RenderAudioFromSourceFrameReadsOnlyTheFramesAfterIt)
{
  constexpr int64_t block_frames =
    dsp::AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float));
  const int64_t source_frames = block_frames + 500;
  const int64_t appended_frames = 2000;
  // The clip is longer than its source, so its end is silent at first.
  const int64_t clip_frames = 2 * block_frames;
  auto clip = create_musical_test_clip (units::bpm (0.0), source_frames);
  clip->length ()->setTicks (
    tempo_map->samples_to_tick (units::samples (clip_frames)).asDouble ());
  const auto before =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (before.has_value ());
  ASSERT_EQ ((*before)->samples.getNumSamples (), clip_frames);

  auto &source =
    clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  const auto temp_dir = utils::io::make_tmp_dir ();
  auto       store = std::make_shared<dsp::AudioBlockStore> (
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "blocks");
  source.set_store (store);
  source.flush_tail ();
  ASSERT_GE (source.get_spans ().size (), 2u);
  store->delete_block (source.get_spans ().front ().block);

  utils::audio::AudioBuffer appended (2, static_cast<int> (appended_frames));
  for (const auto channel : std::views::iota (0, 2))
    {
      std::ranges::fill (
        appended.getWritePointer (channel),
        appended.getWritePointer (channel) + appended.getNumSamples (), 0.25f);
    }
  source.append_frames (appended);

  const auto rendered = ClipRenderer::render_audio_from_source_frame (
    *clip, **before, units::samples (source_frames));

  ASSERT_TRUE (rendered.has_value ());
  EXPECT_EQ ((*rendered)->intro_length, units::samples (clip_frames));
  EXPECT_EQ ((*rendered)->samples.getNumSamples (), clip_frames);
  for (const auto channel : std::views::iota (0, 2))
    {
      // The frames before the append are those of the earlier render.
      for (const auto i : { int64_t{ 0 }, int64_t{ 25 }, source_frames - 1 })
        {
          EXPECT_FLOAT_EQ (
            (*rendered)->samples.getSample (channel, static_cast<int> (i)),
            (*before)->samples.getSample (channel, static_cast<int> (i)))
            << "Channel " << channel << ", sample " << i;
        }
      // The appended frames lie where the source was silent before.
      for (
        const auto i :
        { source_frames, source_frames + 1000,
          source_frames + appended_frames - 1 })
        {
          EXPECT_FLOAT_EQ (
            (*rendered)->samples.getSample (channel, static_cast<int> (i)),
            0.25f)
            << "Sample " << i;
        }
      // The source still ends before the clip.
      EXPECT_FLOAT_EQ (
        (*rendered)->samples.getSample (
          channel, static_cast<int> (source_frames + appended_frames)),
        0.0f);
    }
}

// A clip that repeats a loop pass is rendered again as a whole after frames
// were appended to its source.
TEST_F (
  ClipRendererTest,
  RenderAudioFromSourceFrameOfAClipThatLoopsRendersTheWholeClip)
{
  auto clip = create_musical_test_clip (units::bpm (0.0), 88200);
  clip->length ()->setTicks (3840.0);
  const auto before =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (before.has_value ());
  ASSERT_EQ ((*before)->samples.getNumSamples (), 88200);

  // The clip repeats its first second.
  clip->loopStartPosition ()->setTicks (0.0);
  clip->loopEndPosition ()->setTicks (960.0);
  auto &source =
    clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  const auto temp_dir = utils::io::make_tmp_dir ();
  auto       store = std::make_shared<dsp::AudioBlockStore> (
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "blocks");
  source.set_store (store);
  source.flush_tail ();
  utils::audio::AudioBuffer appended (2, 2000);
  for (const auto channel : std::views::iota (0, 2))
    {
      std::ranges::fill (
        appended.getWritePointer (channel),
        appended.getWritePointer (channel) + appended.getNumSamples (), 0.25f);
    }
  source.append_frames (appended);

  const auto rendered = ClipRenderer::render_audio_from_source_frame (
    *clip, **before, units::samples (88200));
  const auto whole =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (rendered.has_value ());
  ASSERT_TRUE (whole.has_value ());
  // The render holds the first pass and one loop pass.
  EXPECT_EQ ((*rendered)->intro_length, units::samples (22050));
  EXPECT_EQ ((*rendered)->loop_length, units::samples (22050));
  EXPECT_EQ ((*rendered)->samples.getNumSamples (), 44100);
  for (const auto channel : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, 44100))
        {
          EXPECT_FLOAT_EQ (
            (*rendered)->samples.getSample (channel, i),
            (*whole)->samples.getSample (channel, i))
            << "Channel " << channel << ", sample " << i;
        }
    }
}

// A clip that gains a transform entry after its earlier render is rendered
// again as a whole when frames were appended to its source.
TEST_F (
  ClipRendererTest,
  RenderAudioFromSourceFrameOfAClipWithATransformEntryRendersTheWholeClip)
{
  auto clip = create_musical_test_clip (units::bpm (0.0), 88200);
  clip->length ()->setTicks (1920.0);
  const auto before =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (before.has_value ());

  // The clip inverts its audio.
  clip->set_transform_entries (
    {
      AudioFunction::Entry{
                           .start = dsp::ContentTick{ units::ticks (0.0) },
                           .end = dsp::ContentTick{ units::ticks (1920.0) },
                           .kind = AudioFunction::Invert{} }
  });
  auto &source =
    clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  const auto temp_dir = utils::io::make_tmp_dir ();
  auto       store = std::make_shared<dsp::AudioBlockStore> (
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "blocks");
  source.set_store (store);
  source.flush_tail ();
  utils::audio::AudioBuffer appended (2, 2000);
  for (const auto channel : std::views::iota (0, 2))
    {
      std::ranges::fill (
        appended.getWritePointer (channel),
        appended.getWritePointer (channel) + appended.getNumSamples (), 0.25f);
    }
  source.append_frames (appended);

  const auto rendered = ClipRenderer::render_audio_from_source_frame (
    *clip, **before, units::samples (88200));
  const auto whole =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (rendered.has_value ());
  ASSERT_TRUE (whole.has_value ());
  // The whole render holds the inverted audio of the earlier render.
  EXPECT_NEAR (
    (*whole)->samples.getSample (0, 25), -(*before)->samples.getSample (0, 25),
    1e-6f);
  ASSERT_EQ (
    (*rendered)->samples.getNumSamples (), (*whole)->samples.getNumSamples ());
  for (const auto channel : std::views::iota (0, 2))
    {
      for (
        const auto i : std::views::iota (0, (*whole)->samples.getNumSamples ()))
        {
          EXPECT_FLOAT_EQ (
            (*rendered)->samples.getSample (channel, i),
            (*whole)->samples.getSample (channel, i))
            << "Channel " << channel << ", sample " << i;
        }
    }
}

// A first appended frame at or past the end of the clip adds nothing to the
// earlier render.
TEST_F (
  ClipRendererTest,
  RenderAudioFromSourceFrameAtTheClipEndKeepsTheEarlierRender)
{
  auto clip = create_musical_test_clip (units::bpm (0.0), 88200);
  clip->length ()->setTicks (1920.0);
  const auto before =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (before.has_value ());
  const auto clip_frames = (*before)->samples.getNumSamples ();

  for (const auto first_new_frame : { clip_frames, clip_frames + 5000 })
    {
      const auto rendered = ClipRenderer::render_audio_from_source_frame (
        *clip, **before, units::samples (first_new_frame));
      ASSERT_TRUE (rendered.has_value ());
      ASSERT_EQ ((*rendered)->samples.getNumSamples (), clip_frames);
      for (const auto channel : std::views::iota (0, 2))
        {
          for (const auto i : std::views::iota (0, clip_frames))
            {
              EXPECT_FLOAT_EQ (
                (*rendered)->samples.getSample (channel, i),
                (*before)->samples.getSample (channel, i))
                << "Channel " << channel << ", sample " << i;
            }
        }
    }
}

// A clip that is shorter than its earlier render gets the samples of that
// render up to its end.
TEST_F (
  ClipRendererTest,
  RenderAudioFromSourceFrameOfAClipThatShrankCutsTheEarlierRender)
{
  auto clip = create_musical_test_clip (units::bpm (0.0), 88200);
  clip->length ()->setTicks (1920.0);
  const auto before =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (before.has_value ());
  ASSERT_EQ ((*before)->samples.getNumSamples (), 44100);

  // The clip shrinks to one second.
  clip->length ()->setTicks (960.0);
  const auto rendered = ClipRenderer::render_audio_from_source_frame (
    *clip, **before, units::samples (44100));
  const auto whole =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (rendered.has_value ());
  ASSERT_TRUE (whole.has_value ());
  ASSERT_EQ ((*rendered)->samples.getNumSamples (), 22050);
  ASSERT_EQ ((*whole)->samples.getNumSamples (), 22050);
  for (const auto channel : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, 22050))
        {
          EXPECT_FLOAT_EQ (
            (*rendered)->samples.getSample (channel, i),
            (*whole)->samples.getSample (channel, i))
            << "Channel " << channel << ", sample " << i;
        }
    }
}

// A launched clip repeats its first loop pass, also when the tempo stretches
// the passes of its span differently.
TEST_F (
  ClipRendererTest,
  RenderLauncherAudioClipKeepsItsLoopPassAcrossATempoChange)
{
  // 44100 frames at 100 BPM are 1600 ticks of content.
  auto clip = create_musical_test_clip (units::bpm (100.0), 44100);
  clip->length ()->setTicks (3200.0);
  clip->loopStartPosition ()->setTicks (0.0);
  clip->loopEndPosition ()->setTicks (1600.0);
  clip->clipStartPosition ()->setTicks (0.0);
  // The loop pass starts at tick 1600, where the tempo drops to 60 BPM.
  tempo_map_wrapper->addTempoEvent (
    1600, 60.0, dsp::TempoEventWrapper::CurveType::Constant);

  const auto rendered =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Launcher);

  ASSERT_TRUE (rendered.has_value ());
  // The first pass is 1600 ticks at 120 BPM: 36750 samples. The loop pass
  // is 1600 ticks at 60 BPM: 73500 samples.
  EXPECT_EQ ((*rendered)->intro_length, units::samples (36750));
  EXPECT_EQ ((*rendered)->loop_length, units::samples (73500));
  EXPECT_EQ ((*rendered)->samples.getNumSamples (), 36750 + 73500);
}

// The clip starts at tick 100 and loops over ticks 100 to 180. Its first
// pass is 80 ticks long and starts at the clip start.
TEST_F (ClipRendererTest, RenderLoopingEventsStartsAtTheClipStart)
{
  midi_clip->setTrackBounds (false);
  midi_clip->loopEndPosition ()->setTicks (180);
  midi_clip->loopStartPosition ()->setTicks (100);
  midi_clip->clipStartPosition ()->setTicks (100);
  // Before the clip start.
  add_midi_note (60, 90, 40, 20);
  add_midi_note (61, 90, 120, 20);
  // Ends beyond the loop end.
  add_midi_note (62, 90, 175, 20);

  const auto rendered =
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (rendered.has_value ());
  const auto &looping = **rendered;
  EXPECT_DOUBLE_EQ (looping.intro_length.asDouble (), 80.0);
  EXPECT_DOUBLE_EQ (looping.loop_length.asDouble (), 80.0);
  EXPECT_EQ (
    get_note_ons (looping.intro_events),
    (std::vector<std::pair<double, int>>{
      { 20.0, 61 },
      { 75.0, 62 }
  }));
  EXPECT_EQ (
    get_note_ons (looping.loop_events),
    (std::vector<std::pair<double, int>>{
      { 20.0, 61 },
      { 75.0, 62 }
  }));
  ASSERT_EQ (looping.loop_events.size (), 5u);
  EXPECT_FALSE (utils::midi::midi_is_note_on (looping.loop_events[0].data ()));
  EXPECT_FALSE (utils::midi::midi_is_note_on (looping.loop_events[1].data ()));
}

// The first loop pass of a clip in source mode lasts as long as its content
// takes on the timeline.
TEST_F (ClipRendererTest, RenderLoopingEventsMeasuresTheFirstLoopPass)
{
  tempo_map->add_tempo_event (
    units::ticks (1920), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);
  midi_clip->position ()->setTicks (0);
  midi_clip->length ()->setTicks (3840);
  midi_clip->setTrackBounds (false);
  midi_clip->loopStartPosition ()->setTicks (0);
  midi_clip->loopEndPosition ()->setTicks (1920);
  midi_clip->clipStartPosition ()->setTicks (0);
  midi_clip->contentWarp ()->configure_as_source (units::bpm (120.0));
  add_midi_note (60, 100, 480, 100);

  const auto rendered =
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Launcher);

  ASSERT_TRUE (rendered.has_value ());
  const auto &looping = **rendered;
  // The first pass is one second at 120 BPM. The loop pass is one second of
  // content at 60 BPM.
  EXPECT_DOUBLE_EQ (looping.intro_length.asDouble (), 1920.0);
  EXPECT_DOUBLE_EQ (looping.loop_length.asDouble (), 960.0);
  EXPECT_EQ (
    get_note_ons (looping.intro_events),
    (std::vector<std::pair<double, int>>{
      { 480.0, 60 }
  }));
  EXPECT_EQ (
    get_note_ons (looping.loop_events),
    (std::vector<std::pair<double, int>>{
      { 240.0, 60 }
  }));
}

// On the timeline a source-mode MIDI clip lies where the tempo map puts
// every pass of its span: one pass when the passes have different lengths.
TEST_F (ClipRendererTest, RenderMidiClipRendersTheSpanAsOnePassAcrossATempoChange)
{
  tempo_map->add_tempo_event (
    units::ticks (1920), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);
  midi_clip->position ()->setTicks (0);
  midi_clip->length ()->setTicks (3840);
  midi_clip->setTrackBounds (false);
  midi_clip->loopStartPosition ()->setTicks (0);
  midi_clip->loopEndPosition ()->setTicks (1920);
  midi_clip->clipStartPosition ()->setTicks (0);
  midi_clip->contentWarp ()->configure_as_source (units::bpm (120.0));
  add_midi_note (60, 100, 480, 100);

  const auto rendered =
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (rendered.has_value ());
  const auto &unrolled = **rendered;
  // The first pass is one second at 120 BPM: 1920 ticks. The loop pass is
  // one second of content at 60 BPM: 960 ticks.
  EXPECT_DOUBLE_EQ (unrolled.intro_length.asDouble (), 2880.0);
  EXPECT_DOUBLE_EQ (unrolled.loop_length.asDouble (), 0.0);
  EXPECT_TRUE (unrolled.loop_events.empty ());
  // The note of the loop pass lies 240 ticks after the tempo change.
  EXPECT_EQ (
    get_note_ons (unrolled.intro_events),
    (std::vector<std::pair<double, int>>{
      { 480.0,  60 },
      { 2160.0, 60 }
  }));
}

// A source-mode MIDI clip whose passes all have the same length keeps the
// first pass and one loop pass on the timeline.
TEST_F (
  ClipRendererTest,
  RenderMidiClipKeepsItsLoopPassInSourceModeWithoutATempoChange)
{
  midi_clip->position ()->setTicks (0);
  midi_clip->length ()->setTicks (3840);
  midi_clip->setTrackBounds (false);
  midi_clip->loopStartPosition ()->setTicks (0);
  midi_clip->loopEndPosition ()->setTicks (1920);
  midi_clip->clipStartPosition ()->setTicks (0);
  midi_clip->contentWarp ()->configure_as_source (units::bpm (120.0));

  const auto rendered =
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (rendered.has_value ());
  EXPECT_DOUBLE_EQ ((*rendered)->intro_length.asDouble (), 1920.0);
  EXPECT_DOUBLE_EQ ((*rendered)->loop_length.asDouble (), 1920.0);
}

// A MIDI clip whose span holds only its first pass plays its span once.
TEST_F (ClipRendererTest, RenderMidiClipWithoutALoopPassRendersOnePass)
{
  add_chord_object (dsp::MusicalNote::C, dsp::ChordType::Major, 0);

  const auto rendered =
    ClipRenderer::render_midi (*chord_clip, ClipRenderMode::Timeline);

  ASSERT_TRUE (rendered.has_value ());
  EXPECT_DOUBLE_EQ ((*rendered)->intro_length.asDouble (), 200.0);
  EXPECT_DOUBLE_EQ ((*rendered)->loop_length.asDouble (), 0.0);
  EXPECT_TRUE ((*rendered)->loop_events.empty ());
}

// A loop of less than a tick is lengthened to a tick.
TEST_F (ClipRendererTest, RenderLoopingEventsKeepsALoopOfOneTick)
{
  midi_clip->setTrackBounds (false);
  midi_clip->loopStartPosition ()->setTicks (100);
  midi_clip->loopEndPosition ()->setTicks (101);
  midi_clip->length ()->set_ticks_without_constraint (100.5);

  const auto rendered =
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Launcher);

  ASSERT_TRUE (rendered.has_value ());
  EXPECT_DOUBLE_EQ ((*rendered)->loop_length.asDouble (), 1.0);
}

// A loop that ends where it starts is refused.
TEST_F (ClipRendererTest, RenderLoopingEventsRefusesAnEmptyLoop)
{
  midi_clip->setTrackBounds (false);
  midi_clip->length ()->set_ticks_without_constraint (3840.0);
  midi_clip->loopEndPosition ()->setTicks (3840);
  midi_clip->loopStartPosition ()->set_ticks_without_constraint (3840.0);

  EXPECT_FALSE (
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Timeline)
      .has_value ());
}

// A loop that ends before it starts is refused. Both loop markers lie
// inside the 200 ticks of the clip.
TEST_F (ClipRendererTest, RenderLoopingEventsRefusesAReversedLoop)
{
  midi_clip->setTrackBounds (false);
  midi_clip->loopEndPosition ()->set_ticks_without_constraint (100.0);
  midi_clip->loopStartPosition ()->set_ticks_without_constraint (150.0);

  EXPECT_FALSE (
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Timeline)
      .has_value ());
}

// A loop end beyond the clip length ends at the clip length.
TEST_F (ClipRendererTest, RenderLoopingEventsLimitsTheLoopEndToTheClipLength)
{
  midi_clip->setTrackBounds (false);
  midi_clip->length ()->set_ticks_without_constraint (3840.0);
  midi_clip->loopEndPosition ()->setTicks (5000);
  midi_clip->loopStartPosition ()->setTicks (2000);

  const auto rendered =
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Launcher);

  ASSERT_TRUE (rendered.has_value ());
  EXPECT_DOUBLE_EQ ((*rendered)->intro_length.asDouble (), 3840.0);
  EXPECT_DOUBLE_EQ ((*rendered)->loop_length.asDouble (), 1840.0);
}

// A loop of less than a tick at the end of the clip starts one tick earlier.
TEST_F (ClipRendererTest, RenderLoopingEventsLengthensAShortLoopAtTheClipEnd)
{
  midi_clip->setTrackBounds (false);
  midi_clip->length ()->set_ticks_without_constraint (3840.0);
  midi_clip->loopEndPosition ()->setTicks (3840);
  midi_clip->loopStartPosition ()->setTicks (3839.5);

  const auto rendered =
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Launcher);

  ASSERT_TRUE (rendered.has_value ());
  EXPECT_DOUBLE_EQ ((*rendered)->intro_length.asDouble (), 3840.0);
  EXPECT_DOUBLE_EQ ((*rendered)->loop_length.asDouble (), 1.0);
}

// The loop end of the clip of the fixture lies beyond its length of 500
// samples. The loop ends at the clip length.
TEST_F (ClipRendererTest, RenderLoopingBufferKeepsTheLoopInsideTheClip)
{
  const auto rendered =
    ClipRenderer::render_audio (*audio_clip, ClipRenderMode::Launcher);

  ASSERT_TRUE (rendered.has_value ());
  EXPECT_EQ ((*rendered)->intro_length, units::samples (500));
  EXPECT_EQ ((*rendered)->loop_length, units::samples (250));
  EXPECT_EQ ((*rendered)->samples.getNumSamples (), 750);
  // The loop pass reads from sample 250 of the source.
  EXPECT_FLOAT_EQ (
    (*rendered)->samples.getSample (0, 520),
    get_expected_sine_values (270).first);
  EXPECT_FLOAT_EQ (
    (*rendered)->samples.getSample (1, 749),
    get_expected_sine_values (499).second);
}

// The loop pass of a partial loop repeats the content of the loop region.
TEST_F (ClipRendererTest, RenderLoopingBufferRepeatsAPartialLoop)
{
  const auto rendered =
    ClipRenderer::render_audio (*audio_clip, ClipRenderMode::Launcher);

  ASSERT_TRUE (rendered.has_value ());
  const auto &looping = **rendered;
  EXPECT_EQ (looping.intro_length, units::samples (500));
  EXPECT_EQ (looping.loop_length, units::samples (250));
  ASSERT_EQ (looping.samples.getNumSamples (), 750);
  for (const auto i : std::views::iota (0, 250))
    {
      EXPECT_FLOAT_EQ (
        looping.samples.getSample (0, 500 + i),
        looping.samples.getSample (0, 250 + i));
      EXPECT_FLOAT_EQ (
        looping.samples.getSample (1, 500 + i),
        looping.samples.getSample (1, 250 + i));
    }
}

// The loop of the clip starts beyond the end of the clip, as it does for
// the left half of a clip that was cut inside its intro. The timeline
// plays the first pass of the clip up to its end.
TEST_F (
  ClipRendererTest,
  RenderLoopingEventsOfAClipThatEndsBeforeItsLoopPlaysItsFirstPass)
{
  midi_clip->setTrackBounds (false);
  midi_clip->length ()->setTicks (3840);
  midi_clip->set_loop_range (
    dsp::ContentTick{}, dsp::ContentTick{ units::ticks (1920.0) },
    dsp::ContentTick{ units::ticks (3840.0) });
  add_midi_note (60, 100, 100, 200);
  add_midi_note (61, 100, 500, 200);
  add_midi_note (62, 100, 2500, 200);
  midi_clip->length ()->setTicks (960.0);

  EXPECT_EQ (
    timeline_note_ons_of (*midi_clip),
    (std::vector<std::pair<double, int>>{
      { 100.0, 60 },
      { 500.0, 61 }
  }));
}

// The loop of the clip starts beyond the end of the clip. The timeline
// plays the first pass of the clip up to its end.
TEST_F (
  ClipRendererTest,
  RenderAudioOfAClipThatEndsBeforeItsLoopPlaysItsFirstPass)
{
  // 2 seconds at 120 BPM: 3840 ticks and 88200 frames. The clip is a
  // quarter of that long and its loop starts at 1 second.
  auto clip = create_musical_test_clip (units::bpm (0.0), 88200);
  clip->length ()->setTicks (3840.0);
  clip->set_loop_range (
    dsp::ContentTick{}, dsp::ContentTick{ units::ticks (1920.0) },
    dsp::ContentTick{ units::ticks (3840.0) });
  clip->length ()->setTicks (960.0);

  const auto part = read_clip_playback (*clip);

  ASSERT_EQ (part.getNumSamples (), 22050);
  // The built-in fades of the clip end before these frames.
  for (const auto channel : std::views::iota (0, 2))
    {
      for (
        const auto i : std::views::iota (
          AudioClip::BUILTIN_FADE_FRAMES,
          part.getNumSamples () - AudioClip::BUILTIN_FADE_FRAMES))
        {
          // The source holds the sine without a phase offset in both
          // channels.
          const auto expected = get_expected_sine_values (i, 441.0, 0.0).first;
          ASSERT_NEAR (part.getSample (channel, i), expected, 1e-6)
            << "channel " << channel << ", frame " << i;
        }
    }
}

// The loop of the clip starts beyond the end of the clip. The launcher
// plays the first pass of the clip and then repeats the loop.
TEST_F (
  ClipRendererTest,
  RenderLoopingEventsOfAClipThatEndsBeforeItsLoopLoopsAfterItsFirstPass)
{
  midi_clip->setTrackBounds (false);
  midi_clip->length ()->setTicks (3840);
  midi_clip->set_loop_range (
    dsp::ContentTick{}, dsp::ContentTick{ units::ticks (1920.0) },
    dsp::ContentTick{ units::ticks (3840.0) });
  add_midi_note (60, 100, 100, 200);
  add_midi_note (61, 100, 500, 200);
  add_midi_note (62, 100, 2500, 200);
  midi_clip->length ()->setTicks (960.0);

  const auto rendered =
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Launcher);

  ASSERT_TRUE (rendered.has_value ());
  const auto &looping = **rendered;
  // The first pass runs to the loop end.
  EXPECT_DOUBLE_EQ (looping.intro_length.asDouble (), 3840.0);
  EXPECT_DOUBLE_EQ (looping.loop_length.asDouble (), 1920.0);
  EXPECT_EQ (
    get_note_ons (looping.intro_events),
    (std::vector<std::pair<double, int>>{
      { 100.0,  60 },
      { 500.0,  61 },
      { 2500.0, 62 }
  }));
  EXPECT_EQ (
    get_note_ons (looping.loop_events),
    (std::vector<std::pair<double, int>>{
      { 580.0, 62 }
  }));
}

// The loop of the clip starts beyond the end of the clip. The launcher
// plays the first pass of the clip and then repeats the loop.
TEST_F (
  ClipRendererTest,
  RenderLoopingBufferOfAClipThatEndsBeforeItsLoopLoopsAfterItsFirstPass)
{
  // 2 seconds at 120 BPM: 3840 ticks and 88200 frames. The clip is a
  // quarter of that long and its loop starts at 1 second.
  auto clip = create_musical_test_clip (units::bpm (0.0), 88200);
  clip->length ()->setTicks (3840.0);
  clip->set_loop_range (
    dsp::ContentTick{}, dsp::ContentTick{ units::ticks (1920.0) },
    dsp::ContentTick{ units::ticks (3840.0) });
  clip->length ()->setTicks (960.0);

  const auto rendered =
    ClipRenderer::render_audio (*clip, ClipRenderMode::Launcher);

  ASSERT_TRUE (rendered.has_value ());
  // The first pass runs to the loop end and the loop pass repeats the
  // loop.
  EXPECT_EQ ((*rendered)->intro_length, units::samples (88200));
  EXPECT_EQ ((*rendered)->loop_length, units::samples (44100));
  ASSERT_EQ ((*rendered)->samples.getNumSamples (), 132300);
  // The loop pass reads from the middle of the source, which holds the
  // sine without a phase offset in both channels.
  EXPECT_FLOAT_EQ (
    (*rendered)->samples.getSample (0, 88200 + 20),
    get_expected_sine_values (44100 + 20, 441.0, 0.0).first);
  EXPECT_FLOAT_EQ (
    (*rendered)->samples.getSample (1, 132300 - 1),
    get_expected_sine_values (88200 - 1, 441.0, 0.0).first);
}

// The loop of the clip starts at the end of the clip. The timeline plays
// the first pass of the clip and the launcher repeats the loop after it.
TEST_F (
  ClipRendererTest,
  RenderLoopingEventsOfAClipThatEndsAtItsLoopStartPlaysItsFirstPass)
{
  midi_clip->setTrackBounds (false);
  midi_clip->length ()->set_ticks_without_constraint (3840.0);
  midi_clip->loopEndPosition ()->set_ticks_without_constraint (5000.0);
  midi_clip->loopStartPosition ()->set_ticks_without_constraint (3840.0);

  const auto timeline =
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (timeline.has_value ());
  EXPECT_DOUBLE_EQ ((*timeline)->intro_length.asDouble (), 3840.0);
  EXPECT_DOUBLE_EQ ((*timeline)->loop_length.asDouble (), 0.0);

  const auto launcher =
    ClipRenderer::render_midi (*midi_clip, ClipRenderMode::Launcher);
  ASSERT_TRUE (launcher.has_value ());
  EXPECT_DOUBLE_EQ ((*launcher)->intro_length.asDouble (), 5000.0);
  EXPECT_DOUBLE_EQ ((*launcher)->loop_length.asDouble (), 1160.0);
}

// ========== Stretch source ==========

// The stretch source holds the stream of the clip from the clip start marker
// through the first pass and one loop pass, with the transform entries and
// the gain applied.
TEST_F (ClipRendererTest, MakeStretchSourceBuildsTheFirstPassAndOneLoopPass)
{
  auto clip =
    std::make_unique<AudioClip> (*tempo_map_wrapper, registry, nullptr);
  add_constant_source (*clip, 0.25f, 22050, units::bpm (120.0), 0.0);
  add_constant_source (*clip, 0.125f, 11025, units::bpm (120.0), 480.0);
  clip->position ()->setTicks (0.0);
  clip->length ()->setTicks (1920.0);
  clip->set_loop_range (
    dsp::ContentTick{}, dsp::ContentTick{ units::ticks (480.0) },
    dsp::ContentTick{ units::ticks (960.0) });
  clip->set_transform_entries (
    {
      AudioFunction::Entry{
                           .start = dsp::ContentTick{ units::ticks (0.0) },
                           .end = dsp::ContentTick{ units::ticks (1920.0) },
                           .enabled = true,
                           .kind = AudioFunction::Invert{} },
  });
  clip->setGain (0.5f);

  auto inputs =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Launcher);
  ASSERT_TRUE (inputs.has_value ());
  auto prepared = ClipRenderer::prepare_audio_render (*clip, *inputs);
  ASSERT_TRUE (prepared.has_value ());
  ASSERT_EQ (prepared->sources.size (), 2u);
  EXPECT_EQ (prepared->sources[0].stream_start, units::samples (0));
  EXPECT_EQ (prepared->sources[1].stream_start, units::samples (11025));

  const auto source =
    ClipRenderer::make_stretch_source (*clip, *inputs, *prepared);
  ASSERT_TRUE (source.has_value ());
  EXPECT_EQ (source->layout.clip_start, units::samples (0));
  EXPECT_EQ (source->layout.first_pass_length (), units::samples (22050));
  EXPECT_EQ (source->layout.loop_length (), units::samples (11025));
  EXPECT_EQ (source->bpm, units::bpm (120.0));
  EXPECT_EQ (source->samples.getNumChannels (), 2);
  EXPECT_EQ (source->samples.getNumSamples (), 33075);
  EXPECT_EQ (
    source->render_warp.source_length,
    inputs->sources.front ().warp.source_length);
  EXPECT_EQ (
    source->render_warp.output_length,
    inputs->sources.front ().warp.output_length);
  EXPECT_EQ (source->render_warp.anchors, inputs->sources.front ().warp.anchors);

  const auto check = [&] (int frame, float expected) {
    EXPECT_NEAR (source->samples.getSample (0, frame), expected, 1e-6f)
      << "frame " << frame;
    EXPECT_NEAR (source->samples.getSample (1, frame), expected, 1e-6f)
      << "frame " << frame;
  };
  check (0, -0.125f);
  check (11024, -0.125f);
  check (11025, -0.1875f);
  check (22049, -0.1875f);
  check (22050, -0.1875f);
  check (33074, -0.1875f);
}

// A render of one pass has no loop pass to repeat, so it has no stretch
// source.
TEST_F (ClipRendererTest, MakeStretchSourceIsAbsentForNonLoopingInputs)
{
  auto clip = create_musical_test_clip (units::bpm (100.0), 4410);
  auto inputs =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Timeline);
  ASSERT_TRUE (inputs.has_value ());
  ASSERT_FALSE (inputs->looping);
  auto prepared = ClipRenderer::prepare_audio_render (*clip, *inputs);
  ASSERT_TRUE (prepared.has_value ());
  EXPECT_FALSE (
    ClipRenderer::make_stretch_source (*clip, *inputs, *prepared).has_value ());
}

TEST_F (ClipRendererTest, MakeStretchSourceIsAbsentOutsideProjectMode)
{
  auto       clip = create_musical_test_clip (units::bpm (100.0), 4410);
  const auto make_source = [&] {
    auto inputs =
      ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Launcher);
    EXPECT_TRUE (inputs.has_value ());
    if (!inputs.has_value ())
      return std::optional<ClipRenderer::StretchSource>{};
    auto prepared = ClipRenderer::prepare_audio_render (*clip, *inputs);
    EXPECT_TRUE (prepared.has_value ());
    if (!prepared.has_value ())
      return std::optional<ClipRenderer::StretchSource>{};
    return ClipRenderer::make_stretch_source (*clip, *inputs, *prepared);
  };

  clip->contentWarp ()->configure_as_source (units::bpm (100.0));
  EXPECT_EQ (clip->contentWarp ()->mode (), dsp::ContentTimeWarp::Mode::Source);
  EXPECT_FALSE (make_source ().has_value ());

  clip->contentWarp ()->configure_as_warped (
    units::bpm (100.0), std::span<const dsp::ContentTimeWarp::WarpPoint>{});
  EXPECT_EQ (clip->contentWarp ()->mode (), dsp::ContentTimeWarp::Mode::Warped);
  EXPECT_FALSE (make_source ().has_value ());
}

TEST_F (ClipRendererTest, MakeStretchSourceIsAbsentForRepitch)
{
  auto clip = create_musical_test_clip (units::bpm (120.0), 4410);
  clip->setStretchAlgorithm (dsp::StretchOptions::Algorithm::Repitch);

  auto inputs =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Launcher);
  ASSERT_TRUE (inputs.has_value ());
  auto prepared = ClipRenderer::prepare_audio_render (*clip, *inputs);
  ASSERT_TRUE (prepared.has_value ());
  EXPECT_FALSE (
    ClipRenderer::make_stretch_source (*clip, *inputs, *prepared).has_value ());
}

TEST_F (ClipRendererTest, MakeStretchSourceIsAbsentWhenTheSourceBpmsDiffer)
{
  auto clip =
    std::make_unique<AudioClip> (*tempo_map_wrapper, registry, nullptr);
  add_constant_source (*clip, 0.25f, 4410, units::bpm (120.0), 0.0);
  add_constant_source (*clip, 0.25f, 4410, units::bpm (100.0), 0.0);
  clip->position ()->setTicks (0.0);
  clip->length ()->setTicks (960.0);
  clip->set_loop_range (
    dsp::ContentTick{}, dsp::ContentTick{},
    dsp::ContentTick{ units::ticks (960.0) });

  auto inputs =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Launcher);
  ASSERT_TRUE (inputs.has_value ());
  auto prepared = ClipRenderer::prepare_audio_render (*clip, *inputs);
  ASSERT_TRUE (prepared.has_value ());
  EXPECT_FALSE (
    ClipRenderer::make_stretch_source (*clip, *inputs, *prepared).has_value ());
}

// A source without a source BPM has no stretch source.
TEST_F (ClipRendererTest, MakeStretchSourceIsAbsentWithoutASourceBpm)
{
  auto clip =
    std::make_unique<AudioClip> (*tempo_map_wrapper, registry, nullptr);
  add_constant_source (*clip, 0.25f, 4410, units::bpm (0.0), 0.0);
  clip->position ()->setTicks (0.0);
  clip->length ()->setTicks (960.0);
  clip->set_loop_range (
    dsp::ContentTick{}, dsp::ContentTick{},
    dsp::ContentTick{ units::ticks (960.0) });

  auto inputs =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Launcher);
  ASSERT_TRUE (inputs.has_value ());
  auto prepared = ClipRenderer::prepare_audio_render (*clip, *inputs);
  ASSERT_TRUE (prepared.has_value ());
  EXPECT_FALSE (
    ClipRenderer::make_stretch_source (*clip, *inputs, *prepared).has_value ());
}

// The stretch layout measures its passes from the start of the content, so
// the prepared stream and the player wrap at the same frames.
TEST_F (ClipRendererTest, MakeStretchSourceMeasuresItsPassesFromTheContentStart)
{
  auto clip =
    std::make_unique<AudioClip> (*tempo_map_wrapper, registry, nullptr);
  add_constant_source (*clip, 0.25f, 22050, units::bpm (120.0), 0.0);
  clip->position ()->setTicks (0.0);
  clip->length ()->setTicks (1920.0);
  clip->set_loop_range (
    dsp::ContentTick{ units::ticks (0.2) },
    dsp::ContentTick{ units::ticks (480.2) },
    dsp::ContentTick{ units::ticks (720.2) });

  auto inputs =
    ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Launcher);
  ASSERT_TRUE (inputs.has_value ());
  auto prepared = ClipRenderer::prepare_audio_render (*clip, *inputs);
  ASSERT_TRUE (prepared.has_value ());
  const auto source =
    ClipRenderer::make_stretch_source (*clip, *inputs, *prepared);
  ASSERT_TRUE (source.has_value ());
  EXPECT_EQ (source->layout.clip_start, units::samples (5));
  EXPECT_EQ (source->layout.first_pass_length (), units::samples (16537));
  EXPECT_EQ (source->layout.loop_length (), units::samples (5512));
  EXPECT_EQ (source->samples.getNumSamples (), 22049);
}

} // namespace zrythm::structure::arrangement
