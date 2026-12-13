// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

#include "dsp/audio_block_codec.h"

#include <gtest/gtest.h>

namespace zrythm::dsp
{

namespace
{

void
expect_bit_exact (
  const std::vector<float> &expected,
  const std::vector<float> &actual)
{
  ASSERT_EQ (actual.size (), expected.size ());
  for (size_t i = 0; i < expected.size (); ++i)
    {
      EXPECT_EQ (
        std::bit_cast<uint32_t> (actual[i]),
        std::bit_cast<uint32_t> (expected[i]))
        << "mismatch at sample index " << i;
    }
}

} // namespace

TEST (AudioBlockCodecTest, RoundTripsSilenceBitExact)
{
  const AudioBlockFormat format{
    .channels = 2,
    .sample_rate = 48000,
    .frame_count = 4096,
  };
  const std::vector<float> samples (
    static_cast<size_t> (format.channels) * format.frame_count, 0.0f);

  const auto encoded = compress_audio_block_wavpack (samples, format);
  ASSERT_TRUE (encoded.has_value ()) << encoded.error ();
  EXPECT_LT (encoded->size (), samples.size () * sizeof (float));

  const auto decoded = decompress_audio_block_wavpack (*encoded, format);
  ASSERT_TRUE (decoded.has_value ()) << decoded.error ();
  expect_bit_exact (samples, *decoded);
}

TEST (AudioBlockCodecTest, RoundTripsIntegerSourcedSamplesBitExact)
{
  const AudioBlockFormat format{
    .channels = 2,
    .sample_rate = 44100,
    .frame_count = 8192,
  };
  std::vector<float> samples (
    static_cast<size_t> (format.channels) * format.frame_count);
  constexpr float kScale = 1.0f / 8388608.0f;
  for (uint32_t frame = 0; frame < format.frame_count; ++frame)
    {
      const auto phase =
        2.0 * std::numbers::pi * 440.0 * static_cast<double> (frame) / 44100.0;
      const auto q_left =
        static_cast<int32_t> (std::lround (std::sin (phase) * 8000000.0));
      const auto q_right =
        static_cast<int32_t> (std::lround (std::cos (phase) * 8000000.0));
      samples[frame] = static_cast<float> (q_left) * kScale;
      samples[format.frame_count + frame] =
        static_cast<float> (q_right) * kScale;
    }

  const auto encoded = compress_audio_block_wavpack (samples, format);
  ASSERT_TRUE (encoded.has_value ()) << encoded.error ();
  EXPECT_LT (encoded->size (), samples.size () * sizeof (float));

  const auto decoded = decompress_audio_block_wavpack (*encoded, format);
  ASSERT_TRUE (decoded.has_value ()) << decoded.error ();
  expect_bit_exact (samples, *decoded);
}

TEST (AudioBlockCodecTest, RoundTripsFullMantissaAndSpecialFiniteFloatsBitExact)
{
  const AudioBlockFormat format{
    .channels = 2,
    .sample_rate = 48000,
    .frame_count = 4096,
  };
  std::vector<float> samples (
    static_cast<size_t> (format.channels) * format.frame_count);
  for (uint32_t frame = 0; frame < format.frame_count; ++frame)
    {
      const auto phase =
        2.0 * std::numbers::pi * 220.0 * static_cast<double> (frame) / 48000.0;
      samples[frame] = static_cast<float> (std::sin (phase) * 0.500593);
      samples[format.frame_count + frame] =
        static_cast<float> (std::sin (phase * 1.5) * 2.75);
    }
  // Exercise signed zero, subnormal, and out-of-unit-range finite bit patterns.
  samples[0] = 0.0f;
  samples[1] = -0.0f;
  samples[2] = std::bit_cast<float> (uint32_t{ 0x00000001U });
  samples[3] = std::bit_cast<float> (uint32_t{ 0x80000001U });
  samples[4] = -3.75f;
  samples[5] = 12.125f;

  const auto encoded = compress_audio_block_wavpack (samples, format);
  ASSERT_TRUE (encoded.has_value ()) << encoded.error ();

  const auto decoded = decompress_audio_block_wavpack (*encoded, format);
  ASSERT_TRUE (decoded.has_value ()) << decoded.error ();
  expect_bit_exact (samples, *decoded);
}

TEST (AudioBlockCodecTest, RoundTripsSmallBlocksAroundMinimumBlockSize)
{
  for (const uint32_t frames : { 1U, 7U, 15U, 16U, 17U })
    {
      const AudioBlockFormat format{
        .channels = 2,
        .sample_rate = 48000,
        .frame_count = frames,
      };
      std::vector<float> samples (
        static_cast<size_t> (format.channels) * frames);
      for (size_t i = 0; i < samples.size (); ++i)
        {
          samples[i] = static_cast<float> (i) * 0.03125f - 0.5f;
        }

      const auto encoded = compress_audio_block_wavpack (samples, format);
      ASSERT_TRUE (encoded.has_value ())
        << "frames=" << frames << ": " << encoded.error ();

      const auto decoded = decompress_audio_block_wavpack (*encoded, format);
      ASSERT_TRUE (decoded.has_value ())
        << "frames=" << frames << ": " << decoded.error ();
      expect_bit_exact (samples, *decoded);
    }
}

TEST (AudioBlockCodecTest, RoundTripsMultiFrameMonoBlockBitExact)
{
  // A 1 MiB mono float32 block has 262144 frames, spanning two WavPack blocks.
  const AudioBlockFormat format{
    .channels = 1,
    .sample_rate = 48000,
    .frame_count = 262144,
  };
  std::vector<float> samples (format.frame_count);
  for (uint32_t frame = 0; frame < format.frame_count; ++frame)
    {
      samples[frame] = static_cast<float> (
        std::sin (2.0 * std::numbers::pi * 110.0 * frame / 48000.0) * 0.5);
    }

  const auto encoded = compress_audio_block_wavpack (samples, format);
  ASSERT_TRUE (encoded.has_value ()) << encoded.error ();
  EXPECT_LT (encoded->size (), samples.size () * sizeof (float));

  const auto decoded = decompress_audio_block_wavpack (*encoded, format);
  ASSERT_TRUE (decoded.has_value ()) << decoded.error ();
  expect_bit_exact (samples, *decoded);
}

TEST (AudioBlockCodecTest, RoundTripsMultichannelBlockBitExact)
{
  const AudioBlockFormat format{
    .channels = 4,
    .sample_rate = 96000,
    .frame_count = 2048,
  };
  std::vector<float> samples (
    static_cast<size_t> (format.channels) * format.frame_count);
  for (uint16_t ch = 0; ch < format.channels; ++ch)
    {
      for (uint32_t frame = 0; frame < format.frame_count; ++frame)
        {
          const auto freq = 100.0 * static_cast<double> (ch + 1);
          samples[static_cast<size_t> (ch) * format.frame_count + frame] =
            static_cast<float> (
              std::sin (2.0 * std::numbers::pi * freq * frame / 96000.0) * 0.25);
        }
    }

  const auto encoded = compress_audio_block_wavpack (samples, format);
  ASSERT_TRUE (encoded.has_value ()) << encoded.error ();
  EXPECT_LT (encoded->size (), samples.size () * sizeof (float));

  const auto decoded = decompress_audio_block_wavpack (*encoded, format);
  ASSERT_TRUE (decoded.has_value ()) << decoded.error ();
  expect_bit_exact (samples, *decoded);
}

TEST (AudioBlockCodecTest, RejectsInvalidInputs)
{
  const std::vector<float> valid_samples (128, 0.0f);
  EXPECT_FALSE (
    compress_audio_block_wavpack (
      valid_samples,
      AudioBlockFormat{ .channels = 0, .sample_rate = 48000, .frame_count = 64 })
      .has_value ());
  EXPECT_FALSE (
    compress_audio_block_wavpack (
      valid_samples,
      AudioBlockFormat{ .channels = 2, .sample_rate = 0, .frame_count = 64 })
      .has_value ());
  EXPECT_FALSE (
    compress_audio_block_wavpack (
      valid_samples,
      AudioBlockFormat{ .channels = 2, .sample_rate = 48000, .frame_count = 0 })
      .has_value ());
  EXPECT_FALSE (
    compress_audio_block_wavpack (
      valid_samples,
      AudioBlockFormat{ .channels = 2, .sample_rate = 48000, .frame_count = 63 })
      .has_value ());

  const std::vector<unsigned char> empty;
  EXPECT_FALSE (
    decompress_audio_block_wavpack (
      empty,
      AudioBlockFormat{ .channels = 2, .sample_rate = 48000, .frame_count = 64 })
      .has_value ());
}

TEST (AudioBlockCodecTest, RejectsCorruptTruncatedAndTrailingPayloads)
{
  const AudioBlockFormat format{
    .channels = 2,
    .sample_rate = 48000,
    .frame_count = 1024,
  };
  std::vector<float> samples (
    static_cast<size_t> (format.channels) * format.frame_count);
  for (size_t i = 0; i < samples.size (); ++i)
    {
      samples[i] =
        static_cast<float> (std::sin (static_cast<double> (i) * 0.05) * 0.5);
    }

  const auto encoded = compress_audio_block_wavpack (samples, format);
  ASSERT_TRUE (encoded.has_value ()) << encoded.error ();
  ASSERT_GT (encoded->size (), 40U);

  auto flipped = *encoded;
  flipped[flipped.size () / 2] ^= 0x01U;
  EXPECT_FALSE (decompress_audio_block_wavpack (flipped, format).has_value ());

  auto truncated = *encoded;
  truncated.pop_back ();
  EXPECT_FALSE (decompress_audio_block_wavpack (truncated, format).has_value ());

  auto with_trailing = *encoded;
  with_trailing.push_back (0x00U);
  EXPECT_FALSE (
    decompress_audio_block_wavpack (with_trailing, format).has_value ());
}

TEST (AudioBlockCodecTest, RejectsFormatMismatchOnDecode)
{
  const AudioBlockFormat format{
    .channels = 2,
    .sample_rate = 48000,
    .frame_count = 512,
  };
  const std::vector<float> samples (
    static_cast<size_t> (format.channels) * format.frame_count, 0.25f);

  const auto encoded = compress_audio_block_wavpack (samples, format);
  ASSERT_TRUE (encoded.has_value ()) << encoded.error ();

  EXPECT_FALSE (
    decompress_audio_block_wavpack (
      *encoded,
      AudioBlockFormat{ .channels = 1, .sample_rate = 48000, .frame_count = 512 })
      .has_value ());
  EXPECT_FALSE (
    decompress_audio_block_wavpack (
      *encoded,
      AudioBlockFormat{ .channels = 2, .sample_rate = 44100, .frame_count = 512 })
      .has_value ());
  EXPECT_FALSE (
    decompress_audio_block_wavpack (
      *encoded,
      AudioBlockFormat{ .channels = 2, .sample_rate = 48000, .frame_count = 511 })
      .has_value ());
}

} // namespace zrythm::dsp
