// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <iterator>
#include <latch>
#include <numbers>
#include <ranges>
#include <span>
#include <thread>
#include <vector>

#include "utils/audio.h"
#include "utils/exceptions.h"
#include "utils/resampler.h"
#include "utils/views.h"

#include <QtGlobal>

#include "helpers/scoped_env_var.h"

#include <gtest/gtest.h>

namespace zrythm::utils
{

namespace
{

constexpr int    kChannels = 2;
constexpr int    kInputFrames = 44100;
constexpr double kInputRate = 44100.0;
constexpr double kOutputRate = 48000.0;

/** Returns a stereo signal with a different tone in each channel. */
audio::AudioBuffer
make_input (int num_frames, double pitch = 1.0)
{
  audio::AudioBuffer buf (kChannels, num_frames);
  for (const auto channel : std::views::iota (0, kChannels))
    {
      const auto freq = pitch * 110.0 * (channel + 1);
      for (const auto i : std::views::iota (0, num_frames))
        {
          buf.setSample (
            channel, i,
            static_cast<float> (
              0.5 * std::sin (std::numbers::pi * 2.0 * freq * i / kInputRate)));
        }
    }
  return buf;
}

/** Appends the frames of @p part to @p dest. */
void
append_frames (audio::AudioBuffer &dest, const audio::AudioBuffer &part)
{
  const auto old_frames = dest.getNumSamples ();
  dest.setSize (kChannels, old_frames + part.getNumSamples (), true, true, true);
  for (const auto channel : std::views::iota (0, kChannels))
    {
      dest.copyFrom (
        channel, old_frames, part, channel, 0, part.getNumSamples ());
    }
}

/**
 * Resamples @p input in consecutive pieces of @p chunk_frames frames (in
 * one piece when 0) and returns everything process() and flush()
 * produced, concatenated.
 */
audio::AudioBuffer
resample (
  const audio::AudioBuffer &input,
  int                       chunk_frames,
  Resampler::Quality        quality,
  double                    input_rate = kInputRate,
  double                    output_rate = kOutputRate)
{
  Resampler          resampler (input_rate, output_rate, kChannels, quality);
  audio::AudioBuffer out;
  audio::AudioBuffer part;
  audio::AudioBuffer chunk (kChannels, chunk_frames > 0 ? chunk_frames : 0);
  const auto piece = chunk_frames > 0 ? chunk_frames : input.getNumSamples ();
  for (
    const auto start :
    std::views::iota (0, input.getNumSamples ()) | utils::views::stride (piece))
    {
      const auto count = std::min (piece, input.getNumSamples () - start);
      chunk.setSize (kChannels, count, false, false, true);
      for (const auto channel : std::views::iota (0, kChannels))
        {
          chunk.copyFrom (channel, 0, input, channel, start, count);
        }
      resampler.process (chunk, part);
      append_frames (out, part);
    }
  resampler.flush (part);
  append_frames (out, part);
  return out;
}

/** Returns whether both buffers hold the same samples. */
bool
same_frames (const audio::AudioBuffer &lhs, const audio::AudioBuffer &rhs)
{
  if (
    lhs.getNumChannels () != rhs.getNumChannels ()
    || lhs.getNumSamples () != rhs.getNumSamples ())
    {
      return false;
    }
  const auto num_samples = static_cast<size_t> (lhs.getNumSamples ());
  return std::ranges::all_of (
    std::views::iota (0, lhs.getNumChannels ()), [&] (int channel) {
      return std::ranges::equal (
        std::span (lhs.getReadPointer (channel), num_samples),
        std::span (rhs.getReadPointer (channel), num_samples));
    });
}

/**
 * Resamples on several threads at once and returns the number of
 * results that differ from the single-threaded result.
 *
 * @param disturb Whether the first thread resamples a different input
 * than the one its result is compared with.
 */
int
count_parallel_mismatches (Resampler::Quality quality, bool disturb = false)
{
  constexpr int        num_workers = 8;
  constexpr std::array chunk_sizes{ 64, 1000, 4096, 131072 };

  std::vector<audio::AudioBuffer> inputs;
  std::vector<audio::AudioBuffer> expected;
  for (const auto worker : std::views::iota (0, num_workers))
    {
      inputs.push_back (make_input (kInputFrames, 1.0 + 0.25 * worker));
      expected.push_back (resample (inputs.back (), 0, quality));
    }

  std::atomic<int> mismatches{ 0 };
  std::latch       start (1);
  {
    std::vector<std::jthread> workers;
    for (const auto worker : std::views::iota (0, num_workers))
      {
        workers.emplace_back ([&, worker] {
          start.wait ();
          const auto &input =
            (disturb && worker == 0) ? inputs[1] : inputs[worker];
          const auto actual = resample (
            input, chunk_sizes[worker % std::size (chunk_sizes)], quality);
          if (!same_frames (expected[worker], actual))
            {
              mismatches.fetch_add (1);
            }
        });
      }
    start.count_down ();
  }
  return mismatches.load ();
}

} // namespace

// The number of output frames is the input frame count times the rate
// ratio.
TEST (ResamplerTest, OutputFrameCountFollowsTheRates)
{
  struct Rates
  {
    double input;
    double output;
  };
  for (
    const auto &rates : {
      Rates{ .input = 44100, .output = 48000 },
      Rates{ .input = 48000, .output = 44100 },
      Rates{ .input = 44100, .output = 96000 },
      Rates{ .input = 96000, .output = 44100 }
  })
    {
      const auto input = make_input (48000);
      const auto out = resample (
        input, 0, Resampler::Quality::High, rates.input, rates.output);
      EXPECT_NEAR (
        out.getNumSamples (), std::round ((48000 * rates.output) / rates.input),
        1.0);
    }
}

// Feeding the input in pieces gives the same samples as feeding it at
// once.
TEST (ResamplerTest, InputInPiecesMatchesWholeBufferInput)
{
  const auto input = make_input (kInputFrames);
  const auto whole = resample (input, 0, Resampler::Quality::High);
  ASSERT_GT (whole.getNumSamples (), 0);

  for (const auto chunk_frames : { 1, 64, 1000, 4096 })
    {
      EXPECT_TRUE (same_frames (
        whole, resample (input, chunk_frames, Resampler::Quality::High)))
        << "chunk size " << chunk_frames;
    }
}

// flush() returns the frames still held back after the last process().
TEST (ResamplerTest, FlushReturnsTheHeldFrames)
{
  const auto input = make_input (kInputFrames);
  const auto expected_frames =
    std::lround ((kInputFrames * kOutputRate) / kInputRate);

  Resampler resampler (
    kInputRate, kOutputRate, kChannels, Resampler::Quality::High);
  audio::AudioBuffer processed;
  resampler.process (input, processed);
  EXPECT_GT (processed.getNumSamples (), 0);
  EXPECT_LT (processed.getNumSamples (), expected_frames);

  audio::AudioBuffer held;
  resampler.flush (held);
  EXPECT_GT (held.getNumSamples (), 0);
  EXPECT_EQ (
    processed.getNumSamples () + held.getNumSamples (), expected_frames);
}

// Each quality resamples the whole input.
TEST (ResamplerTest, EveryQualityResamplesTheWholeInput)
{
  const auto input = make_input (kInputFrames);
  const auto expected_frames =
    std::lround ((kInputFrames * kOutputRate) / kInputRate);

  for (
    const auto quality :
    { Resampler::Quality::Quick, Resampler::Quality::Low,
      Resampler::Quality::Medium, Resampler::Quality::High,
      Resampler::Quality::VeryHigh })
    {
      const auto out = resample (input, 0, quality);
      EXPECT_EQ (out.getNumSamples (), expected_frames);
      const auto num_samples = static_cast<size_t> (out.getNumSamples ());
      for (const auto channel : std::views::iota (0, out.getNumChannels ()))
        {
          EXPECT_FALSE (
            audio::frames_silent ({ out.getReadPointer (channel), num_samples }));
        }
    }
}

TEST (ResamplerTest, ZeroChannelsIsRefused)
{
  EXPECT_THROW (
    Resampler (kInputRate, kOutputRate, 0, Resampler::Quality::High),
    ZrythmException);
  EXPECT_THROW (
    Resampler (kInputRate, kOutputRate, -1, Resampler::Quality::High),
    ZrythmException);
}

TEST (ResamplerTest, SampleRatesBelowOneAreRefused)
{
  EXPECT_THROW (
    Resampler (0.0, kOutputRate, kChannels, Resampler::Quality::High),
    ZrythmException);
  EXPECT_THROW (
    Resampler (kInputRate, 0.0, kChannels, Resampler::Quality::High),
    ZrythmException);
  EXPECT_THROW (
    Resampler (0.0, 0.0, kChannels, Resampler::Quality::High), ZrythmException);
  EXPECT_THROW (
    Resampler (-kInputRate, -kOutputRate, kChannels, Resampler::Quality::High),
    ZrythmException);
}

// A rate ratio whose output does not fit a buffer is refused, at the
// latest when the first frames are resampled.
TEST (ResamplerTest, ExtremeRateRatioIsRefused)
{
  const auto resample = [] {
    Resampler resampler (1.0e3, 1.0e9, kChannels, Resampler::Quality::Quick);
    audio::AudioBuffer out;
    resampler.process (make_input (4096), out);
  };
  EXPECT_THROW (resample (), ZrythmException);
}

TEST (ResamplerTest, TheSameBufferForInputAndOutputIsRefused)
{
  Resampler resampler (
    kInputRate, kOutputRate, kChannels, Resampler::Quality::High);
  auto input = make_input (kInputFrames);
  EXPECT_THROW (resampler.process (input, input), ZrythmException);
}

TEST (ResamplerTest, InputWithOtherChannelCountIsRefused)
{
  Resampler resampler (
    kInputRate, kOutputRate, kChannels, Resampler::Quality::High);
  audio::AudioBuffer out;
  EXPECT_THROW (
    resampler.process (audio::AudioBuffer (1, kInputFrames), out),
    ZrythmException);
}

TEST (ResamplerTest, NoProcessingAfterFlush)
{
  Resampler resampler (
    kInputRate, kOutputRate, kChannels, Resampler::Quality::High);
  const auto         input = make_input (100);
  audio::AudioBuffer out;
  resampler.process (input, out);
  resampler.flush (out);

  EXPECT_THROW (resampler.process (input, out), ZrythmException);
  EXPECT_THROW (resampler.flush (out), ZrythmException);
}

// Resamplers working at the same time give the same samples as one
// resampler working alone.
TEST (ResamplerTest, ParallelResamplersMatchOneResampler)
{
  EXPECT_EQ (count_parallel_mismatches (Resampler::Quality::High), 0);
  EXPECT_EQ (count_parallel_mismatches (Resampler::Quality::VeryHigh), 0);
}

// A thread that resamples other frames is counted as a mismatch.
TEST (ResamplerTest, ParallelResamplersDetectOtherFrames)
{
  EXPECT_EQ (count_parallel_mismatches (Resampler::Quality::High, true), 1);
}

// The engines without SIMD share state inside soxr: they must give the
// same samples too when several of them work at the same time.
TEST (ResamplerTest, ParallelResamplersMatchOneResamplerWithoutSimd)
{
  test_helpers::ScopedEnvVar no_simd ("SOXR_USE_SIMD");
  qputenv ("SOXR_USE_SIMD", "0");
  ASSERT_EQ (
    Resampler (kInputRate, kOutputRate, kChannels, Resampler::Quality::High)
      .get_engine_name (),
    "cr32");
  ASSERT_EQ (
    Resampler (kInputRate, kOutputRate, kChannels, Resampler::Quality::VeryHigh)
      .get_engine_name (),
    "cr64");

  EXPECT_EQ (count_parallel_mismatches (Resampler::Quality::High), 0);
  EXPECT_EQ (count_parallel_mismatches (Resampler::Quality::VeryHigh), 0);
}

} // namespace zrythm::utils
