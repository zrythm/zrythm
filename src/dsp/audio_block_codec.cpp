// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <expected>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dsp/audio_block_codec.h"

#include <fmt/format.h>
#include <wavpack/wavpack.h>

namespace zrythm::dsp
{

namespace
{

// libwavpack rejects a custom block size outside this range.
constexpr uint32_t kMinWavpackBlockSamples = 16;
constexpr uint32_t kMaxWavpackBlockSamples = 131072;
constexpr int      kWavpackFloatNormExp = 127;

struct WavpackContextDeleter
{
  void operator() (WavpackContext * ctx) const noexcept
  {
    WavpackCloseFile (ctx);
  }
};

using WavpackContextPtr = std::unique_ptr<WavpackContext, WavpackContextDeleter>;

struct MemoryStream
{
  std::span<const unsigned char> data;
  size_t                         pos{};
  std::optional<unsigned char>   pushed_byte;
};

extern "C" {

static int
wavpack_block_output (void * id, void * data, int32_t bcount) noexcept
{
  if (id == nullptr || bcount < 0)
    {
      return 0;
    }
  if (bcount == 0)
    {
      return 1;
    }
  if (data == nullptr)
    {
      return 0;
    }
  try
    {
      auto *       output = static_cast<std::vector<unsigned char> *> (id);
      const auto * bytes = static_cast<const unsigned char *> (data);
      output->insert (output->end (), bytes, bytes + bcount);
      return 1;
    }
  catch (...)
    {
      return 0;
    }
}

static int32_t
wavpack_mem_read_bytes (void * id, void * data, int32_t bcount) noexcept
{
  if (id == nullptr || data == nullptr || bcount <= 0)
    {
      return 0;
    }
  auto * stream = static_cast<MemoryStream *> (id);
  auto * out = static_cast<unsigned char *> (data);
  auto   remaining = static_cast<size_t> (bcount);
  size_t copied = 0;

  if (stream->pushed_byte.has_value ())
    {
      out[0] = *stream->pushed_byte;
      stream->pushed_byte.reset ();
      ++out;
      --remaining;
      ++copied;
    }

  if (remaining > 0 && stream->pos < stream->data.size ())
    {
      const size_t available = stream->data.size () - stream->pos;
      const size_t to_copy = std::min (remaining, available);
      std::memcpy (out, stream->data.data () + stream->pos, to_copy);
      stream->pos += to_copy;
      copied += to_copy;
    }

  return static_cast<int32_t> (copied);
}

static int32_t
wavpack_mem_write_bytes (void *, void *, int32_t) noexcept
{
  return 0;
}

static int64_t
wavpack_mem_get_pos (void * id) noexcept
{
  if (id == nullptr)
    {
      return 0;
    }
  const auto * stream = static_cast<const MemoryStream *> (id);
  const auto   pos = static_cast<int64_t> (stream->pos);
  return stream->pushed_byte.has_value () ? pos - 1 : pos;
}

static int
wavpack_mem_set_pos_abs (void *, int64_t) noexcept
{
  return -1;
}

static int
wavpack_mem_set_pos_rel (void *, int64_t, int) noexcept
{
  return -1;
}

static int
wavpack_mem_push_back_byte (void * id, int c) noexcept
{
  if (id == nullptr)
    {
      return EOF;
    }
  auto * stream = static_cast<MemoryStream *> (id);
  if (stream->pushed_byte.has_value ())
    {
      return EOF;
    }
  stream->pushed_byte = static_cast<unsigned char> (c);
  return c;
}

static int64_t
wavpack_mem_get_length (void * id) noexcept
{
  if (id == nullptr)
    {
      return 0;
    }
  const auto * stream = static_cast<const MemoryStream *> (id);
  return static_cast<int64_t> (stream->data.size ());
}

static int
wavpack_mem_can_seek (void *) noexcept
{
  return 0;
}

} // extern "C"

WavpackStreamReader64
make_memory_reader ()
{
  return WavpackStreamReader64{
    .read_bytes = wavpack_mem_read_bytes,
    .write_bytes = wavpack_mem_write_bytes,
    .get_pos = wavpack_mem_get_pos,
    .set_pos_abs = wavpack_mem_set_pos_abs,
    .set_pos_rel = wavpack_mem_set_pos_rel,
    .push_back_byte = wavpack_mem_push_back_byte,
    .get_length = wavpack_mem_get_length,
    .can_seek = wavpack_mem_can_seek,
    .truncate_here = nullptr,
    .close = nullptr,
  };
}

std::expected<size_t, std::string>
validate_format (AudioBlockFormat format)
{
  if (format.channels == 0 || format.channels > WAVPACK_MAX_CHANS)
    {
      return std::unexpected (
        fmt::format ("Invalid channel count {}", format.channels));
    }
  if (
    format.sample_rate == 0
    || format.sample_rate
         > static_cast<uint32_t> (std::numeric_limits<int32_t>::max ()))
    {
      return std::unexpected (
        fmt::format ("Invalid sample rate {}", format.sample_rate));
    }
  if (format.frame_count == 0)
    {
      return std::unexpected ("Frame count must be positive");
    }
  // libwavpack computes (num_channels * samples) in 32-bit unsigned arithmetic
  // inside WavpackUnpackSamples.
  const auto total_samples =
    static_cast<uint64_t> (format.frame_count) * format.channels;
  if (
    total_samples > std::numeric_limits<uint32_t>::max ()
    || total_samples > std::numeric_limits<size_t>::max () / sizeof (int32_t))
    {
      return std::unexpected ("Block sample count overflows supported range");
    }
  return static_cast<size_t> (total_samples);
}

std::string
wavpack_error_or (WavpackContext * ctx, std::string_view fallback)
{
  if (ctx != nullptr)
    {
      const char * msg = WavpackGetErrorMessage (ctx);
      if (msg != nullptr && msg[0] != '\0')
        {
          return std::string (msg);
        }
    }
  return std::string (fallback);
}

} // namespace

std::expected<std::vector<unsigned char>, std::string>
compress_audio_block_wavpack (
  std::span<const float> planar_samples,
  AudioBlockFormat       format)
{
  const auto total_samples = validate_format (format);
  if (!total_samples.has_value ())
    {
      return std::unexpected (total_samples.error ());
    }
  if (planar_samples.size () != *total_samples)
    {
      return std::unexpected (
        fmt::format (
          "Sample count {} does not match format ({} channels x {} frames)",
          planar_samples.size (), format.channels, format.frame_count));
    }

  const auto           frames = static_cast<size_t> (format.frame_count);
  const auto           channels = static_cast<size_t> (format.channels);
  std::vector<int32_t> interleaved (*total_samples);
  for (size_t channel = 0; channel < channels; ++channel)
    {
      const float * src = planar_samples.data () + channel * frames;
      for (size_t frame = 0; frame < frames; ++frame)
        {
          interleaved[frame * channels + channel] =
            std::bit_cast<int32_t> (src[frame]);
        }
    }

  std::vector<unsigned char> output;
  WavpackContextPtr          ctx (
    WavpackOpenFileOutput (wavpack_block_output, &output, nullptr));
  if (ctx == nullptr)
    {
      return std::unexpected ("Failed to allocate WavPack encoder context");
    }

  WavpackConfig config{};
  config.bits_per_sample = 32;
  config.bytes_per_sample = 4;
  config.num_channels = static_cast<int> (format.channels);
  config.channel_mask =
    format.channels <= 2 ? static_cast<int32_t> (5 - format.channels) : 0;
  config.sample_rate = static_cast<int32_t> (format.sample_rate);
  config.float_norm_exp = kWavpackFloatNormExp;
  config.flags = 0;
  if (format.frame_count >= kMinWavpackBlockSamples)
    {
      config.block_samples = static_cast<int32_t> (
        std::min (format.frame_count, kMaxWavpackBlockSamples));
    }

  if (
    WavpackSetConfiguration64 (
      ctx.get (), &config, static_cast<int64_t> (format.frame_count), nullptr)
    == 0)
    {
      return std::unexpected (
        wavpack_error_or (ctx.get (), "WavpackSetConfiguration64 failed"));
    }
  if (WavpackPackInit (ctx.get ()) == 0)
    {
      return std::unexpected (
        wavpack_error_or (ctx.get (), "WavpackPackInit failed"));
    }
  if (
    WavpackPackSamples (ctx.get (), interleaved.data (), format.frame_count)
    == 0)
    {
      return std::unexpected (
        wavpack_error_or (ctx.get (), "WavpackPackSamples failed"));
    }
  if (WavpackFlushSamples (ctx.get ()) == 0)
    {
      return std::unexpected (
        wavpack_error_or (ctx.get (), "WavpackFlushSamples failed"));
    }

  ctx.reset ();

  if (output.empty ())
    {
      return std::unexpected ("WavPack encoder produced no bytes");
    }

  return output;
}

std::expected<std::vector<float>, std::string>
decompress_audio_block_wavpack (
  std::span<const unsigned char> encoded,
  AudioBlockFormat               expected_format)
{
  const auto total_samples = validate_format (expected_format);
  if (!total_samples.has_value ())
    {
      return std::unexpected (total_samples.error ());
    }
  if (encoded.empty ())
    {
      return std::unexpected ("WavPack payload is empty");
    }

  MemoryStream stream{ .data = encoded, .pos = 0, .pushed_byte = std::nullopt };
  WavpackStreamReader64 reader = make_memory_reader ();
  std::array<char, 128> error_message{};

  WavpackContextPtr ctx (WavpackOpenFileInputEx64 (
    &reader, &stream, nullptr, error_message.data (), 0, 0));
  if (ctx == nullptr)
    {
      return std::unexpected (
        error_message[0] != '\0'
          ? std::string (error_message.data ())
          : std::string ("Failed to open WavPack stream"));
    }

  const int  mode = WavpackGetMode (ctx.get ());
  const auto mode_bits = static_cast<unsigned int> (mode);
  if ((mode_bits & MODE_FLOAT) == 0U || (mode_bits & MODE_LOSSLESS) == 0U)
    {
      return std::unexpected ("WavPack stream is not lossless float32");
    }
  if (
    WavpackGetBitsPerSample (ctx.get ()) != 32
    || WavpackGetBytesPerSample (ctx.get ()) != 4
    || WavpackGetFloatNormExp (ctx.get ()) != kWavpackFloatNormExp)
    {
      return std::unexpected ("WavPack stream has unexpected sample format");
    }
  if (
    WavpackGetNumChannels (ctx.get ())
    != static_cast<int> (expected_format.channels))
    {
      return std::unexpected (
        fmt::format (
          "WavPack channel count {} does not match header {}",
          WavpackGetNumChannels (ctx.get ()), expected_format.channels));
    }
  if (WavpackGetSampleRate (ctx.get ()) != expected_format.sample_rate)
    {
      return std::unexpected (
        fmt::format (
          "WavPack sample rate {} does not match header {}",
          WavpackGetSampleRate (ctx.get ()), expected_format.sample_rate));
    }
  if (
    WavpackGetNumSamples64 (ctx.get ())
    != static_cast<int64_t> (expected_format.frame_count))
    {
      return std::unexpected (
        fmt::format (
          "WavPack sample count {} does not match header {}",
          WavpackGetNumSamples64 (ctx.get ()), expected_format.frame_count));
    }
  if (WavpackGetNumErrors (ctx.get ()) != 0)
    {
      return std::unexpected ("WavPack stream reported errors while opening");
    }

  std::vector<int32_t> interleaved (*total_samples);
  const uint32_t       unpacked = WavpackUnpackSamples (
    ctx.get (), interleaved.data (), expected_format.frame_count);
  if (unpacked != expected_format.frame_count)
    {
      return std::unexpected (
        fmt::format (
          "WavPack decoded {} frames, expected {}", unpacked,
          expected_format.frame_count));
    }
  if (WavpackGetNumErrors (ctx.get ()) != 0)
    {
      return std::unexpected (
        fmt::format (
          "WavPack reported {} decode errors", WavpackGetNumErrors (ctx.get ())));
    }
  if (WavpackLossyBlocks (ctx.get ()) != 0)
    {
      return std::unexpected ("WavPack stream contains lossy blocks");
    }

  ctx.reset ();

  if (stream.pos != encoded.size () || stream.pushed_byte.has_value ())
    {
      return std::unexpected ("WavPack payload contains trailing bytes");
    }

  const auto         frames = static_cast<size_t> (expected_format.frame_count);
  const auto         channels = static_cast<size_t> (expected_format.channels);
  std::vector<float> planar (*total_samples);
  for (size_t channel = 0; channel < channels; ++channel)
    {
      float * dest = planar.data () + channel * frames;
      for (size_t frame = 0; frame < frames; ++frame)
        {
          dest[frame] =
            std::bit_cast<float> (interleaved[frame * channels + channel]);
        }
    }

  return planar;
}

} // namespace zrythm::dsp
