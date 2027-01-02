// SPDX-FileCopyrightText: © 2025-2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <latch>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <thread>
#include <utility>
#include <vector>

#include "dsp/content_time_warp.h"
#include "dsp/midi_event.h"
#include "dsp/realtime_stretch_engine.h"
#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/timebase.h"
#include "dsp/timestretch_engine.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/midi_clip.h"
#include "structure/arrangement/midi_note.h"
#include "structure/tracks/clip_playback_data_provider.h"
#include "utils/app_settings.h"
#include "utils/midi.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/types.h"
#include "utils/units.h"

#include "helpers/in_memory_settings_backend.h"

#include "unit/dsp/fake_realtime_stretch_engine.h"
#include <au/math.hh>
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace zrythm::structure::tracks
{

using PlayState = dsp::ITransport::PlayState;
using testing::ElementsAre;

// At 120 BPM and 44.1 kHz: one bar of 4/4 is 88200 samples (3840 ticks), one
// beat is 22050 samples (960 ticks), one tick is 22.96875 samples.
class ClipPlaybackDataProviderTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    tempo_map_ = std::make_unique<dsp::TempoMap> (units::sample_rate (44100));
    tempo_map_wrapper_ = std::make_unique<dsp::TempoMapWrapper> (*tempo_map_);
    registry_ = std::make_unique<utils::ObjectRegistry> ();
    app_settings_ = std::make_unique<utils::AppSettings> (
      std::make_unique<test_helpers::InMemorySettingsBackend> (),
      utils::UserDirectories{});
    use_midi_provider ();
  }

  void TearDown () override
  {
    clip_refs_.clear ();
    provider_.reset ();
    fake_engines_.clear ();
    fake_engine_options_.clear ();
    tempo_map_wrapper_.reset ();
    tempo_map_.reset ();
    registry_.reset ();
    app_settings_.reset ();
  }

  static constexpr PlayState kRolling = PlayState::Rolling;
  static constexpr PlayState kPaused = PlayState::Paused;
  static constexpr int64_t   kBar = 88200;
  static constexpr int64_t   kBeat = 22050;
  static constexpr uint32_t  kBlock = 256;
  // 2 milliseconds at 44.1 kHz.
  static constexpr int64_t kFade = 88;
  // The ramp of a fade of kFade samples has kFade - 1 steps. These are the
  // gains halfway through the ramp of a clip that plays at half gain.
  static constexpr float kHalfGainMidFadeOut = 0.5f * 43.f / 87.f;
  static constexpr float kHalfGainMidFadeIn = 0.5f * 44.f / 87.f;
  // The block that contains the beat at 22050 starts at 21860 when the
  // blocks start at 100.
  static constexpr int64_t kBeatBlockStart = 21860;
  static constexpr int64_t kBeatInBlock = kBeat - kBeatBlockStart;
  /** Upper bound for the launches that fill the request table. */
  static constexpr size_t kLaunchLimit = 256;

  struct Note
  {
    int    pitch{};
    double position{};
    double length = 480.0;
  };

  struct NoteOn
  {
    uint32_t time;
    int      pitch;
    bool     operator== (const NoteOn &) const = default;
  };

  struct Stereo
  {
    std::vector<float> left;
    std::vector<float> right;
  };

  void use_midi_provider ()
  {
    provider_ = std::make_unique<ClipPlaybackDataProvider> (dsp::PortType::Midi);
  }

  void use_audio_provider ()
  {
    provider_.reset ();
    fake_engines_.clear ();
    fake_engine_options_.clear ();
    provider_ =
      std::make_unique<ClipPlaybackDataProvider> (dsp::PortType::Audio);
    provider_->set_max_block_length (units::samples (kBlock));
    provider_->set_stretch_engine_factory (
      [this] (
        const dsp::StretchOptions &options, units::sample_rate_t,
        std::size_t channels, std::size_t max_frames) {
        auto engine = std::make_unique<dsp::FakeRealtimeStretchEngine> (
          channels, max_frames, fake_lead);
        fake_engines_.push_back (engine.get ());
        fake_engine_options_.push_back (options);
        return engine;
      });
  }

  /** Replaces the tempo map, the registry and the provider of the test, and
   * resets the block position and the fake engines. */
  void reset_project ()
  {
    clip_refs_.clear ();
    provider_.reset ();
    fake_engines_.clear ();
    fake_engine_options_.clear ();
    tempo_map_wrapper_.reset ();
    tempo_map_.reset ();
    registry_.reset ();
    tempo_map_ = std::make_unique<dsp::TempoMap> (units::sample_rate (44100));
    tempo_map_wrapper_ = std::make_unique<dsp::TempoMapWrapper> (*tempo_map_);
    registry_ = std::make_unique<utils::ObjectRegistry> ();
    position_ = 0;
    fake_lead = 0;
  }

  /**
   * @brief Returns the stream position of the live tempo grid at @p at for
   * a clip at the timeline start with a source at @p source_bpm.
   */
  int64_t live_stream_position (int64_t at, double source_bpm) const
  {
    const auto tick = tempo_map_->samples_to_tick (
      static_cast<units::precise_sample_t> (units::samples (at)));
    return au::round_as<int64_t> (
             units::samples,
             tick.asQuantity () / units::bpm (source_bpm)
               * tempo_map_->get_sample_rate ())
      .in<int64_t> (units::samples);
  }

  /** Returns the sample of the ramp clip at the stream position @p stream. */
  static float ramp_sample (int64_t stream)
  {
    const auto in_clip = stream % kBeat;
    return static_cast<float> (
      static_cast<double> (in_clip) / static_cast<double> (kBeat));
  }

  /**
   * @brief Returns whether @p value is the ramp sample at @p stream within
   * one stream frame.
   */
  static bool ramp_within_one_frame (float value, int64_t stream)
  {
    return std::ranges::any_of (
      std::views::iota (-1, 2), [value, stream] (int delta) {
        return std::abs (value - ramp_sample (stream + delta)) < 1e-6f;
      });
  }

  // Returns the rounded sample position of @p ticks.
  int64_t to_samples (double ticks)
  {
    return tempo_map_
      ->tick_to_samples_rounded (dsp::TimelineTick{ units::ticks (ticks) })
      .in (units::samples);
  }

  /**
   * @brief Creates a clip at the timeline start whose loop covers the whole
   * clip, or the range from @p loop_start_ticks to @p loop_end_ticks.
   */
  arrangement::MidiClip * create_midi_clip (
    double                      length_ticks,
    std::initializer_list<Note> notes = {},
    double                      loop_start_ticks = 0.0,
    double                      loop_end_ticks = -1.0)
  {
    auto clip_ref = utils::create_object<arrangement::MidiClip> (
      *registry_, *tempo_map_wrapper_, *registry_);
    auto * clip = clip_ref.get_object_as<arrangement::MidiClip> ();
    clip->position ()->setTicks (0.0);
    clip->length ()->setTicks (length_ticks);

    for (const auto &note : notes)
      {
        auto note_ref = utils::create_object<arrangement::MidiNote> (
          *registry_, *tempo_map_wrapper_);
        auto * midi_note = note_ref.get_object_as<arrangement::MidiNote> ();
        midi_note->setPitch (note.pitch);
        midi_note->setVelocity (100);
        midi_note->position ()->setTicks (note.position);
        midi_note->length ()->setTicks (note.length);
        clip->ArrangerObjectOwner<arrangement::MidiNote>::add_object (note_ref);
      }

    if (loop_end_ticks >= 0.0)
      {
        clip->setTrackBounds (false);
        clip->loopEndPosition ()->setTicks (loop_end_ticks);
        clip->loopStartPosition ()->setTicks (loop_start_ticks);
      }

    clip_refs_.push_back (std::move (clip_ref));
    return clip;
  }

  /**
   * @brief Creates a clip at the timeline start whose source has @p
   * source_samples samples that @p fill writes. Its loop covers the whole
   * clip.
   *
   * @p fill receives the index of a sample and writes its left and its right
   * channel.
   */
  template <typename Fill>
  arrangement::AudioClip *
  create_audio_clip_with (int64_t source_samples, Fill fill)
  {
    auto sample_buffer = std::make_unique<utils::audio::AudioBuffer> (
      2, static_cast<int> (source_samples));
    for (const auto i : std::views::iota (int64_t{ 0 }, source_samples))
      {
        float left = 0.f;
        float right = 0.f;
        fill (i, left, right);
        sample_buffer->setSample (0, static_cast<int> (i), left);
        sample_buffer->setSample (1, static_cast<int> (i), right);
      }

    auto source_ref = utils::create_object<dsp::FileAudioSource> (
      *registry_, *sample_buffer, utils::audio::BitDepth::BIT_DEPTH_32,
      units::sample_rate (44100), units::bpm (120.0), u8"TestSource");
    auto source_object_ref =
      utils::create_object<arrangement::AudioSourceObject> (
        *registry_, *tempo_map_wrapper_, *registry_, source_ref);

    auto clip_ref = utils::create_object<arrangement::AudioClip> (
      *registry_, *tempo_map_wrapper_, *registry_);
    auto * clip = clip_ref.get_object_as<arrangement::AudioClip> ();
    clip->set_source (source_object_ref);
    clip->position ()->setTicks (0.0);
    clip->length ()->setTicks (
      tempo_map_->samples_to_tick (units::samples (source_samples)).asDouble ());

    clip_refs_.push_back (std::move (clip_ref));
    return clip;
  }

  /** Creates a clip at the timeline start with constant audio. */
  arrangement::AudioClip *
  create_audio_clip (int64_t source_samples, float left, float right)
  {
    return create_audio_clip_with (
      source_samples, [left, right] (int64_t, float &out_left, float &out_right) {
        out_left = left;
        out_right = right;
      });
  }

  /**
   * @brief Creates a clip at the timeline start whose left channel rises
   * linearly from 0 to 1 over its source. Its right channel is the negative
   * of its left channel.
   */
  arrangement::AudioClip * create_ramp_audio_clip (int64_t source_samples)
  {
    return create_audio_clip_with (
      source_samples,
      [source_samples] (int64_t i, float &out_left, float &out_right) {
        out_left = static_cast<float> (
          static_cast<double> (i) / static_cast<double> (source_samples));
        out_right = -out_left;
      });
  }

  static dsp::graph::ProcessBlockInfo
  create_time_info (int64_t position, uint32_t buffer_offset, uint32_t nframes)
  {
    dsp::graph::ProcessBlockInfo info{};
    info.transport_position_ = units::samples (static_cast<uint64_t> (position));
    info.buffer_offset_ = units::samples (buffer_offset);
    info.nframes_ = units::samples (nframes);
    return info;
  }

  std::uint64_t launch_midi (
    const arrangement::MidiClip &clip,
    ClipQuantizeOption           quantize = ClipQuantizeOption::Immediate,
    std::optional<int64_t>       aligned_timeline_start = std::nullopt)
  {
    ClipPlaybackDataProvider::LaunchOptions options{
      .quantize = quantize,
      .aligned_timeline_start =
        aligned_timeline_start.has_value ()
          ? std::optional<units::sample_t> (
              units::samples (*aligned_timeline_start))
          : std::nullopt
    };
    return provider_->launch_midi_clip (clip, options);
  }

  std::uint64_t launch_audio (
    const arrangement::AudioClip &clip,
    ClipQuantizeOption            quantize = ClipQuantizeOption::Immediate)
  {
    return provider_->launch_audio_clip (
      clip,
      ClipPlaybackDataProvider::LaunchOptions{
        .quantize = quantize, .aligned_timeline_start = std::nullopt });
  }

  /**
   * @brief Launches @p clip until a launch is refused.
   *
   * The capacity of the request table is private, so @ref kLaunchLimit only
   * guards against an endless loop.
   *
   * @return The number of accepted launches, or @ref kLaunchLimit when no
   * launch was refused by then.
   */
  size_t launch_midi_until_refused (const arrangement::MidiClip &clip)
  {
    size_t accepted = 0;
    while (accepted < kLaunchLimit && launch_midi (clip) != 0)
      {
        ++accepted;
      }
    return accepted;
  }

  dsp::MidiEventBuffer
  process_midi (int64_t position, PlayState state, uint32_t buffer_offset = 0)
  {
    auto buffer = dsp::MidiEventBuffer::make_reserved ();
    provider_->process_midi_events (
      create_time_info (position, buffer_offset, kBlock), *tempo_map_, state,
      buffer);
    return buffer;
  }

  Stereo process_audio (
    int64_t   position,
    PlayState state,
    uint32_t  buffer_offset = 0,
    uint32_t  nframes = kBlock)
  {
    Stereo out{
      std::vector<float> (nframes + buffer_offset, 0.f),
      std::vector<float> (nframes + buffer_offset, 0.f)
    };
    provider_->process_audio_events (
      create_time_info (position, buffer_offset, nframes), *tempo_map_, state,
      out.left, out.right);
    return out;
  }

  /**
   * @brief Runs rolling blocks from @ref position_ up to the one that
   * contains @p target, and returns that block. @ref position_ is left at
   * the start of that block.
   */
  dsp::MidiEventBuffer run_midi_to (int64_t target, uint32_t buffer_offset = 0)
  {
    while (position_ + kBlock <= target)
      {
        process_midi (position_, kRolling, buffer_offset);
        position_ += kBlock;
      }
    return process_midi (position_, kRolling, buffer_offset);
  }

  Stereo run_audio_to (int64_t target, uint32_t buffer_offset = 0)
  {
    while (position_ + kBlock <= target)
      {
        process_audio (position_, kRolling, buffer_offset);
        position_ += kBlock;
      }
    return process_audio (position_, kRolling, buffer_offset);
  }

  /**
   * @brief Stops the playing clip until the provider is idle.
   *
   * A stop is posted again every few cycles, because the request table can
   * be full.
   */
  void stop_until_idle ()
  {
    for (const auto attempt : std::views::iota (0, 64))
      {
        if (attempt % 4 == 0)
          {
            provider_->queue_stop_playback (ClipQuantizeOption::Immediate);
          }
        process_midi (position_, kRolling);
        position_ += kBlock;
        if (attempt % 4 == 3 && provider_->is_idle ())
          return;
      }
  }

  /** Returns the note-ons of @p events with their buffer times. */
  static std::vector<NoteOn> get_note_ons (const dsp::MidiEventBuffer &events)
  {
    return events | std::views::filter ([] (const dsp::MidiEventView &event) {
             return utils::midi::midi_is_note_on (event.data ());
           })
           | std::views::transform ([] (const dsp::MidiEventView &event) {
               return NoteOn{
                 .time = event.time ().in (units::samples),
                 .pitch = utils::midi::midi_get_note_number (event.data ())
               };
             })
           | std::ranges::to<std::vector> ();
  }

  static size_t count_all_notes_off (const dsp::MidiEventBuffer &events)
  {
    return static_cast<size_t> (
      std::ranges::count_if (events, [] (const dsp::MidiEventView &event) {
        return utils::midi::midi_is_all_notes_off (event.data ());
      }));
  }

  /** Returns the number of all-notes-off events at @p time. */
  static size_t
  count_all_notes_off_at (const dsp::MidiEventBuffer &events, uint32_t time)
  {
    return static_cast<size_t> (
      std::ranges::count_if (events, [time] (const dsp::MidiEventView &event) {
        return event.time () == units::samples (time)
               && utils::midi::midi_is_all_notes_off (event.data ());
      }));
  }

  static bool is_empty (const dsp::MidiEventBuffer &events)
  {
    return std::ranges::distance (events) == 0;
  }

  static std::vector<float> silence ()
  {
    return std::vector<float> (kBlock, 0.f);
  }

  std::unique_ptr<dsp::TempoMap>                        tempo_map_;
  std::unique_ptr<dsp::TempoMapWrapper>                 tempo_map_wrapper_;
  std::unique_ptr<ClipPlaybackDataProvider>             provider_;
  std::unique_ptr<utils::ObjectRegistry>                registry_;
  std::unique_ptr<utils::AppSettings>                   app_settings_;
  std::vector<arrangement::ArrangerObjectUuidReference> clip_refs_;
  /** Lead of the fake stretch engines that launches create. */
  std::size_t fake_lead{};
  /** Fake stretch engines created by launches. */
  std::vector<dsp::FakeRealtimeStretchEngine *> fake_engines_;
  /** Options that the launches passed to the stretch engine factory. */
  std::vector<dsp::StretchOptions> fake_engine_options_;
  /** Timeline position of the next block. */
  int64_t position_{};
};

// ========== Refusals and idle state ==========

TEST_F (ClipPlaybackDataProviderTest, IsIdleWithoutRequests)
{
  EXPECT_EQ (provider_->active_launch_id (), 0u);
  EXPECT_FALSE (provider_->has_active_clip ());
  EXPECT_DOUBLE_EQ (provider_->playback_progress (), 0.0);
  EXPECT_TRUE (provider_->is_idle ());

  // Nothing plays and nothing waits: nothing is queued.
  provider_->queue_stop_playback (ClipQuantizeOption::Immediate);
  EXPECT_TRUE (provider_->is_idle ());
  EXPECT_TRUE (is_empty (process_midi (0, kRolling)));
}

TEST_F (ClipPlaybackDataProviderTest, RefusesAClipWithoutLength)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });
  // The length setter enforces a minimum length.
  clip->length ()->set_ticks_without_constraint (0.0);

  EXPECT_EQ (launch_midi (*clip), 0u);
  EXPECT_TRUE (provider_->is_idle ());
}

// A provider of one signal type refuses the launch function of the other
// type with a warning.
TEST_F (ClipPlaybackDataProviderTest, RefusesALaunchOfTheOtherSignalType)
{
  auto * midi_clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });
  auto * audio_clip = create_audio_clip (kBeat, 0.5f, -0.5f);

  EXPECT_EQ (launch_audio (*audio_clip), 0u);

  use_audio_provider ();
  EXPECT_EQ (launch_midi (*midi_clip), 0u);
}

// A stop replaces the oldest waiting request when every slot of the request
// table is taken.
TEST_F (
  ClipPlaybackDataProviderTest,
  StopReplacesAWaitingRequestWhenEverySlotIsTaken)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });
  ASSERT_LT (launch_midi_until_refused (*clip), kLaunchLimit);
  ASSERT_FALSE (provider_->is_idle ());

  provider_->queue_stop_playback (ClipQuantizeOption::Immediate);

  // The stop is the newest request, so it ends the waiting launches.
  process_midi (0, kRolling);
  EXPECT_TRUE (provider_->is_idle ());
}

// A launch is refused while every slot of the request table holds a request
// that the audio thread did not take yet.
TEST_F (ClipPlaybackDataProviderTest, RefusesALaunchWhileEverySlotIsTaken)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });

  // A refused launch means that the table is full.
  ASSERT_LT (launch_midi_until_refused (*clip), kLaunchLimit);

  // The audio thread takes the newest request, which frees the other slots.
  process_midi (0, kRolling);
  EXPECT_NE (launch_midi (*clip), 0u);
}

// ========== Starts ==========

TEST_F (ClipPlaybackDataProviderTest, StartsInTheFirstRollingBlock)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });
  const auto id = launch_midi (*clip);

  EXPECT_NE (id, 0u);
  EXPECT_FALSE (provider_->is_idle ());
  EXPECT_EQ (provider_->active_launch_id (), 0u);

  const auto events = process_midi (0, kRolling);

  EXPECT_THAT (
    get_note_ons (events), ElementsAre (NoteOn{ .time = 0, .pitch = 60 }));
  EXPECT_EQ (provider_->active_launch_id (), id);
  EXPECT_TRUE (provider_->has_active_clip ());
}

TEST_F (ClipPlaybackDataProviderTest, StartsAtTheBoundaryInsideTheBlock)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 },
      { .pitch = 62, .position = 2.0 }
  });
  const auto id = launch_midi (*clip, ClipQuantizeOption::NextBeat);

  // Position 100 is inside the first beat, so the launch waits for the beat.
  position_ = 100;
  constexpr uint32_t offset = 32;
  const auto         events = run_midi_to (kBeat, offset);

  ASSERT_EQ (position_, kBeatBlockStart);
  EXPECT_THAT (
    get_note_ons (events),
    ElementsAre (
      NoteOn{ .time = offset + kBeatInBlock, .pitch = 60 },
      // The second note is 2 ticks later, which rounds to 46 samples.
      NoteOn{ .time = offset + kBeatInBlock + 46, .pitch = 62 }));
  EXPECT_EQ (provider_->active_launch_id (), id);
}

TEST_F (ClipPlaybackDataProviderTest, BoundaryAtTheBlockEndStartsInTheNextBlock)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });
  launch_midi (*clip, ClipQuantizeOption::NextBeat);

  position_ = kBeat - kBlock;
  EXPECT_TRUE (is_empty (process_midi (position_, kRolling)));
  EXPECT_EQ (provider_->active_launch_id (), 0u);

  position_ += kBlock;
  EXPECT_THAT (
    get_note_ons (process_midi (position_, kRolling)),
    ElementsAre (NoteOn{ .time = 0, .pitch = 60 }));
}

TEST_F (ClipPlaybackDataProviderTest, PlaysOnlyWhileTheTransportRolls)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });
  launch_midi (*clip, ClipQuantizeOption::Immediate);

  // A launch needs the timeline to move to reach its boundary.
  EXPECT_TRUE (is_empty (process_midi (0, kPaused)));
  EXPECT_EQ (provider_->active_launch_id (), 0u);

  EXPECT_THAT (
    get_note_ons (process_midi (0, kRolling)),
    ElementsAre (NoteOn{ .time = 0, .pitch = 60 }));
}

TEST_F (ClipPlaybackDataProviderTest, AlignedLaunchStartsInsideTheClip)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0   },
      { .pitch = 62, .position = 480.0 },
      { .pitch = 64, .position = 720.0 }
  });
  // The clip is aligned to the timeline start, so it is half a beat in.
  position_ = to_samples (480.0);
  const auto id = launch_midi (*clip, ClipQuantizeOption::Immediate, 0);

  const auto events = process_midi (position_, kRolling);

  EXPECT_THAT (
    get_note_ons (events), ElementsAre (NoteOn{ .time = 0, .pitch = 62 }));
  EXPECT_EQ (provider_->active_launch_id (), id);
}

TEST_F (ClipPlaybackDataProviderTest, LaunchReplacesAPendingLaunch)
{
  auto * first = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });
  auto * second = create_midi_clip (
    3840.0,
    {
      { .pitch = 67, .position = 0.0 }
  });
  position_ = 100;
  launch_midi (*first, ClipQuantizeOption::NextBar);
  const auto second_id = launch_midi (*second, ClipQuantizeOption::NextBar);

  const auto events = run_midi_to (kBar);

  // 88200 - 88164 = 36.
  ASSERT_EQ (position_, 88164);
  EXPECT_THAT (
    get_note_ons (events), ElementsAre (NoteOn{ .time = 36, .pitch = 67 }));
  EXPECT_EQ (provider_->active_launch_id (), second_id);
}

// ========== Stops and switches ==========

TEST_F (ClipPlaybackDataProviderTest, StopCancelsAPendingLaunch)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });
  position_ = 100;
  launch_midi (*clip, ClipQuantizeOption::NextBar);
  provider_->queue_stop_playback (ClipQuantizeOption::Immediate);

  const auto events = run_midi_to (kBar);

  EXPECT_TRUE (is_empty (events));
  EXPECT_EQ (provider_->active_launch_id (), 0u);
  EXPECT_TRUE (provider_->is_idle ());
}

TEST_F (ClipPlaybackDataProviderTest, StopReleasesTheNotesAtTheBoundary)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });
  position_ = 100;
  launch_midi (*clip);
  process_midi (position_, kRolling);
  position_ += kBlock;

  provider_->queue_stop_playback (ClipQuantizeOption::NextBeat);
  EXPECT_TRUE (provider_->has_active_clip ());

  // The clip plays on until the boundary.
  constexpr uint32_t offset = 16;
  const auto         events = run_midi_to (kBeat, offset);

  ASSERT_EQ (position_, kBeatBlockStart);
  EXPECT_EQ (count_all_notes_off_at (events, offset + kBeatInBlock), 16u);
  EXPECT_EQ (events.size (), 16u);
  EXPECT_FALSE (provider_->has_active_clip ());
  position_ += kBlock;
  EXPECT_TRUE (is_empty (process_midi (position_, kRolling)));
  EXPECT_TRUE (provider_->is_idle ());
}

// An immediate stop ends the clip at the start of the cycle, so no event of
// the clip follows the all-notes-off.
TEST_F (
  ClipPlaybackDataProviderTest,
  ImmediateStopEmitsNoClipEventAfterTheNotesOff)
{
  const auto ticks_at = [&] (int64_t samples) {
    return tempo_map_->samples_to_tick (units::samples (samples)).asDouble ();
  };
  // Two notes start inside the 2 milliseconds after the start of the second
  // cycle.
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0,                            .length = 3840.0 },
      { .pitch = 61, .position = ticks_at (kBlock + 10),         .length = 2.0    },
      { .pitch = 62, .position = ticks_at (kBlock + kFade - 10), .length = 2.0    }
  });
  launch_midi (*clip);
  process_midi (0, kRolling);
  provider_->queue_stop_playback (ClipQuantizeOption::Immediate);

  const auto events = process_midi (kBlock, kRolling);

  EXPECT_EQ (count_all_notes_off_at (events, 0), 16u);
  EXPECT_EQ (events.size (), 16u);
  EXPECT_FALSE (provider_->has_active_clip ());
}

TEST_F (ClipPlaybackDataProviderTest, LaunchCancelsAPendingStop)
{
  auto * first = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });
  auto * second = create_midi_clip (
    3840.0,
    {
      { .pitch = 67, .position = 0.0 }
  });
  position_ = 100;
  launch_midi (*first);
  process_midi (position_, kRolling);
  position_ += kBlock;
  run_midi_to (kBeat - 2 * kBlock);
  position_ += kBlock;

  provider_->queue_stop_playback (ClipQuantizeOption::NextBeat);
  const auto second_id = launch_midi (*second, ClipQuantizeOption::NextBeat);

  const auto events = run_midi_to (kBeat);

  // The first clip plays until the boundary, where its notes are released
  // and the second one starts.
  ASSERT_EQ (position_, kBeatBlockStart);
  EXPECT_EQ (count_all_notes_off_at (events, kBeatInBlock), 16u);
  EXPECT_THAT (
    get_note_ons (events),
    ElementsAre (NoteOn{ .time = kBeatInBlock, .pitch = 67 }));
  EXPECT_EQ (provider_->active_launch_id (), second_id);
}

TEST_F (ClipPlaybackDataProviderTest, StopWhileNotRollingAppliesAtOnce)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });
  launch_midi (*clip);
  process_midi (0, kRolling);

  const auto paused = process_midi (kBlock, kPaused);
  EXPECT_EQ (count_all_notes_off_at (paused, 0), 16u);
  EXPECT_EQ (paused.size (), 16u);
  // The clip stays active and plays again when the transport rolls.
  EXPECT_TRUE (provider_->has_active_clip ());
  EXPECT_TRUE (is_empty (process_midi (2 * kBlock, kPaused)));

  provider_->queue_stop_playback (ClipQuantizeOption::NextBar);
  EXPECT_TRUE (is_empty (process_midi (3 * kBlock, kPaused)));
  EXPECT_FALSE (provider_->has_active_clip ());
  EXPECT_TRUE (provider_->is_idle ());
}

// ========== Transport ==========

TEST_F (ClipPlaybackDataProviderTest, PlaysAgainWhereTheTransportResumes)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0   },
      { .pitch = 62, .position = 220.0 }
  });
  launch_midi (*clip);
  run_midi_to (5000);

  // No notes while the transport is paused.
  const auto paused = process_midi (position_, kPaused);
  EXPECT_TRUE (get_note_ons (paused).empty ());
  EXPECT_EQ (count_all_notes_off (paused), 16u);

  // The note at tick 220 lies inside this block.
  EXPECT_THAT (
    get_note_ons (process_midi (position_, kRolling)),
    ElementsAre (
      NoteOn{ .time = static_cast<uint32_t> (to_samples (220.0) - position_),
              .pitch = 62 }));
}

TEST_F (ClipPlaybackDataProviderTest, ReleasesTheNotesAfterATimelineJump)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });
  launch_midi (*clip);
  process_midi (0, kRolling);

  constexpr uint32_t offset = 48;
  const auto         events = process_midi (50 * kBar, kRolling, offset);

  EXPECT_EQ (count_all_notes_off_at (events, offset), 16u);
  // Fifty bars later the clip is at its start again.
  EXPECT_THAT (
    get_note_ons (events), ElementsAre (NoteOn{ .time = offset, .pitch = 60 }));
}

TEST_F (ClipPlaybackDataProviderTest, PlaysTheLoopRegionBeforeTheLaunchBoundary)
{
  auto * clip = create_midi_clip (
    7680.0,
    {
      { .pitch = 64, .position = 1500.0, .length = 200.0 }
  },
    960.0, 2880.0);
  // The clip starts at the second bar.
  position_ = kBar;
  launch_midi (*clip);
  process_midi (position_, kRolling);

  // The transport loops back to the timeline start, before the launch.
  position_ = 0;
  const auto events = run_midi_to (to_samples (1500.0));

  // The loop passes line up with the launch: the loop pass that ends at the
  // timeline tick 960 covers ticks 960 to 2880 of the content, so the note
  // at tick 1500 sounds at the timeline tick 1500.
  EXPECT_THAT (
    get_note_ons (events),
    ElementsAre (
      NoteOn{ .time = static_cast<uint32_t> (to_samples (1500.0) - position_),
              .pitch = 64 }));
}

TEST_F (ClipPlaybackDataProviderTest, FollowsTempoChanges)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0    },
      { .pitch = 64, .position = 2880.0 }
  });
  launch_midi (*clip);
  run_midi_to (to_samples (1000.0));
  position_ += kBlock;

  // From tick 1920 on, the tempo halves.
  tempo_map_->add_tempo_event (
    units::ticks (1920), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);
  EXPECT_EQ (to_samples (2880.0), 88200);

  const auto events = run_midi_to (to_samples (2880.0));

  // 88200 - 88064 = 136.
  ASSERT_EQ (position_, 88064);
  EXPECT_THAT (
    get_note_ons (events), ElementsAre (NoteOn{ .time = 136, .pitch = 64 }));
}

TEST_F (
  ClipPlaybackDataProviderTest,
  PlaysTheFirstPassOnceAndTheLoopPassRepeating)
{
  auto * clip = create_midi_clip (
    7680.0,
    {
      { .pitch = 60, .position = 0.0 },
      { .pitch = 62, .position = 960.0 },
      { .pitch = 64, .position = 2000.0, .length = 400.0 }
  },
    960.0, 2880.0);
  launch_midi (*clip);

  std::vector<std::pair<int64_t, int>> notes;
  while (position_ < to_samples (5840.0))
    {
      for (const auto &note : get_note_ons (process_midi (position_, kRolling)))
        {
          notes.emplace_back (position_ + note.time, note.pitch);
        }
      position_ += kBlock;
    }

  // The first pass ends at tick 2880. Each loop pass is 1920 ticks long.
  const std::vector<std::pair<int64_t, int>> expected{
    { 0,                   60 }, // first pass
    { to_samples (960.0),  62 }, // first pass
    { to_samples (2000.0), 64 }, // first pass
    { to_samples (2880.0), 62 }, // loop pass 1
    { to_samples (3920.0), 64 }, // loop pass 1
    { to_samples (4800.0), 62 }, // loop pass 2
    { to_samples (5840.0), 64 }  // loop pass 2
  };
  EXPECT_EQ (notes, expected);
}

TEST_F (ClipPlaybackDataProviderTest, PlaybackProgressFollowsThePass)
{
  auto * clip = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });
  launch_midi (*clip);

  run_midi_to (kBar / 2);
  EXPECT_NEAR (provider_->playback_progress (), 0.5, 0.01);

  provider_->queue_stop_playback (ClipQuantizeOption::Immediate);
  process_midi (position_, kRolling);
  EXPECT_DOUBLE_EQ (provider_->playback_progress (), 0.0);
}

// ========== Concurrency ==========

TEST_F (ClipPlaybackDataProviderTest, LaunchesAndStopsWhileRendering)
{
  auto * first = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0   },
      { .pitch = 62, .position = 240.0 }
  });
  auto * second = create_midi_clip (
    3840.0,
    {
      { .pitch = 67, .position = 0.0   },
      { .pitch = 69, .position = 240.0 }
  });

  constexpr int     kPosts = 2000;
  std::atomic<int>  launches{ 0 };
  std::atomic<bool> done{ false };
  // The posting starts once the rendering runs.
  std::latch   rendering (1);
  std::jthread poster ([&] (std::stop_token) {
    rendering.wait ();
    for (const auto i : std::views::iota (0, kPosts))
      {
        const auto &clip = i % 2 == 0 ? *first : *second;
        if (launch_midi (clip) != 0)
          ++launches;
        if (i % 3 == 0)
          provider_->queue_stop_playback (ClipQuantizeOption::Immediate);
        std::this_thread::yield ();
      }
    done.store (true);
  });

  position_ = 0;
  process_midi (position_, kRolling);
  position_ += kBlock;
  rendering.count_down ();
  while (!done.load ())
    {
      for (const auto &event : process_midi (position_, kRolling))
        {
          EXPECT_LT (event.time (), units::samples (kBlock));
        }
      position_ += kBlock;
    }
  poster.join ();

  stop_until_idle ();

  EXPECT_GT (launches.load (), 0);
  EXPECT_FALSE (provider_->has_active_clip ());
  EXPECT_TRUE (provider_->is_idle ());
}

// Requests from two other threads reach the audio thread while it renders.
TEST_F (
  ClipPlaybackDataProviderTest,
  LaunchesAndStopsFromTwoThreadsWhileRendering)
{
  auto * first = create_midi_clip (
    3840.0,
    {
      { .pitch = 60, .position = 0.0 }
  });
  auto * second = create_midi_clip (
    3840.0,
    {
      { .pitch = 67, .position = 0.0 }
  });

  constexpr int    kPosts = 1000;
  std::atomic<int> posters_done{ 0 };
  // The posting starts once the rendering runs.
  std::latch rendering (1);
  const auto post = [&] (const arrangement::MidiClip &clip) {
    rendering.wait ();
    for (const auto i : std::views::iota (0, kPosts))
      {
        if (i % 3 == 0)
          {
            provider_->queue_stop_playback (ClipQuantizeOption::Immediate);
          }
        else
          {
            launch_midi (clip);
          }
        std::this_thread::yield ();
      }
    ++posters_done;
  };
  std::jthread poster_a ([&] (std::stop_token) { post (*first); });
  std::jthread poster_b ([&] (std::stop_token) { post (*second); });

  position_ = 0;
  process_midi (position_, kRolling);
  position_ += kBlock;
  rendering.count_down ();
  while (posters_done.load () < 2)
    {
      for (const auto &event : process_midi (position_, kRolling))
        {
          EXPECT_LT (event.time (), units::samples (kBlock));
        }
      position_ += kBlock;
    }
  poster_a.join ();
  poster_b.join ();

  stop_until_idle ();
  EXPECT_FALSE (provider_->has_active_clip ());
  EXPECT_TRUE (provider_->is_idle ());
}

// ========== Audio ==========

TEST_F (ClipPlaybackDataProviderTest, AudioStartsAtTheBoundaryInsideTheBlock)
{
  use_audio_provider ();
  auto *     clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  const auto id = launch_audio (*clip, ClipQuantizeOption::NextBeat);

  position_ = 100;
  constexpr uint32_t offset = 32;
  const auto         out = run_audio_to (kBeat, offset);

  ASSERT_EQ (position_, kBeatBlockStart);
  const auto start = offset + kBeatInBlock;
  // The clip starts with its built-in fade-in.
  EXPECT_FLOAT_EQ (out.left[start - 1], 0.f);
  EXPECT_FLOAT_EQ (out.left[start], 0.f);
  EXPECT_NEAR (out.left[start + 20], 0.5f, 1e-6f);
  EXPECT_NEAR (out.right[start + 20], -0.5f, 1e-6f);
  EXPECT_EQ (provider_->active_launch_id (), id);
}

TEST_F (ClipPlaybackDataProviderTest, AudioLoopsTheWholeClip)
{
  use_audio_provider ();
  // 4410 samples are a tenth of a second.
  constexpr int64_t kLength = 4410;
  auto *            clip = create_ramp_audio_clip (kLength);
  launch_audio (*clip);

  // Collect three loop passes. The ramp of the source tells the position in
  // the clip. The first pass has the built-in fade-in.
  std::vector<float> left;
  position_ = 0;
  for (const auto _ : std::views::iota (0, 52))
    {
      const auto out = process_audio (position_, kRolling);
      left.append_range (out.left);
      position_ += kBlock;
    }
  for (const auto t : std::views::iota (int64_t{ 20 }, 3 * kLength))
    {
      const auto expected = static_cast<float> (
        static_cast<double> (t % kLength) / static_cast<double> (kLength));
      ASSERT_NEAR (left[static_cast<std::size_t> (t)], expected, 1e-6f)
        << "sample " << t;
    }
}

// The fades at the start of the clip apply at the launch boundary: the
// built-in fade-in and the fade-in of the clip's fade range. The clip
// repeats its loop region, so the fades at its end do not apply and the
// loop passes keep full gain.
TEST_F (ClipPlaybackDataProviderTest, AudioAppliesTheClipStartFadesAtTheAnchor)
{
  use_audio_provider ();
  // 4410 samples are 192 ticks.
  constexpr int64_t kLength = 4410;
  auto *            clip = create_audio_clip (kLength, 0.5f, -0.5f);
  clip->fadeRange ()->fadeInLength ()->setTicks (50.0);
  clip->fadeRange ()->fadeOutLength ()->setTicks (50.0);
  launch_audio (*clip);

  std::vector<float> left;
  position_ = 0;
  for (const auto _ : std::views::iota (0, 19))
    {
      const auto out = process_audio (position_, kRolling);
      left.append_range (out.left);
      position_ += kBlock;
    }

  // The fade-in is 50 ticks, 1148 samples, long and starts at the clip
  // start. Its ramp has 1147 steps.
  EXPECT_NEAR (left[100], 0.5f * 100.f / 1147.f, 1e-5f);
  EXPECT_NEAR (left[300], 0.5f * 300.f / 1147.f, 1e-5f);
  // The end of the first pass and the second pass play at full gain.
  EXPECT_NEAR (left[kLength - 100], 0.5f, 1e-5f);
  EXPECT_NEAR (left[kLength], 0.5f, 1e-5f);
  EXPECT_NEAR (left[kLength + 100], 0.5f, 1e-5f);
}

// The fade-in of the clip uses the curve of the clip's fade range.
TEST_F (ClipPlaybackDataProviderTest, AudioClipFadeUsesTheFadeCurve)
{
  use_audio_provider ();
  constexpr int64_t kLength = 4410;
  auto *            clip = create_audio_clip (kLength, 0.5f, -0.5f);
  clip->fadeRange ()->fadeInLength ()->setTicks (50.0);
  clip->fadeRange ()->fadeInCurveOpts ()->setCurviness (0.5);
  launch_audio (*clip);

  const auto out = process_audio (0, kRolling, 0, 512);

  // 50 ticks are 1148 samples and the ramp has 1147 steps.
  const auto x = 300.0 / 1147.0;
  const auto expected =
    0.5f
    * static_cast<float> (
      clip->fadeRange ()->fadeInCurveOpts ()->normalizedY (x, false));
  EXPECT_NEAR (out.left[300], expected, 1e-5f);
  EXPECT_GT (std::abs (out.left[300] - 0.5f * 300.f / 1147.f), 1e-3f);
}

// Before its launch boundary the clip plays its loop region. At the
// boundary the clip starts its first pass with the built-in fade-in and the
// fade-in of its fade range.
TEST_F (
  ClipPlaybackDataProviderTest,
  AudioStartsTheClipWithItsStartFadesAtTheAnchor)
{
  use_audio_provider ();
  auto * clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  // 120 ticks are 2756 samples.
  clip->fadeRange ()->fadeInLength ()->setTicks (120.0);
  position_ = 5120;
  launch_audio (*clip);
  process_audio (position_, kRolling);

  // The transport loops back to the timeline start, before the launch.
  position_ = 0;
  process_audio (position_, kRolling);
  position_ += kBlock;
  while (position_ + kBlock < 5120)
    {
      process_audio (position_, kRolling);
      position_ += kBlock;
    }
  const auto before_anchor = process_audio (position_, kRolling);
  position_ += kBlock;
  ASSERT_EQ (position_, 5120);

  // The loop region plays at full gain up to the boundary.
  EXPECT_NEAR (before_anchor.left[kBlock - 1], 0.5f, 1e-5f);

  const auto at_anchor = process_audio (position_, kRolling);
  EXPECT_FLOAT_EQ (at_anchor.left[0], 0.f);
  EXPECT_NEAR (at_anchor.left[10], 0.5f * 10.f / 2755.f, 1e-5f);
  EXPECT_NEAR (at_anchor.left[100], 0.5f * 100.f / 2755.f, 1e-5f);
  EXPECT_NEAR (at_anchor.right[100], -at_anchor.left[100], 1e-6f);
}

TEST_F (
  ClipPlaybackDataProviderTest,
  AudioPlaysTheLoopRegionBeforeTheLaunchBoundary)
{
  use_audio_provider ();
  constexpr int64_t kLength = 4410;
  auto *            clip = create_ramp_audio_clip (kLength);
  // The clip starts 20 loop lengths after the timeline start.
  position_ = 20 * kLength;
  launch_audio (*clip);
  process_audio (position_, kRolling);

  // The transport loops back to the timeline start, before the launch.
  position_ = 0;
  const auto out = process_audio (position_, kRolling);

  // The loop passes line up with the launch: a loop pass starts at the
  // launch and at the timeline start.
  const auto ramp = [] (int64_t t) {
    return static_cast<float> (
      static_cast<double> (t) / static_cast<double> (kLength));
  };
  EXPECT_NEAR (out.left[100], ramp (100), 1e-6f);
  EXPECT_NEAR (out.left[255], ramp (255), 1e-6f);
  EXPECT_NEAR (out.right[255], -ramp (255), 1e-6f);
}

// A timeline jump ends the fade-out of a clip.
TEST_F (ClipPlaybackDataProviderTest, AudioTimelineJumpEndsTheFadeOut)
{
  use_audio_provider ();
  constexpr uint32_t kShortBlock = 32;
  auto *             clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  launch_audio (*clip);
  process_audio (0, kRolling, 0, kShortBlock);
  provider_->queue_stop_playback (ClipQuantizeOption::Immediate);
  process_audio (kShortBlock, kRolling, 0, kShortBlock);
  ASSERT_FALSE (provider_->is_idle ());

  // The transport jumps back to the timeline start.
  const auto out = process_audio (0, kRolling, 0, kShortBlock);

  EXPECT_FLOAT_EQ (out.left[kShortBlock - 1], 0.f);
  EXPECT_TRUE (provider_->is_idle ());
}

// A pause of the transport ends the fade-out of a clip.
TEST_F (ClipPlaybackDataProviderTest, AudioPauseEndsTheFadeOut)
{
  use_audio_provider ();
  constexpr uint32_t kShortBlock = 32;
  auto *             clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  launch_audio (*clip);
  process_audio (0, kRolling, 0, kShortBlock);
  provider_->queue_stop_playback (ClipQuantizeOption::Immediate);
  process_audio (kShortBlock, kRolling, 0, kShortBlock);
  ASSERT_FALSE (provider_->is_idle ());

  // The transport pauses while the clip fades out.
  const auto out = process_audio (2 * kShortBlock, kPaused, 0, kShortBlock);

  EXPECT_FLOAT_EQ (out.left[0], 0.f);
  EXPECT_TRUE (provider_->is_idle ());
}

// A loop inside the clip repeats from the loop start at the loop end.
TEST_F (ClipPlaybackDataProviderTest, AudioLoopsAPartialLoop)
{
  use_audio_provider ();
  // A beat is 960 ticks. The loop lies from tick 256 to tick 448: 10290
  // samples of a first pass and 4410 samples of a loop pass.
  auto * clip = create_ramp_audio_clip (kBeat);
  clip->set_loop_range (
    dsp::ContentTick{}, dsp::ContentTick{ units::ticks (256.0) },
    dsp::ContentTick{ units::ticks (448.0) });
  launch_audio (*clip);

  Stereo out;
  for (const auto _ : std::views::iota (0, 41))
    {
      out = process_audio (position_, kRolling);
      position_ += kBlock;
    }

  // The last cycle starts 50 samples before the loop pass.
  EXPECT_NEAR (out.left[50], 5880.f / 22050.f, 1e-6f);
  EXPECT_NEAR (out.left[51], 5881.f / 22050.f, 1e-6f);
  EXPECT_NEAR (provider_->playback_progress (), 206.0 / 4410.0, 1e-9);
}

// The fade-out of a stop lasts 2 milliseconds, also over blocks that are
// shorter than that.
TEST_F (ClipPlaybackDataProviderTest, AudioStopFadeOutLastsLongerThanAShortBlock)
{
  use_audio_provider ();
  constexpr uint32_t kShortBlock = 32;
  auto *             clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  launch_audio (*clip);
  process_audio (0, kRolling, 0, kShortBlock);

  provider_->queue_stop_playback (ClipQuantizeOption::Immediate);
  // The fade starts at the stop and ends kFade samples later.
  const auto gain_at = [] (uint32_t sample) {
    if (sample >= kFade)
      return 0.f;
    if (sample == 0)
      return 0.5f;
    return 0.5f * static_cast<float> (kFade - 1 - sample)
           / static_cast<float> (kFade - 1);
  };

  const auto first = process_audio (kShortBlock, kRolling, 0, kShortBlock);
  EXPECT_NEAR (first.left[0], gain_at (0), 1e-5f);
  EXPECT_NEAR (first.left[kShortBlock - 1], gain_at (kShortBlock - 1), 1e-5f);
  EXPECT_FALSE (provider_->has_active_clip ());
  EXPECT_FALSE (provider_->is_idle ());

  const auto second = process_audio (2 * kShortBlock, kRolling, 0, kShortBlock);
  EXPECT_NEAR (second.left[0], gain_at (kShortBlock), 1e-5f);
  EXPECT_NEAR (
    second.left[kShortBlock - 1], gain_at (2 * kShortBlock - 1), 1e-5f);

  const auto third = process_audio (3 * kShortBlock, kRolling, 0, kShortBlock);
  EXPECT_NEAR (third.left[0], gain_at (2 * kShortBlock), 1e-5f);
  EXPECT_FLOAT_EQ (third.left[kFade - 2 * kShortBlock], 0.f);
  EXPECT_FLOAT_EQ (third.left[kShortBlock - 1], 0.f);
  EXPECT_TRUE (provider_->is_idle ());
}

// A clip that fades out over several blocks keeps the fade-in of the
// timeline jump in the block where its fade-out starts.
TEST_F (ClipPlaybackDataProviderTest, AudioFadingClipKeepsTheFadeInOfTheJump)
{
  use_audio_provider ();
  constexpr uint32_t kShortBlock = 32;
  auto *             clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  launch_audio (*clip);
  process_audio (0, kRolling, 0, kShortBlock);
  provider_->queue_stop_playback (ClipQuantizeOption::Immediate);

  // The transport jumps. The stop starts its fade-out at the first sample
  // of the block, where the fade-in of the jump starts too.
  constexpr int64_t kJump = 5 * kBlock;
  const auto        first = process_audio (kJump, kRolling, 0, kShortBlock);
  const auto        second =
    process_audio (kJump + kShortBlock, kRolling, 0, kShortBlock);

  // The gain of the sample at @p offset after the jump is the product of
  // the two linear ramps.
  const auto gain_at = [] (int64_t offset) {
    const auto fade_in = static_cast<double> (offset) / (kFade - 1);
    const auto fade_out = static_cast<double> (kFade - 1 - offset) / (kFade - 1);
    return fade_in * fade_out;
  };
  EXPECT_NEAR (
    first.left[kShortBlock - 1], 0.5 * gain_at (kShortBlock - 1), 1e-5);
  EXPECT_NEAR (second.left[0], 0.5 * gain_at (kShortBlock), 1e-5);
  EXPECT_NEAR (
    second.left[kShortBlock / 2], 0.5 * gain_at (kShortBlock + kShortBlock / 2),
    1e-5);
  EXPECT_NEAR (
    second.left[kShortBlock - 1], 0.5 * gain_at (2 * kShortBlock - 1), 1e-5);
  EXPECT_FLOAT_EQ (second.right[0], -second.left[0]);
}

TEST_F (ClipPlaybackDataProviderTest, AudioStopFadesOutAtOnce)
{
  use_audio_provider ();
  auto * clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  launch_audio (*clip);
  process_audio (0, kRolling);
  position_ = kBlock;

  provider_->queue_stop_playback (ClipQuantizeOption::Immediate);
  const auto out = process_audio (position_, kRolling);

  // The fade-out starts at the start of the block and is 2 ms long.
  EXPECT_NEAR (out.left[0], 0.5f, 1e-5f);
  EXPECT_NEAR (out.left[44], kHalfGainMidFadeOut, 1e-5f);
  EXPECT_FLOAT_EQ (out.left[kFade], 0.f);
  EXPECT_FLOAT_EQ (out.right[kBlock - 1], 0.f);
  EXPECT_FALSE (provider_->has_active_clip ());
}

TEST_F (ClipPlaybackDataProviderTest, AudioQuantizedStopFadesBeforeTheBoundary)
{
  use_audio_provider ();
  auto * clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  position_ = 100;
  launch_audio (*clip);
  process_audio (position_, kRolling);
  position_ += kBlock;

  provider_->queue_stop_playback (ClipQuantizeOption::NextBeat);
  const auto out = run_audio_to (kBeat);

  ASSERT_EQ (position_, kBeatBlockStart);
  const auto boundary = static_cast<size_t> (kBeatInBlock);
  EXPECT_NEAR (out.left[boundary - kFade - 1], 0.5f, 1e-5f);
  EXPECT_NEAR (out.left[boundary - kFade], 0.5f, 1e-5f);
  EXPECT_NEAR (out.left[boundary - kFade / 2], kHalfGainMidFadeOut, 1e-5f);
  EXPECT_FLOAT_EQ (out.left[boundary], 0.f);
}

TEST_F (
  ClipPlaybackDataProviderTest,
  AudioQuantizedSwitchStartsTheNewClipAtTheBoundary)
{
  use_audio_provider ();
  auto * first = create_audio_clip (kBeat, 0.5f, -0.5f);
  auto * second = create_audio_clip (kBeat, 0.25f, -0.25f);
  position_ = 100;
  launch_audio (*first);
  process_audio (position_, kRolling);
  position_ += kBlock;

  const auto second_id = launch_audio (*second, ClipQuantizeOption::NextBeat);
  const auto out = run_audio_to (kBeat);

  ASSERT_EQ (position_, kBeatBlockStart);
  const auto boundary = static_cast<size_t> (kBeatInBlock);
  // The first clip fades out before the boundary.
  EXPECT_NEAR (out.left[boundary - kFade / 2], kHalfGainMidFadeOut, 1e-5f);
  // The second clip starts at the boundary with its built-in fade-in.
  EXPECT_FLOAT_EQ (out.left[boundary], 0.f);
  EXPECT_NEAR (out.left[boundary + 20], 0.25f, 1e-5f);
  EXPECT_NEAR (out.right[boundary + 20], -0.25f, 1e-5f);
  EXPECT_EQ (provider_->active_launch_id (), second_id);
}

TEST_F (
  ClipPlaybackDataProviderTest,
  AudioBoundaryAtTheBlockEndFadesTheEndOfTheBlock)
{
  use_audio_provider ();
  auto * clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  position_ = kBeat - 2 * kBlock;
  launch_audio (*clip);
  process_audio (position_, kRolling);
  position_ += kBlock;

  provider_->queue_stop_playback (ClipQuantizeOption::NextBeat);
  // This block ends at the boundary.
  const auto out = process_audio (position_, kRolling);

  ASSERT_EQ (position_ + kBlock, kBeat);
  EXPECT_NEAR (out.left[kBlock - kFade], 0.5f, 1e-5f);
  EXPECT_NEAR (out.left[kBlock - kFade / 2], kHalfGainMidFadeOut, 1e-5f);

  position_ += kBlock;
  EXPECT_EQ (process_audio (position_, kRolling).left, silence ());
  EXPECT_FALSE (provider_->has_active_clip ());
}

TEST_F (ClipPlaybackDataProviderTest, AudioPlaysOnlyWhileTheTransportRolls)
{
  use_audio_provider ();
  auto * clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  launch_audio (*clip);

  EXPECT_EQ (process_audio (0, kPaused).left, silence ());
  EXPECT_EQ (provider_->active_launch_id (), 0u);

  EXPECT_NEAR (process_audio (0, kRolling).left[20], 0.5f, 1e-6f);
}

TEST_F (ClipPlaybackDataProviderTest, AudioFadesInWhenTheTransportResumes)
{
  use_audio_provider ();
  auto * clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  launch_audio (*clip);
  process_audio (0, kRolling);
  position_ = kBlock;

  EXPECT_EQ (process_audio (position_, kPaused).left, silence ());

  const auto out = process_audio (position_, kRolling);

  EXPECT_FLOAT_EQ (out.left[0], 0.f);
  EXPECT_NEAR (out.left[kFade / 2], kHalfGainMidFadeIn, 1e-5f);
  EXPECT_NEAR (out.left[kFade], 0.5f, 1e-5f);
}

TEST_F (ClipPlaybackDataProviderTest, AlignedAudioLaunchFadesIn)
{
  use_audio_provider ();
  auto * clip = create_audio_clip (kBar, 0.5f, -0.5f);
  position_ = kBeat / 2;
  ClipPlaybackDataProvider::LaunchOptions options{
    .quantize = ClipQuantizeOption::Immediate,
    .aligned_timeline_start = units::samples (0)
  };
  ASSERT_NE (provider_->launch_audio_clip (*clip, options), 0u);

  const auto out = process_audio (position_, kRolling);

  EXPECT_FLOAT_EQ (out.left[0], 0.f);
  EXPECT_NEAR (out.left[kFade / 2], kHalfGainMidFadeIn, 1e-5f);
  EXPECT_NEAR (out.left[kFade], 0.5f, 1e-5f);
  EXPECT_NEAR (out.right[kFade], -0.5f, 1e-5f);
}

TEST_F (
  ClipPlaybackDataProviderTest,
  RelaunchingAtAnEarlierPositionPlaysAtFullGain)
{
  use_audio_provider ();
  auto * clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  // The clip is aligned to the timeline start, so it starts inside its
  // content and fades in.
  position_ = kBeat;
  ClipPlaybackDataProvider::LaunchOptions aligned{
    .quantize = ClipQuantizeOption::Immediate,
    .aligned_timeline_start = units::samples (0)
  };
  ASSERT_NE (provider_->launch_audio_clip (*clip, aligned), 0u);
  process_audio (position_, kRolling);
  provider_->queue_stop_playback (ClipQuantizeOption::Immediate);
  position_ += kBlock;
  EXPECT_FLOAT_EQ (process_audio (position_, kRolling).left[kBlock - 1], 0.f);

  // The clip starts at its beginning, before the position of the first
  // launch.
  ASSERT_NE (launch_audio (*clip), 0u);
  position_ = 0;
  const auto out = process_audio (position_, kRolling);
  EXPECT_NEAR (out.left[20], 0.5f, 1e-6f);
  EXPECT_NEAR (out.left[kBlock - 1], 0.5f, 1e-6f);
}

TEST_F (
  ClipPlaybackDataProviderTest,
  AudioStopInsideTheFadeLengthStopsAtTheBoundary)
{
  use_audio_provider ();
  auto * clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  // The last block starts 20 samples before the beat at 22050.
  position_ = kBeat - 20 - 2 * kBlock;
  launch_audio (*clip);
  process_audio (position_, kRolling);
  position_ += kBlock;
  process_audio (position_, kRolling);
  position_ += kBlock;
  ASSERT_EQ (position_, kBeat - 20);

  provider_->queue_stop_playback (ClipQuantizeOption::NextBeat);
  const auto out = process_audio (position_, kRolling);

  // The fade-out lasts the 20 samples before the boundary. Its ramp has 19
  // steps, so sample 10 of the ramp is at 9/19.
  EXPECT_NEAR (out.left[0], 0.5f, 1e-5f);
  EXPECT_NEAR (out.left[10], 0.5f * 9.f / 19.f, 1e-5f);
  EXPECT_FLOAT_EQ (out.left[20], 0.f);
  EXPECT_FLOAT_EQ (out.left[kBlock - 1], 0.f);
}

TEST_F (ClipPlaybackDataProviderTest, AudioImmediateSwitchCrossfadesTheClips)
{
  use_audio_provider ();
  auto * first = create_audio_clip (kBeat, 0.5f, -0.5f);
  auto * second = create_audio_clip (kBeat, 0.25f, -0.25f);
  position_ = kBeat - 3 * kBlock;
  launch_audio (*first);
  process_audio (position_, kRolling);
  position_ += kBlock;

  launch_audio (*second);
  const auto out = process_audio (position_, kRolling);

  // The first clip fades out over the 2 milliseconds after the boundary.
  // The second clip starts at the boundary.
  EXPECT_NEAR (out.left[kFade / 2], kHalfGainMidFadeOut + 0.25f, 1e-5f);
  EXPECT_NEAR (out.left[kFade], 0.25f, 1e-5f);
  EXPECT_NEAR (out.left[kBlock - 1], 0.25f, 1e-5f);
}

TEST_F (ClipPlaybackDataProviderTest, RefusesAnAudioClipWithoutLength)
{
  use_audio_provider ();
  auto * clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  // The length setter enforces a minimum length.
  clip->length ()->set_ticks_without_constraint (0.0);

  EXPECT_EQ (launch_audio (*clip), 0u);
  EXPECT_TRUE (provider_->is_idle ());
}

// ========== Following the live tempo map ==========

// A launch creates the stretch engine with the Polyphonic algorithm and the
// short analysis window.
TEST_F (
  ClipPlaybackDataProviderTest,
  AudioClipLaunchCreatesTheStretchEngineWithTheShortWindow)
{
  use_audio_provider ();
  auto * clip = create_ramp_audio_clip (kBeat);
  ASSERT_NE (launch_audio (*clip), 0u);
  ASSERT_EQ (fake_engine_options_.size (), 1u);
  EXPECT_EQ (
    fake_engine_options_.front ().algorithm,
    dsp::StretchOptions::Algorithm::Polyphonic);
  EXPECT_EQ (
    fake_engine_options_.front ().window, dsp::StretchOptions::Window::Short);
}

// While the tempo map matches the launch render, the launch render plays
// unchanged and the stretch engine stays idle.
TEST_F (
  ClipPlaybackDataProviderTest,
  AudioClipKeepsItsRenderWhileTheTempoMapMatches)
{
  use_audio_provider ();
  auto * clip = create_ramp_audio_clip (kBeat);
  ASSERT_NE (launch_audio (*clip), 0u);
  ASSERT_EQ (fake_engines_.size (), 1u);
  auto * engine = fake_engines_.front ();

  // The first block holds the built-in fade-in of the clip start.
  process_audio (position_, kRolling);
  position_ += kBlock;

  // 86 more blocks end at 22272, so the last block crosses the loop point
  // at 22050.
  for (const auto _ : std::views::iota (0, 86))
    {
      const auto out = process_audio (position_, kRolling);
      const auto block_start = position_;
      for (const auto i : std::views::iota (uint32_t{ 0 }, kBlock))
        {
          const auto expected =
            ramp_sample (block_start + static_cast<int64_t> (i));
          EXPECT_NEAR (out.left[i], expected, 1e-6f)
            << "sample " << block_start + i;
          EXPECT_NEAR (out.right[i], -expected, 1e-6f)
            << "sample " << block_start + i;
        }
      position_ += kBlock;
    }
  EXPECT_EQ (engine->reset_count (), 0u);
}

// A tempo step makes the launch render leave the live tempo grid. The
// stretch engine starts and its output follows the live grid.
TEST_F (
  ClipPlaybackDataProviderTest,
  AudioClipStretchesOnTheLiveTempoGridAfterATempoStep)
{
  use_audio_provider ();
  auto * clip = create_ramp_audio_clip (kBeat);
  ASSERT_NE (launch_audio (*clip), 0u);
  ASSERT_EQ (fake_engines_.size (), 1u);
  auto * engine = fake_engines_.front ();

  // From tick 480 on, which is sample 11025, the tempo halves.
  tempo_map_->add_tempo_event (
    units::ticks (480), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

  while (position_ < 11008)
    {
      process_audio (position_, kRolling);
      position_ += kBlock;
    }
  ASSERT_EQ (position_, 11008);
  // The block starts before the tempo step, so the render plays unchanged.
  const auto before = process_audio (position_, kRolling);
  EXPECT_EQ (engine->reset_count (), 0u);
  for (const auto i : std::views::iota (uint32_t{ 0 }, kBlock))
    {
      const auto expected = ramp_sample (11008 + static_cast<int64_t> (i));
      EXPECT_NEAR (before.left[i], expected, 1e-6f) << "sample " << i;
    }
  position_ += kBlock;

  // Run past the bridge and the crossfade.
  while (position_ < 14080)
    {
      process_audio (position_, kRolling);
      position_ += kBlock;
    }
  ASSERT_EQ (position_, 14080);
  EXPECT_EQ (engine->reset_count (), 1u);

  const auto out = process_audio (position_, kRolling);
  for (const auto i : std::views::iota (uint32_t{ 0 }, kBlock))
    {
      const auto t = 14080 + static_cast<int64_t> (i);
      const auto stream = live_stream_position (t, 120.0);
      EXPECT_TRUE (ramp_within_one_frame (out.left[i], stream))
        << "sample " << t;
      EXPECT_TRUE (ramp_within_one_frame (-out.right[i], stream))
        << "sample " << t;
    }
  // The live grid has left the launch render far behind.
  EXPECT_GT (
    std::abs (
      ramp_sample (live_stream_position (14080, 120.0)) - ramp_sample (14080)),
    0.02f);
}

// The stretched stream keeps its loop point on the live tempo grid.
TEST_F (ClipPlaybackDataProviderTest, AudioClipWrapsItsLoopPassOnTheLiveTempoGrid)
{
  use_audio_provider ();
  auto * clip = create_ramp_audio_clip (kBeat);
  ASSERT_NE (launch_audio (*clip), 0u);
  ASSERT_EQ (fake_engines_.size (), 1u);
  tempo_map_->add_tempo_event (
    units::ticks (480), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

  // At the half tempo the live stream reaches the loop point at 22050
  // around the timeline sample 33075, inside the block at 33024.
  while (position_ < 33024)
    {
      process_audio (position_, kRolling);
      position_ += kBlock;
    }
  ASSERT_EQ (position_, 33024);
  const auto out = process_audio (position_, kRolling);

  bool wrapped = false;
  for (const auto i : std::views::iota (uint32_t{ 0 }, kBlock))
    {
      const auto t = 33024 + static_cast<int64_t> (i);
      EXPECT_TRUE (
        ramp_within_one_frame (out.left[i], live_stream_position (t, 120.0)))
        << "sample " << t;
      if (i > 0 && out.left[i - 1] > 0.9f && out.left[i] < 0.1f)
        wrapped = true;
    }
  EXPECT_TRUE (wrapped);
}

// The stop fade applies to the stretched output.
TEST_F (ClipPlaybackDataProviderTest, AudioStopFadesTheStretchedOutput)
{
  use_audio_provider ();
  auto * clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  ASSERT_NE (launch_audio (*clip), 0u);
  ASSERT_EQ (fake_engines_.size (), 1u);
  auto * engine = fake_engines_.front ();
  tempo_map_->add_tempo_event (
    units::ticks (480), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

  while (position_ < 14336)
    {
      process_audio (position_, kRolling);
      position_ += kBlock;
    }
  ASSERT_EQ (position_, 14336);
  ASSERT_GT (engine->reset_count (), 0u);

  provider_->queue_stop_playback (ClipQuantizeOption::Immediate);
  const auto out = process_audio (position_, kRolling);

  EXPECT_NEAR (out.left[0], 0.5f, 1e-5f);
  EXPECT_NEAR (out.left[44], kHalfGainMidFadeOut, 1e-5f);
  EXPECT_FLOAT_EQ (out.left[kFade], 0.f);
  EXPECT_FLOAT_EQ (out.right[kBlock - 1], 0.f);
  EXPECT_FALSE (provider_->has_active_clip ());
}

// The crossfade from the launch render to the stretched stream keeps the
// level of a constant clip.
TEST_F (
  ClipPlaybackDataProviderTest,
  AudioCrossfadeFromRenderToStretchedStreamKeepsTheLevel)
{
  use_audio_provider ();
  auto * clip = create_audio_clip (kBeat, 0.5f, -0.5f);
  ASSERT_NE (launch_audio (*clip), 0u);
  ASSERT_EQ (fake_engines_.size (), 1u);
  auto * engine = fake_engines_.front ();
  tempo_map_->add_tempo_event (
    units::ticks (480), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

  while (position_ < 11520)
    {
      process_audio (position_, kRolling);
      position_ += kBlock;
    }
  ASSERT_EQ (position_, 11520);
  ASSERT_EQ (engine->reset_count (), 1u);

  // The block lies inside the 10 millisecond crossfade.
  const auto out = process_audio (position_, kRolling);
  for (const auto i : std::views::iota (uint32_t{ 0 }, kBlock))
    {
      EXPECT_NEAR (out.left[i], 0.5f, 1e-5f) << "sample " << i;
      EXPECT_NEAR (out.right[i], -0.5f, 1e-5f) << "sample " << i;
    }
}

// A clip in Source mode keeps repeating its launch render.
TEST_F (ClipPlaybackDataProviderTest, AudioClipInSourceModeKeepsItsLaunchRender)
{
  use_audio_provider ();
  auto * clip = create_ramp_audio_clip (kBeat);
  clip->timebaseProvider ()->setOverride (dsp::Timebase::Absolute);
  ASSERT_EQ (clip->contentWarp ()->mode (), dsp::ContentTimeWarp::Mode::Source);
  ASSERT_NE (launch_audio (*clip), 0u);
  EXPECT_TRUE (fake_engines_.empty ());
  tempo_map_->add_tempo_event (
    units::ticks (480), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

  while (position_ < 14336)
    {
      process_audio (position_, kRolling);
      position_ += kBlock;
    }
  const auto out = process_audio (position_, kRolling);

  EXPECT_NEAR (out.left[0], ramp_sample (14336), 1e-6f);
  EXPECT_GT (
    std::abs (
      ramp_sample (14336) - ramp_sample (live_stream_position (14336, 120.0))),
    0.02f);
}

// A timeline jump returns the player to its launch render, and the player
// starts the stretch engine again at the next tempo step.
TEST_F (
  ClipPlaybackDataProviderTest,
  AudioClipRestartsTheStretcherAfterATimelineJump)
{
  use_audio_provider ();
  auto * clip = create_ramp_audio_clip (kBeat);
  ASSERT_NE (launch_audio (*clip), 0u);
  ASSERT_EQ (fake_engines_.size (), 1u);
  auto * engine = fake_engines_.front ();
  tempo_map_->add_tempo_event (
    units::ticks (480), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

  while (position_ < 14336)
    {
      process_audio (position_, kRolling);
      position_ += kBlock;
    }
  ASSERT_EQ (engine->reset_count (), 1u);

  // The transport jumps back to the timeline start, where the launch
  // render matches the live tempo map again.
  position_ = 0;
  const auto restarted = process_audio (position_, kRolling);
  EXPECT_EQ (engine->reset_count (), 1u);
  EXPECT_NEAR (restarted.left[200], ramp_sample (200), 1e-5f);
  position_ += kBlock;

  while (position_ < 14336)
    {
      process_audio (position_, kRolling);
      position_ += kBlock;
    }
  EXPECT_EQ (engine->reset_count (), 2u);

  const auto out = process_audio (position_, kRolling);
  const auto t = 14336 + 7;
  EXPECT_TRUE (
    ramp_within_one_frame (out.left[7], live_stream_position (t, 120.0)))
    << "sample " << t;
}

// The stretched stream is the same for blocks of 256 and of 1024 frames.
TEST_F (
  ClipPlaybackDataProviderTest,
  StretchedAudioIsTheSameForSmallAndLargeBlocks)
{
  const auto collect = [&] (uint32_t block) {
    reset_project ();
    use_audio_provider ();
    provider_->set_max_block_length (units::samples (block));
    auto * clip = create_ramp_audio_clip (kBeat);
    EXPECT_NE (launch_audio (*clip), 0u);
    // From tick 960 on, which is sample 22050, the tempo halves.
    tempo_map_->add_tempo_event (
      units::ticks (960), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

    constexpr int64_t  kStart = 28672;
    const auto         kEnd = kStart + static_cast<int64_t> (kBlock);
    std::vector<float> result (kBlock);
    while (position_ < kEnd)
      {
        const auto out = process_audio (position_, kRolling, 0, block);
        const auto begin = (std::max) (position_, kStart);
        const auto finish =
          (std::min) (position_ + static_cast<int64_t> (block), kEnd);
        if (begin < finish)
          {
            for (const auto t : std::views::iota (begin, finish))
              {
                result[static_cast<std::size_t> (t - kStart)] =
                  out.left[static_cast<std::size_t> (t - position_)];
              }
          }
        position_ += block;
      }
    return result;
  };

  const auto small = collect (256);
  const auto large = collect (1024);
  ASSERT_EQ (small.size (), kBlock);
  ASSERT_EQ (large.size (), kBlock);
  for (const auto i : std::views::iota (0u, kBlock))
    {
      const auto stream =
        live_stream_position (28672 + static_cast<int64_t> (i), 120.0);
      EXPECT_FLOAT_EQ (small[i], large[i]) << "sample " << i;
      EXPECT_TRUE (ramp_within_one_frame (small[i], stream)) << "sample " << i;
      EXPECT_TRUE (ramp_within_one_frame (large[i], stream)) << "sample " << i;
    }
}

// The engine lookahead is bridged over as many blocks as its budget needs,
// while the launch render keeps playing.
TEST_F (
  ClipPlaybackDataProviderTest,
  AudioClipBridgesTheEngineLookaheadAcrossBlocks)
{
  fake_lead = 3000;
  use_audio_provider ();
  auto * clip = create_ramp_audio_clip (kBeat);
  ASSERT_NE (launch_audio (*clip), 0u);
  ASSERT_EQ (fake_engines_.size (), 1u);
  auto * engine = fake_engines_.front ();
  // From tick 960 on, which is sample 22050, the tempo halves.
  tempo_map_->add_tempo_event (
    units::ticks (960), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

  while (position_ < 22272)
    {
      process_audio (position_, kRolling);
      position_ += kBlock;
    }
  ASSERT_EQ (position_, 22272);
  ASSERT_EQ (engine->reset_count (), 0u);

  const auto first = process_audio (position_, kRolling);
  EXPECT_EQ (engine->reset_count (), 1u);
  for (const auto i : std::views::iota (uint32_t{ 0 }, kBlock))
    {
      EXPECT_NEAR (
        first.left[i], ramp_sample (22272 + static_cast<int64_t> (i)), 1e-6f)
        << "sample " << i;
    }
  position_ += kBlock;

  // The engine has no output yet, so the render plays this block too.
  const auto second = process_audio (position_, kRolling);
  for (const auto i : std::views::iota (uint32_t{ 0 }, kBlock))
    {
      EXPECT_NEAR (
        second.left[i], ramp_sample (22528 + static_cast<int64_t> (i)), 1e-6f)
        << "sample " << i;
    }
  position_ += kBlock;

  while (position_ < 28672)
    {
      process_audio (position_, kRolling);
      position_ += kBlock;
    }
  const auto out = process_audio (position_, kRolling);
  for (const auto i : std::views::iota (uint32_t{ 0 }, kBlock))
    {
      const auto t = 28672 + static_cast<int64_t> (i);
      EXPECT_TRUE (
        ramp_within_one_frame (out.left[i], live_stream_position (t, 120.0)))
        << "sample " << t;
    }
}

// Engine output that the player cannot produce within the bridge budget is
// played as silence, and the later engine output is discarded so that the
// following blocks stay on the live tempo grid.
TEST_F (
  ClipPlaybackDataProviderTest,
  AudioClipRecoversFromAnEngineOutputShortfall)
{
  use_audio_provider ();
  auto * clip = create_ramp_audio_clip (kBeat);
  ASSERT_NE (launch_audio (*clip), 0u);
  ASSERT_EQ (fake_engines_.size (), 1u);
  auto * engine = fake_engines_.front ();
  // From tick 960 on, which is sample 22050, the tempo halves.
  tempo_map_->add_tempo_event (
    units::ticks (960), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

  while (position_ < 28672)
    {
      process_audio (position_, kRolling);
      position_ += kBlock;
    }
  ASSERT_EQ (position_, 28672);
  ASSERT_EQ (engine->reset_count (), 1u);

  // The engine withholds its output for one block.
  engine->set_available_limit (0);
  const auto missing = process_audio (position_, kRolling);
  EXPECT_EQ (missing.left, silence ());
  position_ += kBlock;
  engine->set_available_limit ((std::numeric_limits<std::size_t>::max) ());

  const auto out = process_audio (position_, kRolling);
  for (const auto i : std::views::iota (uint32_t{ 0 }, kBlock))
    {
      const auto t = 28928 + static_cast<int64_t> (i);
      EXPECT_TRUE (
        ramp_within_one_frame (out.left[i], live_stream_position (t, 120.0)))
        << "sample " << t;
      EXPECT_TRUE (
        ramp_within_one_frame (-out.right[i], live_stream_position (t, 120.0)))
        << "sample " << t;
    }
}

}
