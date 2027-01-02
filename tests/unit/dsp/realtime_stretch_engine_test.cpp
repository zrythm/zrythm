// SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <ranges>
#include <stdexcept>
#include <utility>
#include <vector>

#include "dsp/realtime_stretch_engine.h"
#include "dsp/rubberband_realtime_stretch_engine.h"
#include "dsp/timestretch_engine.h"
#include "utils/units.h"

#include "unit/dsp/fake_realtime_stretch_engine.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace zrythm::dsp
{

using testing::ElementsAre;

namespace
{

constexpr double      kStretchSampleRateHz = 44100.0;
constexpr auto        kStretchSampleRate = units::sample_rate (44100);
constexpr std::size_t kChannels = 2;
constexpr std::size_t kMaxBlock = 512;

/**
 * @brief Output of a stereo stream. The right channel is the negative of the
 * left.
 */
struct StreamOutput
{
  std::vector<float> left;
  std::vector<float> right;
};

/**
 * @brief Runs a stereo stream through @p engine.
 *
 * Feeds @p frames frames in blocks of @p block frames and retrieves all
 * output after every block. @p sample_at returns the left sample of frame
 * @p frame.
 */
template <typename SampleAt>
StreamOutput
run_stream (
  IRealtimeStretchEngine &engine,
  std::int64_t            frames,
  std::size_t             block,
  SampleAt              &&sample_at)
{
  std::vector<float>                         input_left (block);
  std::vector<float>                         input_right (block);
  std::vector<float>                         output_left (block);
  std::vector<float>                         output_right (block);
  const std::array<const float *, kChannels> input{
    input_left.data (), input_right.data ()
  };
  const std::array<float *, kChannels> output{
    output_left.data (), output_right.data ()
  };
  StreamOutput result;
  for (std::int64_t fed = 0; fed < frames;)
    {
      const auto count = static_cast<std::size_t> (std::min<std::int64_t> (
        static_cast<std::int64_t> (block), frames - fed));
      for (const auto i : std::views::iota (std::size_t{ 0 }, count))
        {
          input_left[i] = sample_at (fed + static_cast<std::int64_t> (i));
          input_right[i] = -input_left[i];
        }
      engine.process (input, count);
      while (engine.available () > 0)
        {
          const auto got =
            engine.retrieve (output, (std::min) (engine.available (), block));
          if (got == 0)
            break;
          result.left.append_range (output_left | std::views::take (got));
          result.right.append_range (output_right | std::views::take (got));
        }
      fed += static_cast<std::int64_t> (count);
    }
  return result;
}

/**
 * @brief Feeds @p frames silent frames in blocks of @p block frames and
 * returns the number of output frames retrieved.
 */
std::size_t
run_silence (
  IRealtimeStretchEngine &engine,
  std::int64_t            frames,
  std::size_t             block)
{
  std::vector<float>                         zeros (block, 0.f);
  const std::array<const float *, kChannels> input{
    zeros.data (), zeros.data ()
  };
  std::vector<float>                   output_left (block);
  std::vector<float>                   output_right (block);
  const std::array<float *, kChannels> output{
    output_left.data (), output_right.data ()
  };
  std::size_t retrieved = 0;
  for (std::int64_t fed = 0; fed < frames;)
    {
      const auto count = static_cast<std::size_t> (std::min<std::int64_t> (
        static_cast<std::int64_t> (block), frames - fed));
      engine.process (input, count);
      while (engine.available () > 0)
        {
          const auto got =
            engine.retrieve (output, (std::min) (engine.available (), block));
          if (got == 0)
            break;
          retrieved += got;
        }
      fed += static_cast<std::int64_t> (count);
    }
  return retrieved;
}

/**
 * @brief Returns the input frame of the peak of @p output and the peak
 * value.
 */
std::pair<std::int64_t, float>
find_peak (const std::vector<float> &output, std::int64_t from, std::int64_t to)
{
  float        peak = 0.f;
  std::int64_t peak_frame = from;
  for (
    const auto frame : std::views::iota (
      std::max<std::int64_t> (0, from),
      std::min<std::int64_t> (static_cast<std::int64_t> (output.size ()), to)))
    {
      const auto value = std::abs (output[static_cast<std::size_t> (frame)]);
      if (value > peak)
        {
          peak = value;
          peak_frame = frame;
        }
    }
  return { peak_frame, peak };
}

/**
 * @brief Returns a click train: a Hann-windowed burst of a 2 kHz sine every
 * 4000 frames.
 */
std::vector<float>
make_click_train (std::int64_t frames)
{
  constexpr std::int64_t kClickPeriod = 4000;
  constexpr std::int64_t kClickLength = 88;
  std::vector<float>     clicks (static_cast<std::size_t> (frames), 0.f);
  for (
    std::int64_t start = kClickPeriod;
    start + kClickLength < frames - kClickPeriod; start += kClickPeriod)
    {
      for (const auto i : std::views::iota (std::int64_t{ 0 }, kClickLength))
        {
          const double window =
            0.5
            - 0.5
                * std::cos (
                  2.0 * std::numbers::pi * static_cast<double> (i)
                  / static_cast<double> (kClickLength));
          clicks[static_cast<std::size_t> (start + i)] = static_cast<float> (
            window
            * std::sin (
              2.0 * std::numbers::pi * 2000.0 * static_cast<double> (i)
              / kStretchSampleRateHz));
        }
    }
  return clicks;
}

} // namespace

// ========== Factory ==========

TEST (RealtimeStretchEngineFactoryTest, RejectsNonPositiveShape)
{
  const StretchOptions options;
  EXPECT_THROW (
    (void) create_realtime_stretch_engine (
      options, units::sample_rate (0), kChannels, kMaxBlock),
    std::invalid_argument);
  EXPECT_THROW (
    (void) create_realtime_stretch_engine (
      options, kStretchSampleRate, 0, kMaxBlock),
    std::invalid_argument);
  EXPECT_THROW (
    (void) create_realtime_stretch_engine (
      options, kStretchSampleRate, kChannels, 0),
    std::invalid_argument);
}

TEST (RealtimeStretchEngineFactoryTest, RejectsTheRepitchAlgorithm)
{
  const StretchOptions repitch{
    .algorithm = StretchOptions::Algorithm::Repitch
  };
  EXPECT_THROW (
    (void) create_realtime_stretch_engine (
      repitch, kStretchSampleRate, kChannels, kMaxBlock),
    std::runtime_error);
}

TEST (RealtimeStretchEngineFactoryTest, CreatesAnEngineWithTheRequestedShape)
{
  auto engine = create_realtime_stretch_engine (
    StretchOptions{}, kStretchSampleRate, kChannels, kMaxBlock);
  ASSERT_NE (engine, nullptr);
  EXPECT_EQ (engine->channels (), kChannels);
  EXPECT_EQ (engine->max_frames_per_process (), kMaxBlock);
  // The start padding is hidden: no output before the first input.
  EXPECT_EQ (engine->available (), 0u);
}

TEST (RubberBandRealtimeStretchEngineTest, RejectsNonPositiveShape)
{
  const StretchOptions options;
  EXPECT_THROW (
    RubberBandRealtimeStretchEngine (
      options, units::sample_rate (0), kChannels, kMaxBlock),
    std::invalid_argument);
  EXPECT_THROW (
    RubberBandRealtimeStretchEngine (options, kStretchSampleRate, 0, kMaxBlock),
    std::invalid_argument);
  EXPECT_THROW (
    RubberBandRealtimeStretchEngine (options, kStretchSampleRate, kChannels, 0),
    std::invalid_argument);
}

TEST (
  RubberBandRealtimeStretchEngineTest,
  RejectsAMaximumProcessSizeAboveTheLimit)
{
  const StretchOptions options;
  EXPECT_THROW (
    RubberBandRealtimeStretchEngine (
      options, kStretchSampleRate, kChannels,
      (std::numeric_limits<std::size_t>::max) ()),
    std::invalid_argument);
}

TEST (RubberBandRealtimeStretchEngineTest, RejectsTheRepitchAlgorithm)
{
  const StretchOptions repitch{
    .algorithm = StretchOptions::Algorithm::Repitch
  };
  EXPECT_THROW (
    RubberBandRealtimeStretchEngine (
      repitch, kStretchSampleRate, kChannels, kMaxBlock),
    std::invalid_argument);
}

// ========== Analysis window ==========

// The engine always runs with the short analysis window: the window of the
// options does not change its output.
TEST (RubberBandRealtimeStretchEngineTest, WindowOptionDoesNotChangeTheOutput)
{
  const auto clicks = make_click_train (44100);
  const auto run = [&clicks] (StretchOptions::Window window) {
    const StretchOptions options{ .window = window };
    auto                 engine = create_realtime_stretch_engine (
      options, kStretchSampleRate, kChannels, kMaxBlock);
    engine->set_time_ratio (1.2);
    engine->reset ();
    return run_stream (
      *engine, static_cast<std::int64_t> (clicks.size ()), kMaxBlock,
      [&clicks] (std::int64_t frame) {
        return clicks[static_cast<std::size_t> (frame)];
      });
  };
  const auto standard = run (StretchOptions::Window::Standard);
  const auto short_window = run (StretchOptions::Window::Short);
  EXPECT_FALSE (standard.left.empty ());
  EXPECT_EQ (standard.left, short_window.left);
  EXPECT_EQ (standard.right, short_window.right);
}

// ========== Stream alignment and count ==========

// Output frame k plays input frame k / ratio within one hop of the engine, at
// ratio 1 and away from it.
TEST (RealTimeStretchEngineTest, OutputFollowsTheInputAtRatio)
{
  constexpr std::int64_t kFrames = 44100;
  constexpr std::int64_t kImpulseFrame = 4000;
  constexpr std::int64_t kAlignmentTolerance = 128;

  for (const auto ratio : { 0.857, 1.0, 1.2 })
    {
      SCOPED_TRACE (ratio);
      auto engine = create_realtime_stretch_engine (
        StretchOptions{}, kStretchSampleRate, kChannels, kMaxBlock);
      engine->set_time_ratio (ratio);
      engine->reset ();
      const auto output = run_stream (
        *engine, kFrames, kMaxBlock, [&] (std::int64_t frame) -> float {
          return frame == kImpulseFrame ? 1.f : 0.f;
        });
      const auto expected = static_cast<std::int64_t> (
        std::llround (static_cast<double> (kImpulseFrame) * ratio));
      const auto [peak_frame, peak] =
        find_peak (output.left, expected - 400, expected + 400);
      EXPECT_GT (peak, 0.1f);
      EXPECT_LE (std::abs (peak_frame - expected), kAlignmentTolerance)
        << "the impulse lies at output frame " << peak_frame << " instead of "
        << expected;
    }
}

// The output count tracks ratio x input within the engine's lookahead and
// does not drift: over 10 s the deviation stays within 4096 frames, and the
// second half stays within 1024 frames of half the expected count.
TEST (RealTimeStretchEngineTest, ConstantRatioOutputCountDoesNotDrift)
{
  constexpr std::int64_t kHalfFrames = 220500; // 5 s
  constexpr std::int64_t kLagTolerance = 4096;
  constexpr std::int64_t kHalfTolerance = 1024;

  for (const auto ratio : { 0.857, 1.0, 1.2 })
    {
      SCOPED_TRACE (ratio);
      auto engine = create_realtime_stretch_engine (
        StretchOptions{}, kStretchSampleRate, kChannels, kMaxBlock);
      engine->set_time_ratio (ratio);
      engine->reset ();
      const auto first_half = static_cast<std::int64_t> (
        run_silence (*engine, kHalfFrames, kMaxBlock));
      const auto second_half = static_cast<std::int64_t> (
        run_silence (*engine, kHalfFrames, kMaxBlock));
      const auto expected_half = static_cast<std::int64_t> (
        std::llround (static_cast<double> (kHalfFrames) * ratio));
      const auto total_expected = 2 * expected_half;
      EXPECT_LE (
        std::abs (first_half + second_half - total_expected), kLagTolerance)
        << "the output count is " << (first_half + second_half) << " against "
        << total_expected;
      EXPECT_LE (std::abs (second_half - expected_half), kHalfTolerance)
        << "the second half returned " << second_half << " frames against "
        << expected_half;
    }
}

// With a ratio change on every block the output count follows the sum of the
// ratios and does not drift: over 16 s the deviation stays within 4096
// frames, and the two halves deviate by the same amount within 1024 frames.
TEST (RealTimeStretchEngineTest, ChangedRatioOutputCountDoesNotDrift)
{
  constexpr std::size_t kHalfBlocks = 689; // about 8 s
  constexpr double      kLowRatio = 0.857;
  constexpr double      kHighRatio = 1.2;
  constexpr double      kPeriodBlocks =
    8.0 * kStretchSampleRateHz / static_cast<double> (kMaxBlock);
  constexpr double kLagTolerance = 4096.0;
  constexpr double kHalfTolerance = 1024.0;

  auto engine = create_realtime_stretch_engine (
    StretchOptions{}, kStretchSampleRate, kChannels, kMaxBlock);
  std::vector<float>                         zeros (kMaxBlock, 0.f);
  const std::array<const float *, kChannels> input{
    zeros.data (), zeros.data ()
  };
  std::vector<float>                   output_left (kMaxBlock);
  std::vector<float>                   output_right (kMaxBlock);
  const std::array<float *, kChannels> output{
    output_left.data (), output_right.data ()
  };

  double       deviation = 0.0;
  double       expected = 0.0;
  double       half_deviation = 0.0;
  const double mid = 0.5 * (kLowRatio + kHighRatio);
  const double amplitude = 0.5 * (kHighRatio - kLowRatio);
  auto         run = [&] (std::size_t first_block, std::size_t blocks) {
    for (const auto block : std::views::iota (first_block, first_block + blocks))
      {
        const auto ratio =
          mid
          - amplitude
              * std::sin (
                2.0 * std::numbers::pi * static_cast<double> (block)
                / kPeriodBlocks);
        engine->set_time_ratio (ratio);
        engine->process (input, kMaxBlock);
        while (engine->available () > 0)
          {
            const auto got = engine->retrieve (
              output, (std::min) (engine->available (), kMaxBlock));
            if (got == 0)
              break;
            deviation += static_cast<double> (got);
          }
        expected += ratio * static_cast<double> (kMaxBlock);
      }
  };

  run (0, kHalfBlocks);
  half_deviation = deviation - expected;
  run (kHalfBlocks, kHalfBlocks);

  EXPECT_LE (std::abs (deviation - expected), kLagTolerance);
  EXPECT_LE (std::abs ((deviation - expected) - half_deviation), kHalfTolerance)
    << "the deviation changes from " << half_deviation << " to "
    << (deviation - expected) << " frames";
}

// Reset restarts the input at frame 0 and keeps the time ratio: an impulse
// after a reset lands at its planned output frame again.
TEST (RealTimeStretchEngineTest, ResetRealignsTheOutputAndKeepsTheRatio)
{
  constexpr double       kRatio = 0.857;
  constexpr std::int64_t kFrames = 44100;
  constexpr std::int64_t kSecondImpulse = 3000;
  constexpr std::int64_t kAlignmentTolerance = 128;

  auto engine = create_realtime_stretch_engine (
    StretchOptions{}, kStretchSampleRate, kChannels, kMaxBlock);
  engine->set_time_ratio (kRatio);
  engine->reset ();
  const auto before_reset = run_stream (
    *engine, kFrames / 2, kMaxBlock,
    [&] (std::int64_t frame) -> float { return frame == 2000 ? 1.f : 0.f; });
  EXPECT_GT (
    find_peak (
      before_reset.left, 0, static_cast<std::int64_t> (before_reset.left.size ()))
      .second,
    0.1f);

  engine->reset ();
  const auto after_reset =
    run_stream (*engine, kFrames, kMaxBlock, [&] (std::int64_t frame) -> float {
      return frame == kSecondImpulse ? 1.f : 0.f;
    });
  const auto expected = static_cast<std::int64_t> (
    std::llround (static_cast<double> (kSecondImpulse) * kRatio));
  const auto [peak_frame, peak] =
    find_peak (after_reset.left, expected - 400, expected + 400);
  EXPECT_GT (peak, 0.1f);
  EXPECT_LE (std::abs (peak_frame - expected), kAlignmentTolerance)
    << "the impulse lies at output frame " << peak_frame << " instead of "
    << expected;
}

// Every supported algorithm runs the real-time engine: the impulse lands on
// its planned output frame when the ratio drops to 0.25 after a reset.
TEST (RealTimeStretchEngineTest, StartAlignmentSurvivesALowRatioForEveryAlgorithm)
{
  constexpr double       kRatio = 0.25;
  constexpr std::int64_t kFrames = 44100;
  constexpr std::int64_t kImpulseFrame = 4000;
  constexpr std::int64_t kAlignmentTolerance = 128;

  for (
    const auto algorithm :
    { StretchOptions::Algorithm::Beats, StretchOptions::Algorithm::Monophonic,
      StretchOptions::Algorithm::Polyphonic })
    {
      SCOPED_TRACE (static_cast<int> (algorithm));
      auto engine = create_realtime_stretch_engine (
        StretchOptions{ .algorithm = algorithm }, kStretchSampleRate, kChannels,
        kMaxBlock);
      engine->reset ();
      engine->set_time_ratio (kRatio);
      const auto output = run_stream (
        *engine, kFrames, kMaxBlock, [&] (std::int64_t frame) -> float {
          return frame == kImpulseFrame ? 1.f : 0.f;
        });
      const auto expected = static_cast<std::int64_t> (
        std::llround (static_cast<double> (kImpulseFrame) * kRatio));
      const auto [peak_frame, peak] =
        find_peak (output.left, expected - 400, expected + 400);
      EXPECT_GT (peak, 0.02f);
      EXPECT_LE (std::abs (peak_frame - expected), kAlignmentTolerance)
        << "the impulse lies at output frame " << peak_frame << " instead of "
        << expected;
    }
}

// ========== Click placement ==========

// At a constant ratio every click of the train lands within 128 output frames
// of its planned position.
TEST (RealTimeStretchEngineTest, ClicksLandOnPlanAtConstantRatio)
{
  constexpr std::int64_t kFrames = 441000; // 10 s
  constexpr double       kRatio = 0.857;
  constexpr std::int64_t kClickPeriod = 4000;
  constexpr std::int64_t kClickLength = 88;
  constexpr std::int64_t kTolerance = 128;

  const auto clicks = make_click_train (kFrames);
  auto       engine = create_realtime_stretch_engine (
    StretchOptions{}, kStretchSampleRate, kChannels, kMaxBlock);
  engine->set_time_ratio (kRatio);
  engine->reset ();
  const auto output =
    run_stream (*engine, kFrames, kMaxBlock, [&] (std::int64_t frame) -> float {
      return clicks[static_cast<std::size_t> (frame)];
    });

  int tested = 0;
  for (
    std::int64_t start = kClickPeriod;
    start + kClickLength < kFrames - kClickPeriod; start += kClickPeriod)
    {
      const auto centre = start + kClickLength / 2;
      const auto planned = static_cast<std::int64_t> (
        std::llround (static_cast<double> (centre) * kRatio));
      if (planned + 200 >= static_cast<std::int64_t> (output.left.size ()))
        break;
      const auto [peak_frame, peak] =
        find_peak (output.left, planned - 200, planned + 200);
      EXPECT_GT (peak, 0.1f);
      EXPECT_LE (std::abs (peak_frame - planned), kTolerance)
        << "the click at input frame " << centre << " lies at output frame "
        << peak_frame << " instead of " << planned;
      ++tested;
    }
  EXPECT_GT (tested, 90);
}

// With the ratio changed on every block, every click of the train lands
// within 320 output frames of the position the block ratios give it, and the
// mean error of the first and the second half agree within 64 frames.
TEST (RealTimeStretchEngineTest, ClicksLandOnPlanWhileTheRatioChanges)
{
  constexpr std::int64_t kFrames = 44100 * 16;
  constexpr std::int64_t kClickPeriod = 4000;
  constexpr std::int64_t kClickLength = 88;
  constexpr std::int64_t kTolerance = 320;
  constexpr double       kLowRatio = 0.857;
  constexpr double       kHighRatio = 1.2;
  constexpr double       kPeriodBlocks =
    8.0 * kStretchSampleRateHz / static_cast<double> (kMaxBlock);
  constexpr double kMeanTolerance = 64.0;

  const double mid = 0.5 * (kLowRatio + kHighRatio);
  const double amplitude = 0.5 * (kHighRatio - kLowRatio);
  // Planned output frame of every input frame integrated block by block.
  std::vector<double> plan (static_cast<std::size_t> (kFrames) + 1, 0.0);
  for (
    std::int64_t block = 0;
    block * static_cast<std::int64_t> (kMaxBlock) < kFrames; ++block)
    {
      const auto ratio =
        mid
        - amplitude
            * std::sin (
              2.0 * std::numbers::pi * static_cast<double> (block)
              / kPeriodBlocks);
      const auto start = block * static_cast<std::int64_t> (kMaxBlock);
      const auto count = static_cast<std::size_t> (std::min<std::int64_t> (
        static_cast<std::int64_t> (kMaxBlock), kFrames - start));
      for (const auto i : std::views::iota (std::size_t{ 0 }, count))
        plan[static_cast<std::size_t> (start) + i + 1] =
          plan[static_cast<std::size_t> (start) + i] + ratio;
    }

  const auto clicks = make_click_train (kFrames);
  auto       engine = create_realtime_stretch_engine (
    StretchOptions{}, kStretchSampleRate, kChannels, kMaxBlock);
  std::vector<float>                         input_left (kMaxBlock);
  std::vector<float>                         input_right (kMaxBlock);
  const std::array<const float *, kChannels> input{
    input_left.data (), input_right.data ()
  };
  std::vector<float>                   output_left (kMaxBlock);
  std::vector<float>                   output_right (kMaxBlock);
  const std::array<float *, kChannels> output{
    output_left.data (), output_right.data ()
  };
  std::vector<float> rendered;
  for (
    std::int64_t block = 0;
    block * static_cast<std::int64_t> (kMaxBlock) < kFrames; ++block)
    {
      const auto ratio =
        mid
        - amplitude
            * std::sin (
              2.0 * std::numbers::pi * static_cast<double> (block)
              / kPeriodBlocks);
      engine->set_time_ratio (ratio);
      const auto start = block * static_cast<std::int64_t> (kMaxBlock);
      const auto count = static_cast<std::size_t> (std::min<std::int64_t> (
        static_cast<std::int64_t> (kMaxBlock), kFrames - start));
      for (const auto i : std::views::iota (std::size_t{ 0 }, count))
        {
          input_left[i] = clicks[static_cast<std::size_t> (start) + i];
          input_right[i] = -input_left[i];
        }
      engine->process (input, count);
      while (engine->available () > 0)
        {
          const auto got = engine->retrieve (
            output, (std::min) (engine->available (), kMaxBlock));
          if (got == 0)
            break;
          rendered.append_range (output_left | std::views::take (got));
        }
    }

  double first_half_error = 0.0;
  double second_half_error = 0.0;
  int    first_half_count = 0;
  int    second_half_count = 0;
  int    tested = 0;
  for (
    std::int64_t start = kClickPeriod;
    start + kClickLength < kFrames - kClickPeriod; start += kClickPeriod)
    {
      const auto centre = start + kClickLength / 2;
      const auto planned = static_cast<std::int64_t> (
        std::llround (plan[static_cast<std::size_t> (centre)]));
      if (planned + 400 >= static_cast<std::int64_t> (rendered.size ()))
        break;
      const auto [peak_frame, peak] =
        find_peak (rendered, planned - 400, planned + 400);
      EXPECT_GT (peak, 0.1f);
      EXPECT_LE (std::abs (peak_frame - planned), kTolerance)
        << "the click at input frame " << centre << " lies at output frame "
        << peak_frame << " instead of " << planned;
      const auto error = static_cast<double> (peak_frame - planned);
      if (centre < kFrames / 2)
        {
          first_half_error += error;
          ++first_half_count;
        }
      else
        {
          second_half_error += error;
          ++second_half_count;
        }
      ++tested;
    }
  ASSERT_GT (tested, 150);
  const double first_mean = first_half_error / first_half_count;
  const double second_mean = second_half_error / second_half_count;
  EXPECT_LE (std::abs (first_mean - second_mean), kMeanTolerance)
    << "the mean error changes from " << first_mean << " to " << second_mean
    << " frames";
}

// ========== The fake engine ==========

TEST (FakeRealtimeStretchEngineTest, OutputRepeatsEachFrameTwiceAtDoubleRatio)
{
  FakeRealtimeStretchEngine engine (2, 8);
  engine.set_time_ratio (2.0);
  const std::array<float, 4>         left{ 1.f, 2.f, 3.f, 4.f };
  const std::array<float, 4>         right{ -1.f, -2.f, -3.f, -4.f };
  const std::array<const float *, 2> input{ left.data (), right.data () };
  engine.process (input, 4);

  ASSERT_EQ (engine.available (), 8u);
  std::array<float, 8>         out_left{};
  std::array<float, 8>         out_right{};
  const std::array<float *, 2> output{ out_left.data (), out_right.data () };
  ASSERT_EQ (engine.retrieve (output, 8), 8u);
  EXPECT_THAT (out_left, ElementsAre (1.f, 1.f, 2.f, 2.f, 3.f, 3.f, 4.f, 4.f));
  EXPECT_THAT (
    out_right, ElementsAre (-1.f, -1.f, -2.f, -2.f, -3.f, -3.f, -4.f, -4.f));
  EXPECT_EQ (engine.frames_fed (), 4u);
  EXPECT_EQ (engine.largest_process (), 4u);
  EXPECT_DOUBLE_EQ (engine.time_ratio (), 2.0);
  EXPECT_EQ (engine.reset_count (), 0u);

  engine.reset ();
  EXPECT_EQ (engine.reset_count (), 1u);
  EXPECT_EQ (engine.frames_fed (), 0u);
  EXPECT_EQ (engine.available (), 0u);
  EXPECT_DOUBLE_EQ (engine.time_ratio (), 2.0);
}

TEST (FakeRealtimeStretchEngineTest, OutputCountIsTheRoundedRatioTimesInput)
{
  FakeRealtimeStretchEngine engine (2, 16);
  engine.set_time_ratio (0.5);
  const std::array<float, 6> left{ 1.f, 2.f, 3.f, 4.f, 5.f, 6.f };
  const std::array<float, 6> right{ -1.f, -2.f, -3.f, -4.f, -5.f, -6.f };
  const std::array<const float *, 2> input{ left.data (), right.data () };
  engine.process (input, 6);

  // Every second input frame is kept.
  ASSERT_EQ (engine.available (), 3u);
  std::array<float, 3>         out_left{};
  std::array<float, 3>         out_right{};
  const std::array<float *, 2> output{ out_left.data (), out_right.data () };
  ASSERT_EQ (engine.retrieve (output, 3), 3u);
  EXPECT_THAT (out_left, ElementsAre (1.f, 3.f, 5.f));
}

TEST (FakeRealtimeStretchEngineTest, LeadWithholdsTheOutputUntilProduced)
{
  FakeRealtimeStretchEngine          engine (2, 8, /*lead=*/4);
  const std::array<float, 2>         left{ 1.f, 2.f };
  const std::array<float, 2>         right{ -1.f, -2.f };
  const std::array<const float *, 2> input{ left.data (), right.data () };
  std::array<float, 4>               out_left{};
  std::array<float, 4>               out_right{};
  const std::array<float *, 2> output{ out_left.data (), out_right.data () };

  engine.process (input, 2);
  EXPECT_EQ (engine.available (), 0u);

  engine.process (input, 2);
  ASSERT_EQ (engine.available (), 4u);
  ASSERT_EQ (engine.retrieve (output, 4), 4u);
  EXPECT_THAT (out_left, ElementsAre (1.f, 2.f, 1.f, 2.f));
}

} // namespace zrythm::dsp
