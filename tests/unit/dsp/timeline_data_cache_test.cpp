// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>
#include <vector>

#include "dsp/curve.h"
#include "dsp/midi_event.h"
#include "dsp/rendered_clip.h"
#include "dsp/rendered_clip_reader.h"
#include "dsp/tick_types.h"
#include "dsp/timeline_data_cache.h"
#include "utils/qt.h"

#include <QSignalSpy>

#include "helpers/scoped_qcoreapplication.h"

#include <gtest/gtest.h>

using namespace zrythm::test_helpers;

namespace zrythm::dsp
{

class MidiTimelineDataCacheTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    app_ = std::make_unique<ScopedQCoreApplication> ();
    cache = utils::make_qobject_unique<dsp::MidiTimelineDataCache> ();
  }

  static std::shared_ptr<dsp::RenderedMidiClip> make_clip ()
  {
    auto clip = std::make_shared<dsp::RenderedMidiClip> ();
    clip->intro_length = dsp::TimelineTick{ units::ticks (4.0) };
    clip->loop_length = dsp::TimelineTick{ units::ticks (4.0) };
    return clip;
  }

  utils::QObjectUniquePtr<dsp::MidiTimelineDataCache> cache;

private:
  std::unique_ptr<ScopedQCoreApplication> app_;
};

TEST_F (MidiTimelineDataCacheTest, InitialState)
{
  EXPECT_TRUE (cache->midi_clips ().empty ());
  EXPECT_FALSE (cache->has_content ());
}

TEST_F (MidiTimelineDataCacheTest, ClearMethod)
{
  cache->add_midi_clip (
    { units::samples (0), units::samples (100) }, TimelineTick{}, make_clip (),
    {});
  cache->finalize_changes ();

  EXPECT_FALSE (cache->midi_clips ().empty ());
  EXPECT_TRUE (cache->has_content ());

  cache->clear ();

  EXPECT_TRUE (cache->midi_clips ().empty ());
  EXPECT_FALSE (cache->has_content ());
}

TEST_F (MidiTimelineDataCacheTest, AddClipAndFinalize)
{
  auto                                    clip = make_clip ();
  const std::vector<SampleBasedMidiEvent> end_events{
    midi_event::make_note_off_with_default_velocity (0, 60, units::samples (100)),
  };

  cache->add_midi_clip (
    { units::samples (0), units::samples (100) },
    TimelineTick{ units::ticks (10.0) }, clip, end_events);
  cache->finalize_changes ();

  ASSERT_EQ (cache->midi_clips ().size (), 1);
  const auto &entry = cache->midi_clips ()[0];
  EXPECT_EQ (entry.start_sample, units::samples (0));
  EXPECT_EQ (entry.end_sample, units::samples (100));
  EXPECT_EQ (entry.start_tick, TimelineTick{ units::ticks (10.0) });
  EXPECT_EQ (entry.clip.get (), clip.get ());
  ASSERT_EQ (entry.end_events.size (), 1);
  EXPECT_EQ (entry.end_events[0].time_, units::samples (100));
  EXPECT_TRUE (cache->has_content ());
}

TEST_F (MidiTimelineDataCacheTest, RemoveSequencesMatchingInterval_NoOverlap)
{
  cache->add_midi_clip (
    { units::samples (0), units::samples (50) }, TimelineTick{}, make_clip (),
    {});
  cache->add_midi_clip (
    { units::samples (150), units::samples (200) }, TimelineTick{},
    make_clip (), {});
  cache->finalize_changes ();

  EXPECT_EQ (cache->midi_clips ().size (), 2);

  // Remove clips overlapping with [60, 140] - should remove nothing.
  cache->remove_sequences_matching_interval (
    { units::samples (60), units::samples (140) });
  cache->finalize_changes ();

  EXPECT_EQ (cache->midi_clips ().size (), 2);
}

TEST_F (MidiTimelineDataCacheTest, RemoveSequencesMatchingInterval_PartialOverlap)
{
  cache->add_midi_clip (
    { units::samples (0), units::samples (100) }, TimelineTick{}, make_clip (),
    {});
  cache->add_midi_clip (
    { units::samples (80), units::samples (180) }, TimelineTick{}, make_clip (),
    {});
  cache->add_midi_clip (
    { units::samples (150), units::samples (250) }, TimelineTick{},
    make_clip (), {});
  cache->add_midi_clip (
    { units::samples (200), units::samples (300) }, TimelineTick{},
    make_clip (), {});
  cache->finalize_changes ();

  EXPECT_EQ (cache->midi_clips ().size (), 4);

  // Remove clips overlapping with [90, 160].
  cache->remove_sequences_matching_interval (
    { units::samples (90), units::samples (160) });
  cache->finalize_changes ();

  // Only the clip at [200, 300) does not overlap.
  const auto clips = cache->midi_clips ();
  ASSERT_EQ (clips.size (), 1);
  EXPECT_EQ (clips[0].start_sample, units::samples (200));
}

TEST_F (MidiTimelineDataCacheTest, RemoveSequencesMatchingInterval_FullyContained)
{
  cache->add_midi_clip (
    { units::samples (0), units::samples (50) }, TimelineTick{}, make_clip (),
    {});
  cache->add_midi_clip (
    { units::samples (60), units::samples (90) }, TimelineTick{}, make_clip (),
    {});
  cache->add_midi_clip (
    { units::samples (100), units::samples (150) }, TimelineTick{},
    make_clip (), {});
  cache->finalize_changes ();

  EXPECT_EQ (cache->midi_clips ().size (), 3);

  // Remove clips overlapping with [60, 99]: the clip at [60, 90) is removed.
  cache->remove_sequences_matching_interval (
    { units::samples (60), units::samples (99) });
  cache->finalize_changes ();

  const auto clips = cache->midi_clips ();
  ASSERT_EQ (clips.size (), 2);
  EXPECT_EQ (clips[0].start_sample, units::samples (0));
  EXPECT_EQ (clips[1].start_sample, units::samples (100));
}

// Regression test for gitlab #5240: adjacent intervals (end == start) must not
// be considered overlapping during removal.
TEST_F (
  MidiTimelineDataCacheTest,
  RemoveSequencesMatchingInterval_AdjacentNotOverlapping)
{
  cache->add_midi_clip (
    { units::samples (0), units::samples (100) }, TimelineTick{}, make_clip (),
    {});
  cache->add_midi_clip (
    { units::samples (100), units::samples (200) }, TimelineTick{},
    make_clip (), {});
  cache->finalize_changes ();

  EXPECT_EQ (cache->midi_clips ().size (), 2);

  // The clip at [0, 100) is adjacent to [100, 200), not overlapping.
  cache->remove_sequences_matching_interval (
    { units::samples (100), units::samples (200) });
  cache->finalize_changes ();

  const auto clips = cache->midi_clips ();
  ASSERT_EQ (clips.size (), 1);
  EXPECT_EQ (clips[0].start_sample, units::samples (0));
}

// Reverse direction: [0, 100) removal must not evict [100, 200)
TEST_F (
  MidiTimelineDataCacheTest,
  RemoveSequencesMatchingInterval_AdjacentReverse)
{
  cache->add_midi_clip (
    { units::samples (0), units::samples (100) }, TimelineTick{}, make_clip (),
    {});
  cache->add_midi_clip (
    { units::samples (100), units::samples (200) }, TimelineTick{},
    make_clip (), {});
  cache->finalize_changes ();

  EXPECT_EQ (cache->midi_clips ().size (), 2);

  cache->remove_sequences_matching_interval (
    { units::samples (0), units::samples (100) });
  cache->finalize_changes ();

  const auto clips = cache->midi_clips ();
  ASSERT_EQ (clips.size (), 1);
  EXPECT_EQ (clips[0].start_sample, units::samples (100));
}

TEST_F (MidiTimelineDataCacheTest, MultipleAddRemoveOperations)
{
  cache->add_midi_clip (
    { units::samples (0), units::samples (100) }, TimelineTick{}, make_clip (),
    {});
  cache->add_midi_clip (
    { units::samples (50), units::samples (150) }, TimelineTick{}, make_clip (),
    {});
  cache->add_midi_clip (
    { units::samples (100), units::samples (200) }, TimelineTick{},
    make_clip (), {});
  cache->finalize_changes ();

  EXPECT_EQ (cache->midi_clips ().size (), 3);

  // All clips overlap [50, 149].
  cache->remove_sequences_matching_interval (
    { units::samples (50), units::samples (149) });
  cache->finalize_changes ();

  EXPECT_TRUE (cache->midi_clips ().empty ());
}

TEST_F (MidiTimelineDataCacheTest, EndEventsOutsideIntervalThrow)
{
  const std::vector<SampleBasedMidiEvent> end_events{
    midi_event::make_note_off_with_default_velocity (0, 60, units::samples (150)),
  };

  EXPECT_THROW (
    cache->add_midi_clip (
      { units::samples (0), units::samples (100) }, TimelineTick{},
      make_clip (), end_events),
    std::invalid_argument);
}

TEST_F (MidiTimelineDataCacheTest, ReversedIntervalThrows)
{
  EXPECT_THROW (
    cache->add_midi_clip (
      { units::samples (100), units::samples (0) }, TimelineTick{},
      make_clip (), {}),
    std::invalid_argument);
}

TEST_F (MidiTimelineDataCacheTest, FinalizeSortsClipsByStart)
{
  cache->add_midi_clip (
    { units::samples (300), units::samples (400) }, TimelineTick{},
    make_clip (), {});
  cache->add_midi_clip (
    { units::samples (0), units::samples (100) }, TimelineTick{}, make_clip (),
    {});
  cache->add_midi_clip (
    { units::samples (100), units::samples (200) }, TimelineTick{},
    make_clip (), {});
  cache->finalize_changes ();

  const auto clips = cache->midi_clips ();
  ASSERT_EQ (clips.size (), 3);
  EXPECT_EQ (clips[0].start_sample, units::samples (0));
  EXPECT_EQ (clips[1].start_sample, units::samples (100));
  EXPECT_EQ (clips[2].start_sample, units::samples (300));
}

TEST_F (MidiTimelineDataCacheTest, CachedRangesSignalOnFinalize)
{
  QSignalSpy spy (cache.get (), &TimelineDataCache::cachedRangesChanged);

  cache->add_midi_clip (
    { units::samples (0), units::samples (50) }, TimelineTick{}, make_clip (),
    {});
  cache->add_midi_clip (
    { units::samples (100), units::samples (200) }, TimelineTick{},
    make_clip (), {});
  cache->finalize_changes ();

  ASSERT_EQ (spy.count (), 1);
  auto ranges =
    spy.at (0).at (0).value<std::vector<TimelineDataCache::IntervalType>> ();
  ASSERT_EQ (ranges.size (), 2);
  EXPECT_EQ (ranges[0].first, units::samples (0));
  EXPECT_EQ (ranges[0].second, units::samples (50));
  EXPECT_EQ (ranges[1].first, units::samples (100));
  EXPECT_EQ (ranges[1].second, units::samples (200));
}

TEST_F (MidiTimelineDataCacheTest, CachedRangesEmptyWhenNoContent)
{
  QSignalSpy spy (cache.get (), &TimelineDataCache::cachedRangesChanged);

  cache->finalize_changes ();

  ASSERT_EQ (spy.count (), 1);
  auto ranges =
    spy.at (0).at (0).value<std::vector<TimelineDataCache::IntervalType>> ();
  EXPECT_TRUE (ranges.empty ());
}

TEST_F (MidiTimelineDataCacheTest, CachedRangesClearedOnClear)
{
  cache->add_midi_clip (
    { units::samples (0), units::samples (100) }, TimelineTick{}, make_clip (),
    {});
  cache->finalize_changes ();

  QSignalSpy spy (cache.get (), &TimelineDataCache::cachedRangesChanged);
  cache->clear ();

  ASSERT_EQ (spy.count (), 1);
  auto ranges =
    spy.at (0).at (0).value<std::vector<TimelineDataCache::IntervalType>> ();
  EXPECT_TRUE (ranges.empty ());
}

TEST_F (MidiTimelineDataCacheTest, EmptyCacheOperations)
{
  // Operations on empty cache should not crash.
  cache->clear ();
  cache->remove_sequences_matching_interval (
    { units::samples (0), units::samples (100) });
  cache->finalize_changes ();

  EXPECT_TRUE (cache->midi_clips ().empty ());
  EXPECT_FALSE (cache->has_content ());
}

TEST_F (MidiTimelineDataCacheTest, ConstCorrectness)
{
  cache->add_midi_clip (
    { units::samples (0), units::samples (100) }, TimelineTick{}, make_clip (),
    {});
  cache->finalize_changes ();

  const auto clips = cache->midi_clips ();
  EXPECT_EQ (clips.size (), 1);
  static_assert (
    std::is_same_v<
      decltype (cache->midi_clips ()),
      std::span<const MidiTimelineDataCache::MidiClipEntry>>);
}

// ========== Audio-Specific Tests ==========

class AudioTimelineDataCacheTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    app_ = std::make_unique<ScopedQCoreApplication> ();
    cache = utils::make_qobject_unique<dsp::AudioTimelineDataCache> ();

    // Create a simple audio buffer for testing
    audio_buffer.setSize (2, 256); // stereo, 256 samples
    audio_buffer.clear ();

    // Fill with a simple cosine wave pattern
    for (int channel = 0; channel < 2; ++channel)
      {
        auto * channel_data = audio_buffer.getWritePointer (channel);
        for (int sample = 0; sample < 256; ++sample)
          {
            channel_data[sample] =
              0.5f
              * std::cos (
                2.0f * std::numbers::pi_v<float>
                * static_cast<float> (sample) / 256.0f);
          }
      }
  }

  static std::shared_ptr<dsp::RenderedAudioClip>
  make_rendered_clip (juce::AudioSampleBuffer buffer)
  {
    auto clip = std::make_shared<dsp::RenderedAudioClip> ();
    clip->samples = std::move (buffer);
    clip->intro_length =
      units::samples (static_cast<int64_t> (clip->samples.getNumSamples ()));
    return clip;
  }

  utils::QObjectUniquePtr<dsp::AudioTimelineDataCache> cache;
  juce::AudioSampleBuffer                              audio_buffer;

private:
  std::unique_ptr<ScopedQCoreApplication> app_;
};

TEST_F (AudioTimelineDataCacheTest, InitialState)
{
  EXPECT_FALSE (cache->has_content ());
}

TEST_F (AudioTimelineDataCacheTest, ClearMethod)
{
  cache->add_audio_clip (
    { units::samples (0), units::samples (256) },
    make_rendered_clip (audio_buffer), {});
  cache->finalize_changes ();

  EXPECT_TRUE (cache->has_content ());

  cache->clear ();

  EXPECT_FALSE (cache->has_content ());
}

TEST_F (AudioTimelineDataCacheTest, AddAudioClipAndFinalize)
{
  cache->add_audio_clip (
    { units::samples (0), units::samples (256) },
    make_rendered_clip (audio_buffer), {});
  cache->finalize_changes ();

  EXPECT_TRUE (cache->has_content ());
  const auto clips = cache->audio_clips ();
  ASSERT_EQ (clips.size (), 1);
  EXPECT_EQ (clips[0].start_sample, units::samples (0));
  EXPECT_EQ (clips[0].end_sample, units::samples (256));
  ASSERT_NE (clips[0].clip, nullptr);
  EXPECT_EQ (clips[0].clip->samples.getNumChannels (), 2);
  EXPECT_EQ (clips[0].clip->samples.getNumSamples (), 256);
  EXPECT_TRUE (clips[0].fades.empty ());
}

TEST_F (AudioTimelineDataCacheTest, StoresTheFades)
{
  const std::vector<AudioFade> fades{
    AudioFade{
              .start = units::samples (0),
              .end = units::samples (10),
              .curve = dsp::CurveOptions{},
              .start_higher = false,
              },
  };
  cache->add_audio_clip (
    { units::samples (0), units::samples (256) },
    make_rendered_clip (audio_buffer), fades);
  cache->finalize_changes ();

  const auto clips = cache->audio_clips ();
  ASSERT_EQ (clips.size (), 1);
  ASSERT_EQ (clips[0].fades.size (), 1);
  EXPECT_EQ (clips[0].fades[0].start, units::samples (0));
  EXPECT_EQ (clips[0].fades[0].end, units::samples (10));
  EXPECT_FALSE (clips[0].fades[0].start_higher);
}

TEST_F (AudioTimelineDataCacheTest, ReversedIntervalThrows)
{
  EXPECT_THROW (
    cache->add_audio_clip (
      { units::samples (200), units::samples (100) },
      make_rendered_clip (audio_buffer), {}),
    std::invalid_argument);
}

TEST_F (AudioTimelineDataCacheTest, AddMultipleAudioClips)
{
  juce::AudioSampleBuffer buffer1 (2, 128);
  juce::AudioSampleBuffer buffer2 (2, 256);

  buffer1.clear ();
  buffer2.clear ();

  buffer1.getWritePointer (0)[0] = 1.0f; // Mark buffer1
  buffer2.getWritePointer (0)[0] = 2.0f; // Mark buffer2

  cache->add_audio_clip (
    { units::samples (0), units::samples (128) }, make_rendered_clip (buffer1),
    {});
  cache->add_audio_clip (
    { units::samples (256), units::samples (512) },
    make_rendered_clip (buffer2), {});
  cache->finalize_changes ();

  const auto clips = cache->audio_clips ();
  ASSERT_EQ (clips.size (), 2);
  EXPECT_EQ (clips[0].start_sample, units::samples (0));
  EXPECT_EQ (clips[1].start_sample, units::samples (256));

  EXPECT_FLOAT_EQ (clips[0].clip->samples.getReadPointer (0)[0], 1.0f);
  EXPECT_FLOAT_EQ (clips[1].clip->samples.getReadPointer (0)[0], 2.0f);
}

TEST_F (AudioTimelineDataCacheTest, RemoveAudioClipsMatchingInterval)
{
  juce::AudioSampleBuffer buffer1 (2, 128);
  juce::AudioSampleBuffer buffer2 (2, 128);
  juce::AudioSampleBuffer buffer3 (2, 128);

  buffer1.clear ();
  buffer2.clear ();
  buffer3.clear ();

  cache->add_audio_clip (
    { units::samples (0), units::samples (128) }, make_rendered_clip (buffer1),
    {});
  cache->add_audio_clip (
    { units::samples (200), units::samples (328) },
    make_rendered_clip (buffer2), {});
  cache->add_audio_clip (
    { units::samples (400), units::samples (528) },
    make_rendered_clip (buffer3), {});
  cache->finalize_changes ();

  EXPECT_EQ (cache->audio_clips ().size (), 3);

  cache->remove_sequences_matching_interval (
    { units::samples (150), units::samples (350) });
  cache->finalize_changes ();

  const auto clips = cache->audio_clips ();
  ASSERT_EQ (clips.size (), 2);
  EXPECT_EQ (clips[0].start_sample, units::samples (0));
  EXPECT_EQ (clips[1].start_sample, units::samples (400));
}

// Regression test for gitlab #5240 (audio variant)
TEST_F (AudioTimelineDataCacheTest, RemoveAudioClipsMatchingInterval_Adjacent)
{
  juce::AudioSampleBuffer buffer1 (2, 100);
  juce::AudioSampleBuffer buffer2 (2, 100);
  buffer1.clear ();
  buffer2.clear ();

  // Adjacent clips: [0, 100) and [100, 200)
  cache->add_audio_clip (
    { units::samples (0), units::samples (100) }, make_rendered_clip (buffer1),
    {});
  cache->add_audio_clip (
    { units::samples (100), units::samples (200) },
    make_rendered_clip (buffer2), {});
  cache->finalize_changes ();

  EXPECT_EQ (cache->audio_clips ().size (), 2);

  // The clip at [0, 100) is adjacent to [100, 200), not overlapping.
  cache->remove_sequences_matching_interval (
    { units::samples (100), units::samples (200) });
  cache->finalize_changes ();

  const auto clips = cache->audio_clips ();
  ASSERT_EQ (clips.size (), 1);
  EXPECT_EQ (clips[0].start_sample, units::samples (0));
}

// Reverse direction: [0, 100) removal must not evict [100, 200)
TEST_F (
  AudioTimelineDataCacheTest,
  RemoveAudioClipsMatchingInterval_AdjacentReverse)
{
  juce::AudioSampleBuffer buffer1 (2, 100);
  juce::AudioSampleBuffer buffer2 (2, 100);
  buffer1.clear ();
  buffer2.clear ();

  cache->add_audio_clip (
    { units::samples (0), units::samples (100) }, make_rendered_clip (buffer1),
    {});
  cache->add_audio_clip (
    { units::samples (100), units::samples (200) },
    make_rendered_clip (buffer2), {});
  cache->finalize_changes ();

  EXPECT_EQ (cache->audio_clips ().size (), 2);

  cache->remove_sequences_matching_interval (
    { units::samples (0), units::samples (100) });
  cache->finalize_changes ();

  const auto clips = cache->audio_clips ();
  ASSERT_EQ (clips.size (), 1);
  EXPECT_EQ (clips[0].start_sample, units::samples (100));
}

TEST_F (AudioTimelineDataCacheTest, StoresTheRenderedClipShared)
{
  auto rendered = make_rendered_clip (audio_buffer);
  cache->add_audio_clip (
    { units::samples (0), units::samples (256) }, rendered, {});
  cache->finalize_changes ();

  const auto clips = cache->audio_clips ();
  ASSERT_EQ (clips.size (), 1);
  EXPECT_EQ (clips[0].clip.get (), rendered.get ());
  EXPECT_FLOAT_EQ (clips[0].clip->samples.getReadPointer (0)[0], 0.5f);
}

// The entry that add_audio_clip() returned plays the new render after
// replace_audio_clip(), over the same interval and with the same fades.
TEST_F (AudioTimelineDataCacheTest, ReplaceAudioClipChangesTheRenderOfTheEntry)
{
  const std::vector<AudioFade> fades{
    AudioFade{
              .start = units::samples (0),
              .end = units::samples (10),
              .curve = dsp::CurveOptions{},
              .start_higher = false,
              },
  };
  const auto earlier_render = make_rendered_clip (audio_buffer);
  const auto new_render = make_rendered_clip (audio_buffer);
  const auto earlier = cache->add_audio_clip (
    { units::samples (100), units::samples (356) }, earlier_render, fades);
  cache->finalize_changes ();

  cache->replace_audio_clip (earlier, new_render);
  cache->finalize_changes ();

  const auto clips = cache->audio_clips ();
  ASSERT_EQ (clips.size (), 1);
  EXPECT_EQ (clips[0].start_sample, units::samples (100));
  EXPECT_EQ (clips[0].end_sample, units::samples (356));
  EXPECT_EQ (clips[0].clip.get (), new_render.get ());
  ASSERT_EQ (clips[0].fades.size (), 1);
  EXPECT_EQ (clips[0].fades[0].end, units::samples (10));
}

// Entries that another call of add_audio_clip() added keep theirs.
TEST_F (AudioTimelineDataCacheTest, ReplaceAudioClipLeavesOtherEntries)
{
  const auto shared_render = make_rendered_clip (audio_buffer);
  const auto first = cache->add_audio_clip (
    { units::samples (0), units::samples (256) }, shared_render, {});
  const auto second = cache->add_audio_clip (
    { units::samples (256), units::samples (512) }, first.clip, {});
  const auto third = cache->add_audio_clip (
    { units::samples (0), units::samples (256) },
    make_rendered_clip (audio_buffer), {});
  cache->finalize_changes ();
  ASSERT_EQ (cache->audio_clips ().size (), 3);

  const auto new_render = make_rendered_clip (audio_buffer);
  cache->replace_audio_clip (first, new_render);
  cache->finalize_changes ();

  const auto count = [&] (const auto &render) {
    return std::ranges::count_if (cache->audio_clips (), [&] (const auto &entry) {
      return entry.clip.get () == render.get ();
    });
  };
  EXPECT_EQ (count (new_render), 1);
  EXPECT_EQ (count (first.clip), 1);
  EXPECT_EQ (count (third.clip), 1);
  EXPECT_EQ (cache->audio_clips ().size (), 3);
}

// Two entries over one interval that play the same render: the entry of
// the second one plays the new render, and the other keeps the earlier
// render.
TEST_F (AudioTimelineDataCacheTest, ReplaceAudioClipChangesOnlyTheEntryItWasGiven)
{
  const auto render = make_rendered_clip (audio_buffer);
  const auto first = cache->add_audio_clip (
    { units::samples (100), units::samples (356) }, render, {});
  const auto second = cache->add_audio_clip (
    { units::samples (100), units::samples (356) }, render, {});
  cache->finalize_changes ();
  const auto new_render = make_rendered_clip (audio_buffer);

  cache->replace_audio_clip (second, new_render);
  cache->finalize_changes ();

  const auto clips = cache->audio_clips ();
  ASSERT_EQ (clips.size (), 2);
  const auto plays = [&] (std::uint64_t id) {
    return std::ranges::
      find (clips, id, &dsp::AudioTimelineDataCache::AudioClipEntry::id)
        ->clip.get ();
  };
  EXPECT_EQ (plays (first.id), render.get ());
  EXPECT_EQ (plays (second.id), new_render.get ());
}

// The entries of a cache have ids of their own, also across clear().
TEST_F (AudioTimelineDataCacheTest, AudioEntriesHaveDistinctIdsAcrossClear)
{
  const auto render = make_rendered_clip (audio_buffer);
  const auto first = cache->add_audio_clip (
    { units::samples (0), units::samples (256) }, render, {});
  cache->clear ();
  const auto second = cache->add_audio_clip (
    { units::samples (0), units::samples (256) }, render, {});

  EXPECT_NE (first.id, second.id);
}

TEST_F (AudioTimelineDataCacheTest, AudioClipSorting)
{
  juce::AudioSampleBuffer buffer1 (2, 128);
  juce::AudioSampleBuffer buffer2 (2, 128);
  juce::AudioSampleBuffer buffer3 (2, 128);

  buffer1.clear ();
  buffer2.clear ();
  buffer3.clear ();

  cache->add_audio_clip (
    { units::samples (300), units::samples (428) },
    make_rendered_clip (buffer1), {});
  cache->add_audio_clip (
    { units::samples (100), units::samples (228) },
    make_rendered_clip (buffer2), {});
  cache->add_audio_clip (
    { units::samples (200), units::samples (328) },
    make_rendered_clip (buffer3), {});
  cache->finalize_changes ();

  const auto clips = cache->audio_clips ();
  ASSERT_EQ (clips.size (), 3);
  EXPECT_EQ (clips[0].start_sample, units::samples (100));
  EXPECT_EQ (clips[1].start_sample, units::samples (200));
  EXPECT_EQ (clips[2].start_sample, units::samples (300));
}

TEST_F (AudioTimelineDataCacheTest, CachedRangesSignalOnFinalize)
{
  QSignalSpy spy (cache.get (), &TimelineDataCache::cachedRangesChanged);

  juce::AudioSampleBuffer buffer1 (1, 64);
  juce::AudioSampleBuffer buffer2 (1, 64);
  buffer1.clear ();
  buffer2.clear ();

  cache->add_audio_clip (
    { units::samples (100), units::samples (200) },
    make_rendered_clip (buffer1), {});
  cache->add_audio_clip (
    { units::samples (300), units::samples (400) },
    make_rendered_clip (buffer2), {});
  cache->finalize_changes ();

  ASSERT_EQ (spy.count (), 1);
  auto ranges =
    spy.at (0).at (0).value<std::vector<TimelineDataCache::IntervalType>> ();
  ASSERT_EQ (ranges.size (), 2);
  EXPECT_EQ (ranges[0].first, units::samples (100));
  EXPECT_EQ (ranges[0].second, units::samples (200));
  EXPECT_EQ (ranges[1].first, units::samples (300));
  EXPECT_EQ (ranges[1].second, units::samples (400));
}

TEST_F (AudioTimelineDataCacheTest, CachedRangesEmptyWhenNoContent)
{
  QSignalSpy spy (cache.get (), &TimelineDataCache::cachedRangesChanged);

  cache->finalize_changes ();

  ASSERT_EQ (spy.count (), 1);
  auto ranges =
    spy.at (0).at (0).value<std::vector<TimelineDataCache::IntervalType>> ();
  EXPECT_TRUE (ranges.empty ());
}

TEST_F (AudioTimelineDataCacheTest, CachedRangesClearedOnClear)
{
  juce::AudioSampleBuffer buffer (1, 64);
  buffer.clear ();

  cache->add_audio_clip (
    { units::samples (0), units::samples (64) }, make_rendered_clip (buffer),
    {});
  cache->finalize_changes ();

  QSignalSpy spy (cache.get (), &TimelineDataCache::cachedRangesChanged);
  cache->clear ();

  ASSERT_EQ (spy.count (), 1);
  auto ranges =
    spy.at (0).at (0).value<std::vector<TimelineDataCache::IntervalType>> ();
  EXPECT_TRUE (ranges.empty ());
}

TEST_F (AudioTimelineDataCacheTest, EmptyAudioOperations)
{
  // Operations on empty audio cache should not crash
  EXPECT_FALSE (cache->has_content ());
  EXPECT_EQ (cache->audio_clips ().size (), 0);

  cache->remove_sequences_matching_interval (
    { units::samples (0), units::samples (100) });
  cache->finalize_changes ();

  EXPECT_FALSE (cache->has_content ());
}

// ========== Automation-Specific Tests ==========

class AutomationTimelineDataCacheTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    app_ = std::make_unique<ScopedQCoreApplication> ();
    cache = utils::make_qobject_unique<dsp::AutomationTimelineDataCache> ();
  }

  utils::QObjectUniquePtr<dsp::AutomationTimelineDataCache> cache;

  // Build an AutomationCacheEntry with a single flat segment. The concrete
  // sample positions/values are irrelevant to the behavior under test
  // (sorting, removal, signals); add_automation_sequence() overwrites the
  // entry's start/end from the interval.
  static dsp::AutomationTimelineDataCache::AutomationCacheEntry
  make_automation_entry ()
  {
    using Seg = dsp::AutomationTimelineDataCache::CachedAutomationSegment;
    Seg seg;
    seg.start_sample = units::samples (0);
    seg.end_sample = units::samples (256);
    seg.ratio_start = 0.0f;
    seg.ratio_end = 1.0f;
    seg.point_a_value = 0.5f;
    seg.point_b_value = 0.5f;
    seg.curve_algo = dsp::CurveOptions::Algorithm::Exponent;
    seg.curve_curviness = 0.0f;

    dsp::AutomationTimelineDataCache::AutomationCacheEntry entry;
    entry.segments.push_back (std::move (seg));
    return entry;
  }

private:
  std::unique_ptr<ScopedQCoreApplication> app_;
};

TEST_F (AutomationTimelineDataCacheTest, InitialState)
{
  EXPECT_FALSE (cache->has_content ());
}

TEST_F (AutomationTimelineDataCacheTest, ClearMethod)
{
  // Add an automation sequence first
  cache->add_automation_sequence (
    { units::samples (0), units::samples (256) }, make_automation_entry ());
  cache->finalize_changes ();

  // Verify sequences were added
  EXPECT_TRUE (cache->has_content ());

  // Clear the cache
  cache->clear ();

  // Verify cache is empty
  EXPECT_FALSE (cache->has_content ());
}

TEST_F (AutomationTimelineDataCacheTest, AddAutomationSequenceAndFinalize)
{
  // Add automation sequence and finalize
  cache->add_automation_sequence (
    { units::samples (0), units::samples (256) }, make_automation_entry ());
  cache->finalize_changes ();

  // Should have one automation sequence
  EXPECT_TRUE (cache->has_content ());
  EXPECT_EQ (cache->automation_sequences ().size (), 1);

  // Verify the automation sequence properties
  const auto &sequences = cache->automation_sequences ();
  EXPECT_EQ (sequences[0].start_sample, units::samples (0));
  EXPECT_EQ (sequences[0].end_sample, units::samples (256));
  EXPECT_EQ (sequences[0].segments.size (), 1);
}

TEST_F (AutomationTimelineDataCacheTest, ReversedIntervalThrows)
{
  EXPECT_THROW (
    cache->add_automation_sequence (
      { units::samples (200), units::samples (100) }, make_automation_entry ()),
    std::invalid_argument);
}

TEST_F (AutomationTimelineDataCacheTest, AddMultipleAutomationSequences)
{
  // Add sequences at different positions
  cache->add_automation_sequence (
    { units::samples (0), units::samples (128) }, make_automation_entry ());
  cache->add_automation_sequence (
    { units::samples (256), units::samples (384) }, make_automation_entry ());
  cache->finalize_changes ();

  // Should have two sequences sorted by start position
  const auto &sequences = cache->automation_sequences ();
  EXPECT_EQ (sequences.size (), 2);
  EXPECT_EQ (sequences[0].start_sample, units::samples (0));
  EXPECT_EQ (sequences[1].start_sample, units::samples (256));
}

TEST_F (
  AutomationTimelineDataCacheTest,
  RemoveAutomationSequencesMatchingInterval)
{
  // Add sequences at different positions
  cache->add_automation_sequence (
    { units::samples (0), units::samples (128) },
    make_automation_entry ()); // Before removal interval
  cache->add_automation_sequence (
    { units::samples (200), units::samples (328) },
    make_automation_entry ()); // Inside removal interval
  cache->add_automation_sequence (
    { units::samples (400), units::samples (528) },
    make_automation_entry ()); // After removal interval
  cache->finalize_changes ();

  EXPECT_EQ (cache->automation_sequences ().size (), 3);

  // Remove sequences overlapping with [150, 350]
  cache->remove_sequences_matching_interval (
    { units::samples (150), units::samples (350) });
  cache->finalize_changes ();

  // Should have 2 sequences remaining (before and after)
  const auto &sequences = cache->automation_sequences ();
  EXPECT_EQ (sequences.size (), 2);
  EXPECT_EQ (sequences[0].start_sample, units::samples (0));
  EXPECT_EQ (sequences[1].start_sample, units::samples (400));
}

// Regression test for gitlab #5240 (automation variant)
TEST_F (
  AutomationTimelineDataCacheTest,
  RemoveAutomationSequencesMatchingInterval_Adjacent)
{
  // Adjacent sequences: [0, 100) and [100, 200)
  cache->add_automation_sequence (
    { units::samples (0), units::samples (100) }, make_automation_entry ());
  cache->add_automation_sequence (
    { units::samples (100), units::samples (200) }, make_automation_entry ());
  cache->finalize_changes ();

  EXPECT_EQ (cache->automation_sequences ().size (), 2);

  // Remove overlapping with [100, 200) — first entry at [0, 100) is adjacent,
  // not overlapping
  cache->remove_sequences_matching_interval (
    { units::samples (100), units::samples (200) });
  cache->finalize_changes ();

  // First sequence at [0, 100) should remain
  const auto &sequences = cache->automation_sequences ();
  EXPECT_EQ (sequences.size (), 1);
  EXPECT_EQ (sequences[0].start_sample, units::samples (0));
}

// Reverse direction: [0, 100) removal must not evict [100, 200)
TEST_F (
  AutomationTimelineDataCacheTest,
  RemoveAutomationSequencesMatchingInterval_AdjacentReverse)
{
  cache->add_automation_sequence (
    { units::samples (0), units::samples (100) }, make_automation_entry ());
  cache->add_automation_sequence (
    { units::samples (100), units::samples (200) }, make_automation_entry ());
  cache->finalize_changes ();

  EXPECT_EQ (cache->automation_sequences ().size (), 2);

  // Remove overlapping with [0, 100) — second entry at [100, 200) is adjacent,
  // not overlapping
  cache->remove_sequences_matching_interval (
    { units::samples (0), units::samples (100) });
  cache->finalize_changes ();

  // Second sequence at [100, 200) should remain
  const auto &sequences = cache->automation_sequences ();
  EXPECT_EQ (sequences.size (), 1);
  EXPECT_EQ (sequences[0].start_sample, units::samples (100));
}

TEST_F (AutomationTimelineDataCacheTest, AutomationSequenceSorting)
{
  // Add sequences in non-sequential order
  cache->add_automation_sequence (
    { units::samples (300), units::samples (428) },
    make_automation_entry ()); // Last
  cache->add_automation_sequence (
    { units::samples (100), units::samples (228) },
    make_automation_entry ()); // First
  cache->add_automation_sequence (
    { units::samples (200), units::samples (328) },
    make_automation_entry ()); // Middle
  cache->finalize_changes ();

  // Verify sequences are sorted by start position
  const auto &sequences = cache->automation_sequences ();
  EXPECT_EQ (sequences.size (), 3);
  EXPECT_EQ (sequences[0].start_sample, units::samples (100));
  EXPECT_EQ (sequences[1].start_sample, units::samples (200));
  EXPECT_EQ (sequences[2].start_sample, units::samples (300));
}

TEST_F (AutomationTimelineDataCacheTest, CachedRangesSignalOnFinalize)
{
  QSignalSpy spy (cache.get (), &TimelineDataCache::cachedRangesChanged);

  cache->add_automation_sequence (
    { units::samples (100), units::samples (200) }, make_automation_entry ());
  cache->add_automation_sequence (
    { units::samples (300), units::samples (400) }, make_automation_entry ());
  cache->finalize_changes ();

  ASSERT_EQ (spy.count (), 1);
  auto ranges =
    spy.at (0).at (0).value<std::vector<TimelineDataCache::IntervalType>> ();
  ASSERT_EQ (ranges.size (), 2);
  EXPECT_EQ (ranges[0].first, units::samples (100));
  EXPECT_EQ (ranges[0].second, units::samples (200));
  EXPECT_EQ (ranges[1].first, units::samples (300));
  EXPECT_EQ (ranges[1].second, units::samples (400));
}

TEST_F (AutomationTimelineDataCacheTest, CachedRangesEmptyWhenNoContent)
{
  QSignalSpy spy (cache.get (), &TimelineDataCache::cachedRangesChanged);

  cache->finalize_changes ();

  ASSERT_EQ (spy.count (), 1);
  auto ranges =
    spy.at (0).at (0).value<std::vector<TimelineDataCache::IntervalType>> ();
  EXPECT_TRUE (ranges.empty ());
}

TEST_F (AutomationTimelineDataCacheTest, CachedRangesClearedOnClear)
{
  cache->add_automation_sequence (
    { units::samples (0), units::samples (256) }, make_automation_entry ());
  cache->finalize_changes ();

  QSignalSpy spy (cache.get (), &TimelineDataCache::cachedRangesChanged);
  cache->clear ();

  ASSERT_EQ (spy.count (), 1);
  auto ranges =
    spy.at (0).at (0).value<std::vector<TimelineDataCache::IntervalType>> ();
  EXPECT_TRUE (ranges.empty ());
}

TEST_F (AutomationTimelineDataCacheTest, EmptyAutomationOperations)
{
  // Operations on empty automation cache should not crash
  EXPECT_FALSE (cache->has_content ());
  EXPECT_EQ (cache->automation_sequences ().size (), 0);

  cache->remove_sequences_matching_interval (
    { units::samples (0), units::samples (100) });
  cache->finalize_changes ();

  EXPECT_FALSE (cache->has_content ());
}

} // namespace zrythm::dsp
