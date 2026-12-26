// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <latch>
#include <memory>
#include <numbers>
#include <random>
#include <ranges>
#include <string>
#include <thread>
#include <vector>

#include "dsp/audio_block_store.h"
#include "utils/audio.h"
#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/utf8_string.h"

#include <QTemporaryFile>

#include <fmt/format.h>
#include <gtest/gtest.h>

using zrythm::utils::ZrythmException;

namespace zrythm::dsp
{

class AudioBlockStoreTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    temp_dir_obj = zrythm::utils::io::make_tmp_dir ();
    temp_dir =
      utils::Utf8String::from_qstring (temp_dir_obj->path ()).to_path ();
    blocks_dir = temp_dir / "blocks";
  }

  /** Deterministic stereo ramp: L rises from base, R mirrors it. */
  static utils::audio::AudioBuffer make_ramp_buffer (int frames, float base)
  {
    utils::audio::AudioBuffer buf (2, frames);
    for (int frame = 0; frame < frames; ++frame)
      {
        const auto value = base + static_cast<float> (frame);
        buf.setSample (0, frame, value);
        buf.setSample (1, frame, -value);
      }
    return buf;
  }

  static size_t payload_bytes (const utils::audio::AudioBuffer &buf)
  {
    return static_cast<size_t> (buf.getNumChannels ())
           * static_cast<size_t> (buf.getNumSamples ()) * sizeof (float);
  }

  static bool buffers_equal (
    const utils::audio::AudioBuffer &a,
    const utils::audio::AudioBuffer &b)
  {
    if (
      a.getNumChannels () != b.getNumChannels ()
      || a.getNumSamples () != b.getNumSamples ())
      {
        return false;
      }
    for (const auto channel : std::views::iota (0, a.getNumChannels ()))
      {
        for (const auto frame : std::views::iota (0, a.getNumSamples ()))
          {
            if (a.getSample (channel, frame) != b.getSample (channel, frame))
              {
                return false;
              }
          }
      }
    return true;
  }

  static size_t count_temp_files (const std::filesystem::path &dir)
  {
    size_t count = 0;
    for (const auto &entry : std::filesystem::directory_iterator (dir))
      {
        const auto name =
          utils::Utf8String::from_path (entry.path ().filename ());
        if (name.view ().starts_with ('.') && name.view ().ends_with (".tmp"))
          {
            ++count;
          }
      }
    return count;
  }

  /** Returns the block's frames, or nullptr when reading @p id failed. */
  static std::shared_ptr<const utils::audio::AudioBuffer>
  try_read_block (AudioBlockStore &store, const BlockId &id)
  {
    try
      {
        return store.read_block (id);
      }
    catch (const ZrythmException &)
      {
        return nullptr;
      }
  }

  static std::array<unsigned char, 24> make_v2_header (
    uint16_t version,
    uint16_t channels,
    uint32_t sample_rate,
    uint32_t frame_count,
    uint32_t payload_size,
    uint16_t codec)
  {
    std::array<unsigned char, 24> header{};
    header[0] = 'Z';
    header[1] = 'B';
    header[2] = 'L';
    header[3] = 'O';
    header[4] = 'C';
    header[5] = 'K';
    header[6] = static_cast<unsigned char> (version & 0xffU);
    header[7] = static_cast<unsigned char> ((version >> 8) & 0xffU);
    header[8] = static_cast<unsigned char> (channels & 0xffU);
    header[9] = static_cast<unsigned char> ((channels >> 8) & 0xffU);
    for (int byte = 0; byte < 4; ++byte)
      {
        header[10 + byte] =
          static_cast<unsigned char> ((sample_rate >> (8 * byte)) & 0xffU);
        header[14 + byte] =
          static_cast<unsigned char> ((frame_count >> (8 * byte)) & 0xffU);
        header[18 + byte] =
          static_cast<unsigned char> ((payload_size >> (8 * byte)) & 0xffU);
      }
    header[22] = static_cast<unsigned char> (codec & 0xffU);
    header[23] = static_cast<unsigned char> ((codec >> 8) & 0xffU);
    return header;
  }

  static uint16_t read_codec_from_file (const std::filesystem::path &path)
  {
    std::array<unsigned char, 24> header{};
    std::ifstream                 in (path, std::ios::binary);
    in.read (
      reinterpret_cast<char *> (header.data ()),
      static_cast<std::streamsize> (header.size ()));
    return static_cast<uint16_t> (header[22])
           | static_cast<uint16_t> (static_cast<uint16_t> (header[23]) << 8);
  }

  static utils::audio::AudioBuffer make_incompressible_buffer (int frames)
  {
    std::mt19937              rng (0x12345678U);
    utils::audio::AudioBuffer buf (2, frames);
    for (int ch = 0; ch < 2; ++ch)
      {
        for (int frame = 0; frame < frames; ++frame)
          {
            const uint32_t raw = rng ();
            // Keep sign and all 23 mantissa bits random, restrict exponent to
            // [1, 253] so every sample is a finite normal float32.
            const uint32_t sign = raw & 0x80000000U;
            const uint32_t mantissa = raw & 0x007fffffU;
            const uint32_t exp = 1U + (((raw >> 23) & 0xffU) % 253U);
            const uint32_t bits = sign | (exp << 23) | mantissa;
            buf.setSample (ch, frame, std::bit_cast<float> (bits));
          }
      }
    return buf;
  }

  std::unique_ptr<QTemporaryDir> temp_dir_obj;
  std::filesystem::path          temp_dir;
  std::filesystem::path          blocks_dir;
  const units::sample_rate_t     rate_48k = units::sample_rate (48000);
  const units::sample_rate_t     rate_44k1 = units::sample_rate (44100);
};

TEST_F (AudioBlockStoreTest, WriteReadRoundTripCreatesDirectory)
{
  AudioBlockStore store (blocks_dir);

  const auto frames = make_ramp_buffer (1000, 0.5f);
  const auto id = store.write_block (
    frames, rate_48k, units::samples (0), units::samples (1000));

  EXPECT_TRUE (store.has_block (id));
  EXPECT_TRUE (std::filesystem::exists (store.get_blocks_directory () / id.hex));

  const auto block = store.read_block (id);
  EXPECT_EQ (block->getNumChannels (), 2);
  EXPECT_EQ (block->getNumSamples (), 1000);
  for (int channel = 0; channel < 2; ++channel)
    {
      for (int frame = 0; frame < 1000; ++frame)
        {
          EXPECT_EQ (
            block->getSample (channel, frame), frames.getSample (channel, frame))
            << "at channel " << channel << " frame " << frame;
        }
    }
}

TEST_F (AudioBlockStoreTest, WriteSubRangeStoresOnlyThatRange)
{
  AudioBlockStore store (blocks_dir);

  const auto frames = make_ramp_buffer (100, 0.f);
  const auto id = store.write_block (
    frames, rate_48k, units::samples (10), units::samples (5));

  const auto block = store.read_block (id);
  EXPECT_EQ (block->getNumChannels (), 2);
  EXPECT_EQ (block->getNumSamples (), 5);
  for (int channel = 0; channel < 2; ++channel)
    {
      for (int frame = 0; frame < 5; ++frame)
        {
          EXPECT_EQ (
            block->getSample (channel, frame),
            frames.getSample (channel, 10 + frame));
        }
    }
}

TEST_F (AudioBlockStoreTest, IdenticalContentDeduplicates)
{
  AudioBlockStore store (blocks_dir);

  const auto first = store.write_block (
    make_ramp_buffer (500, 1.0f), rate_48k, units::samples (0),
    units::samples (500));
  const auto second = store.write_block (
    make_ramp_buffer (500, 1.0f), rate_48k, units::samples (0),
    units::samples (500));

  EXPECT_EQ (first, second);
  EXPECT_EQ (store.get_all_block_ids ().size (), 1);
}

// A file occupying a block's name without holding its bytes must not
// satisfy future writes of that block.
TEST_F (AudioBlockStoreTest, DedupHitOnWrongSizedFileThrows)
{
  AudioBlockStore store (blocks_dir);
  const auto      id = store.write_block (
    make_ramp_buffer (100, 0.f), rate_48k, units::samples (0),
    units::samples (100));

  std::error_code ec;
  std::filesystem::resize_file (store.get_blocks_directory () / id.hex, 10, ec);
  ASSERT_FALSE (ec);

  EXPECT_THROW (
    store.write_block (
      make_ramp_buffer (100, 0.f), rate_48k, units::samples (0),
      units::samples (100)),
    ZrythmException);
}

TEST_F (AudioBlockStoreTest, HeaderValuesAffectId)
{
  AudioBlockStore store (blocks_dir);

  const auto frames = make_ramp_buffer (500, 1.0f);
  const auto at_48k = store.write_block (
    frames, rate_48k, units::samples (0), units::samples (500));
  const auto at_44k1 = store.write_block (
    frames, rate_44k1, units::samples (0), units::samples (500));

  EXPECT_NE (at_48k, at_44k1);
  EXPECT_EQ (store.get_all_block_ids ().size (), 2);
}

TEST_F (AudioBlockStoreTest, DifferentContentProducesDifferentIds)
{
  AudioBlockStore store (blocks_dir);

  const auto id_a = store.write_block (
    make_ramp_buffer (500, 1.0f), rate_48k, units::samples (0),
    units::samples (500));
  const auto id_b = store.write_block (
    make_ramp_buffer (500, 1.5f), rate_48k, units::samples (0),
    units::samples (500));

  EXPECT_NE (id_a, id_b);
  EXPECT_EQ (store.get_all_block_ids ().size (), 2);
}

TEST_F (AudioBlockStoreTest, ReadMissingBlockThrows)
{
  AudioBlockStore store (blocks_dir);
  EXPECT_THROW (
    store.read_block (BlockId{ std::string (64, '0') }), ZrythmException);
}

TEST_F (AudioBlockStoreTest, CorruptMagicThrows)
{
  AudioBlockStore store (blocks_dir);
  const auto      id = store.write_block (
    make_ramp_buffer (100, 0.f), rate_48k, units::samples (0),
    units::samples (100));

  const auto    path = store.get_blocks_directory () / id.hex;
  std::ofstream out (path, std::ios::binary | std::ios::in);
  out.put ('X');
  out.close ();

  EXPECT_THROW (store.read_block (id), ZrythmException);
}

TEST_F (AudioBlockStoreTest, TruncatedBlockThrows)
{
  AudioBlockStore store (blocks_dir);
  const auto      id = store.write_block (
    make_ramp_buffer (100, 0.f), rate_48k, units::samples (0),
    units::samples (100));

  std::error_code ec;
  std::filesystem::resize_file (store.get_blocks_directory () / id.hex, 10, ec);
  ASSERT_FALSE (ec);

  EXPECT_THROW (store.read_block (id), ZrythmException);
}

TEST_F (AudioBlockStoreTest, CacheEvictsToBudget)
{
  AudioBlockStore store (blocks_dir);
  const auto      payload = make_ramp_buffer (1000, 0.f);
  store.set_cache_budget_bytes (payload_bytes (payload));

  const auto id_a = store.write_block (
    payload, rate_48k, units::samples (0), units::samples (1000));
  const auto id_b = store.write_block (
    make_ramp_buffer (1000, 1.0f), rate_48k, units::samples (0),
    units::samples (1000));

  (void) store.read_block (id_a);
  EXPECT_EQ (store.cached_block_count (), 1);

  // Reading the second block evicts the first.
  (void) store.read_block (id_b);
  EXPECT_LE (store.cached_block_count (), 1);
  EXPECT_LE (store.cached_bytes (), payload_bytes (payload));

  // A re-read of the evicted block reloads it from disk correctly.
  const auto reloaded = store.read_block (id_a);
  EXPECT_EQ (reloaded->getSample (0, 0), payload.getSample (0, 0));
}

TEST_F (AudioBlockStoreTest, EvictedBlockStaysAliveForHolders)
{
  AudioBlockStore store (blocks_dir);
  const auto      payload = make_ramp_buffer (1000, 0.f);
  store.set_cache_budget_bytes (payload_bytes (payload));

  const auto id_a = store.write_block (
    payload, rate_48k, units::samples (0), units::samples (1000));
  const auto id_b = store.write_block (
    make_ramp_buffer (1000, 1.0f), rate_48k, units::samples (0),
    units::samples (1000));

  const auto held = store.read_block (id_a);
  (void) store.read_block (id_b);
  EXPECT_EQ (store.cached_block_count (), 1);

  // The holder keeps the evicted block's data alive and intact.
  EXPECT_EQ (held->getNumSamples (), 1000);
  EXPECT_EQ (held->getSample (0, 0), payload.getSample (0, 0));
  EXPECT_EQ (held->getSample (1, 999), payload.getSample (1, 999));
}

TEST_F (AudioBlockStoreTest, DeleteRemovesFileAndCache)
{
  AudioBlockStore store (blocks_dir);
  const auto      id = store.write_block (
    make_ramp_buffer (100, 0.f), rate_48k, units::samples (0),
    units::samples (100));

  (void) store.read_block (id);
  ASSERT_EQ (store.cached_block_count (), 1);

  EXPECT_TRUE (store.delete_block (id));
  EXPECT_FALSE (store.has_block (id));
  EXPECT_EQ (store.cached_block_count (), 0);
  EXPECT_EQ (store.cached_bytes (), 0);
  EXPECT_THROW (store.read_block (id), ZrythmException);
  EXPECT_FALSE (store.delete_block (id));
}

TEST_F (AudioBlockStoreTest, RewriteAfterDeleteKeepsId)
{
  AudioBlockStore store (blocks_dir);
  const auto      payload = make_ramp_buffer (100, 0.f);
  const auto      id = store.write_block (
    payload, rate_48k, units::samples (0), units::samples (100));

  ASSERT_TRUE (store.delete_block (id));
  const auto rewritten = store.write_block (
    payload, rate_48k, units::samples (0), units::samples (100));

  EXPECT_EQ (id, rewritten);
  EXPECT_TRUE (store.has_block (id));
}

TEST_F (AudioBlockStoreTest, InvalidInputsRejected)
{
  AudioBlockStore store (blocks_dir);
  const auto      payload = make_ramp_buffer (10, 0.f);

  EXPECT_THROW (
    store.write_block (
      utils::audio::AudioBuffer (0, 10), rate_48k, units::samples (0),
      units::samples (10)),
    ZrythmException);
  EXPECT_THROW (
    store.write_block (payload, rate_48k, units::samples (0), units::samples (0)),
    ZrythmException);
  EXPECT_THROW (
    store.write_block (
      payload, rate_48k, units::samples (5), units::samples (100)),
    ZrythmException);
  EXPECT_THROW (
    store.write_block (
      payload, units::sample_rate (0), units::samples (0), units::samples (10)),
    ZrythmException);

  EXPECT_TRUE (store.get_all_block_ids ().empty ());
}

TEST_F (AudioBlockStoreTest, GetAllBlockIdsIgnoresForeignFiles)
{
  AudioBlockStore store (blocks_dir);
  (void) store.write_block (
    make_ramp_buffer (10, 0.f), rate_48k, units::samples (0),
    units::samples (10));
  (void) store.write_block (
    make_ramp_buffer (10, 1.0f), rate_48k, units::samples (0),
    units::samples (10));

  std::ofstream (store.get_blocks_directory () / "notes.txt") << "x";
  std::ofstream (store.get_blocks_directory () / ".abcdef.tmp") << "x";

  EXPECT_EQ (store.get_all_block_ids ().size (), 2);
}

TEST_F (AudioBlockStoreTest, ConstructorRemovesStaleTempFiles)
{
  std::filesystem::create_directories (blocks_dir);
  const auto stale_tmp = blocks_dir / ".0123456789abcdef.0.tmp";
  const auto kept = blocks_dir / "0123456789abcdef";
  {
    std::ofstream out (stale_tmp, std::ios::binary);
    out << "x";
  }
  {
    std::ofstream out (kept, std::ios::binary);
    out << "x";
  }

  AudioBlockStore store (blocks_dir);

  EXPECT_FALSE (std::filesystem::exists (stale_tmp));
  // Files that are not temporary files are left alone.
  EXPECT_TRUE (std::filesystem::exists (kept));
}

// The temporary file of a block is created in the blocks directory with
// the temporary file name convention, and is removed with its object. An
// id that is not a valid block file name is refused
TEST_F (AudioBlockStoreTest, MakeTemporaryBlockFileCreatesARemovableFile)
{
  std::filesystem::create_directories (blocks_dir);
  const BlockId         id{ std::string (64, 'a') };
  std::filesystem::path temp_path;
  {
    const auto temp_file =
      AudioBlockStore::make_temporary_block_file (blocks_dir, id);
    temp_path =
      utils::Utf8String::from_qstring (temp_file->fileName ()).to_path ();
    const auto name =
      utils::Utf8String::from_path (temp_path.filename ()).str ();
    EXPECT_TRUE (temp_file->isOpen ());
    EXPECT_EQ (temp_path.parent_path (), blocks_dir);
    EXPECT_TRUE (name.starts_with (fmt::format (".{}.", id.hex)));
    EXPECT_TRUE (name.ends_with (".tmp"));
  }
  EXPECT_FALSE (std::filesystem::exists (temp_path));

  // Neither id is a valid block file name. The template of the second
  // names a file in the parent of the blocks directory.
  EXPECT_THROW (
    static_cast<void> (AudioBlockStore::make_temporary_block_file (
      blocks_dir, BlockId{ std::string (64, 'g') })),
    ZrythmException);
  EXPECT_THROW (
    static_cast<void> (AudioBlockStore::make_temporary_block_file (
      blocks_dir, BlockId{ "./outside" })),
    ZrythmException);
}

TEST_F (AudioBlockStoreTest, OversizedHeaderFrameCountThrows)
{
  std::filesystem::create_directories (blocks_dir);
  // A header claiming more decoded bytes than the maximum block payload size.
  const auto id = BlockId{ std::string (64, '1') };
  const auto header = make_v2_header (2, 2, 48000, 131073, 4, 1);
  {
    std::ofstream out (blocks_dir / id.hex, std::ios::binary);
    out.write (
      reinterpret_cast<const char *> (header.data ()),
      static_cast<std::streamsize> (header.size ()));
    const std::array<char, 4> body{};
    out.write (body.data (), static_cast<std::streamsize> (body.size ()));
  }

  AudioBlockStore store (blocks_dir);
  EXPECT_THROW (store.read_block (id), ZrythmException);
}

TEST_F (AudioBlockStoreTest, CompressesAudioSmallerThanRawAndReadsBitExact)
{
  AudioBlockStore           store (blocks_dir);
  constexpr int             kFrames = 4096;
  utils::audio::AudioBuffer buf (2, kFrames);
  for (int frame = 0; frame < kFrames; ++frame)
    {
      const auto phase =
        2.0 * std::numbers::pi * 440.0 * static_cast<double> (frame) / 48000.0;
      buf.setSample (0, frame, static_cast<float> (std::sin (phase) * 0.5));
      buf.setSample (1, frame, static_cast<float> (std::cos (phase) * 0.5));
    }

  const auto id = store.write_block (
    buf, rate_48k, units::samples (0), units::samples (kFrames));
  const auto path = store.get_blocks_directory () / id.hex;

  EXPECT_EQ (read_codec_from_file (path), 1);
  EXPECT_LT (std::filesystem::file_size (path), 24 + payload_bytes (buf));

  const auto decoded = store.read_block (id);
  ASSERT_EQ (decoded->getNumChannels (), 2);
  ASSERT_EQ (decoded->getNumSamples (), kFrames);
  for (int ch = 0; ch < 2; ++ch)
    {
      for (int frame = 0; frame < kFrames; ++frame)
        {
          EXPECT_EQ (
            std::bit_cast<uint32_t> (decoded->getSample (ch, frame)),
            std::bit_cast<uint32_t> (buf.getSample (ch, frame)));
        }
    }
}

TEST_F (AudioBlockStoreTest, StoresIncompressibleBlockUncompressed)
{
  AudioBlockStore store (blocks_dir);
  constexpr int   kFrames = 2048;
  const auto      buf = make_incompressible_buffer (kFrames);

  const auto id = store.write_block (
    buf, rate_48k, units::samples (0), units::samples (kFrames));
  const auto path = store.get_blocks_directory () / id.hex;

  EXPECT_EQ (read_codec_from_file (path), 2);
  EXPECT_EQ (std::filesystem::file_size (path), 24 + payload_bytes (buf));

  const auto decoded = store.read_block (id);
  ASSERT_EQ (decoded->getNumChannels (), 2);
  ASSERT_EQ (decoded->getNumSamples (), kFrames);
  for (int ch = 0; ch < 2; ++ch)
    {
      for (int frame = 0; frame < kFrames; ++frame)
        {
          EXPECT_EQ (
            std::bit_cast<uint32_t> (decoded->getSample (ch, frame)),
            std::bit_cast<uint32_t> (buf.getSample (ch, frame)));
        }
    }
}

TEST_F (AudioBlockStoreTest, BlockIdIsIndependentOfCodec)
{
  AudioBlockStore           store (blocks_dir);
  constexpr int             kFrames = 1024;
  utils::audio::AudioBuffer buf (2, kFrames);
  buf.clear ();

  const auto id = store.write_block (
    buf, rate_48k, units::samples (0), units::samples (kFrames));
  const auto path = store.get_blocks_directory () / id.hex;
  ASSERT_EQ (read_codec_from_file (path), 1);

  // Replace the on-disk file with an uncompressed encoding of the same block.
  const auto raw_size = static_cast<uint32_t> (payload_bytes (buf));
  const auto header = make_v2_header (2, 2, 48000, kFrames, raw_size, 2);
  {
    std::ofstream out (path, std::ios::binary | std::ios::trunc);
    out.write (
      reinterpret_cast<const char *> (header.data ()),
      static_cast<std::streamsize> (header.size ()));
    const std::vector<char> zeros (raw_size, 0);
    out.write (zeros.data (), static_cast<std::streamsize> (zeros.size ()));
  }

  // A fresh store reads the uncompressed representation under the same id and
  // deduplicates writes against it.
  AudioBlockStore reader_store (blocks_dir);
  const auto      decoded = reader_store.read_block (id);
  EXPECT_EQ (decoded->getNumChannels (), 2);
  EXPECT_EQ (decoded->getNumSamples (), kFrames);
  EXPECT_EQ (
    reader_store.write_block (
      buf, rate_48k, units::samples (0), units::samples (kFrames)),
    id);
}

TEST_F (AudioBlockStoreTest, RejectsOversizedBlockOnWrite)
{
  AudioBlockStore store (blocks_dir);
  const auto      over_limit_frames = static_cast<int> (
    AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float)) + 1);
  utils::audio::AudioBuffer buf (2, over_limit_frames);
  buf.clear ();

  EXPECT_THROW (
    store.write_block (
      buf, rate_48k, units::samples (0), units::samples (over_limit_frames)),
    ZrythmException);
}

TEST_F (AudioBlockStoreTest, RejectsUnsupportedVersionAndCodec)
{
  std::filesystem::create_directories (blocks_dir);
  AudioBlockStore store (blocks_dir);

  for (const uint16_t version : { uint16_t{ 1 }, uint16_t{ 3 } })
    {
      const auto    id = BlockId{ std::string (64, version == 1 ? 'a' : 'b') };
      const auto    header = make_v2_header (version, 2, 48000, 1, 8, 2);
      std::ofstream out (blocks_dir / id.hex, std::ios::binary);
      out.write (
        reinterpret_cast<const char *> (header.data ()),
        static_cast<std::streamsize> (header.size ()));
      const std::array<char, 8> body{};
      out.write (body.data (), static_cast<std::streamsize> (body.size ()));
      out.close ();
      EXPECT_THROW (store.read_block (id), ZrythmException);
    }

  for (const uint16_t codec : { uint16_t{ 0 }, uint16_t{ 99 } })
    {
      const auto    id = BlockId{ std::string (64, codec == 0 ? 'c' : 'd') };
      const auto    header = make_v2_header (2, 2, 48000, 1, 8, codec);
      std::ofstream out (blocks_dir / id.hex, std::ios::binary);
      out.write (
        reinterpret_cast<const char *> (header.data ()),
        static_cast<std::streamsize> (header.size ()));
      const std::array<char, 8> body{};
      out.write (body.data (), static_cast<std::streamsize> (body.size ()));
      out.close ();
      EXPECT_THROW (store.read_block (id), ZrythmException);
    }
}

TEST_F (AudioBlockStoreTest, RejectsPayloadSizeMismatchAndTrailingBytes)
{
  AudioBlockStore store (blocks_dir);
  const auto      buf = make_ramp_buffer (1000, 0.25f);
  const auto      id = store.write_block (
    buf, rate_48k, units::samples (0), units::samples (1000));
  const auto path = store.get_blocks_directory () / id.hex;

  // Appending a trailing byte breaks the header payload_size match.
  {
    std::ofstream out (path, std::ios::binary | std::ios::app);
    out.put ('Z');
  }
  EXPECT_THROW (store.read_block (id), ZrythmException);
}

TEST_F (AudioBlockStoreTest, RejectsCorruptedCompressedPayload)
{
  AudioBlockStore store (blocks_dir);
  const auto      buf = make_ramp_buffer (1000, 0.25f);
  const auto      id = store.write_block (
    buf, rate_48k, units::samples (0), units::samples (1000));
  const auto path = store.get_blocks_directory () / id.hex;
  ASSERT_EQ (read_codec_from_file (path), 1);

  std::fstream file (path, std::ios::binary | std::ios::in | std::ios::out);
  file.seekg (0, std::ios::end);
  const auto size = file.tellg ();
  ASSERT_GT (size, 32);
  const auto pos = size - std::streamoff{ 4 };
  file.seekg (pos);
  char byte = 0;
  file.get (byte);
  file.seekp (pos);
  file.put (static_cast<char> (static_cast<unsigned char> (byte) ^ 0x01U));
  file.close ();

  EXPECT_THROW (store.read_block (id), ZrythmException);
}

TEST_F (AudioBlockStoreTest, RejectsCorruptedUncompressedPayloadByIdCheck)
{
  AudioBlockStore store (blocks_dir);
  const auto      buf = make_incompressible_buffer (512);
  const auto      id =
    store.write_block (buf, rate_48k, units::samples (0), units::samples (512));
  const auto path = store.get_blocks_directory () / id.hex;
  ASSERT_EQ (read_codec_from_file (path), 2);

  std::fstream file (path, std::ios::binary | std::ios::in | std::ios::out);
  file.seekg (24);
  char byte = 0;
  file.get (byte);
  file.seekp (24);
  file.put (static_cast<char> (static_cast<unsigned char> (byte) ^ 0x01U));
  file.close ();

  EXPECT_THROW (store.read_block (id), ZrythmException);
}

TEST_F (AudioBlockStoreTest, RejectsSwappedValidBlockFilesByIdCheck)
{
  AudioBlockStore store (blocks_dir);
  const auto      id_a = store.write_block (
    make_ramp_buffer (512, 1.0f), rate_48k, units::samples (0),
    units::samples (512));
  const auto id_b = store.write_block (
    make_ramp_buffer (512, 2.0f), rate_48k, units::samples (0),
    units::samples (512));
  ASSERT_NE (id_a, id_b);

  std::filesystem::copy_file (
    store.get_blocks_directory () / id_b.hex,
    store.get_blocks_directory () / id_a.hex,
    std::filesystem::copy_options::overwrite_existing);

  EXPECT_THROW (store.read_block (id_a), ZrythmException);
}

TEST_F (AudioBlockStoreTest, FullSizeMonoBlockCompressesAndRoundTrips)
{
  AudioBlockStore           store (blocks_dir);
  constexpr int             kFrames = 262144;
  utils::audio::AudioBuffer buf (1, kFrames);
  for (int frame = 0; frame < kFrames; ++frame)
    {
      buf.setSample (
        0, frame,
        static_cast<float> (
          std::sin (2.0 * std::numbers::pi * 110.0 * frame / 48000.0) * 0.5));
    }

  const auto id = store.write_block (
    buf, rate_48k, units::samples (0), units::samples (kFrames));
  const auto path = store.get_blocks_directory () / id.hex;
  EXPECT_EQ (read_codec_from_file (path), 1);
  EXPECT_LT (std::filesystem::file_size (path), 24 + payload_bytes (buf));

  const auto decoded = store.read_block (id);
  ASSERT_EQ (decoded->getNumChannels (), 1);
  ASSERT_EQ (decoded->getNumSamples (), kFrames);
  EXPECT_EQ (
    std::bit_cast<uint32_t> (decoded->getSample (0, 0)),
    std::bit_cast<uint32_t> (buf.getSample (0, 0)));
  EXPECT_EQ (
    std::bit_cast<uint32_t> (decoded->getSample (0, kFrames - 1)),
    std::bit_cast<uint32_t> (buf.getSample (0, kFrames - 1)));
}

TEST_F (AudioBlockStoreTest, RejectsInvalidBlockIds)
{
  AudioBlockStore store (blocks_dir);
  const auto      outside_file = temp_dir / "outside.txt";
  {
    std::ofstream out (outside_file, std::ios::binary);
    out << "keep";
  }

  const std::vector<BlockId> invalid_ids = {
    BlockId{ "" },
    BlockId{ std::string (64, 'A') },
    BlockId{ "../outside.txt" },
    BlockId{ utils::Utf8String::from_path (outside_file).str () },
  };
  for (const auto &bad_id : invalid_ids)
    {
      EXPECT_THROW ((void) store.read_block (bad_id), ZrythmException);
      EXPECT_THROW ((void) store.has_block (bad_id), ZrythmException);
      EXPECT_THROW ((void) store.delete_block (bad_id), ZrythmException);
    }

  EXPECT_TRUE (std::filesystem::exists (outside_file));
}

TEST_F (AudioBlockStoreTest, CacheHitPromotesBlockInLruOrder)
{
  AudioBlockStore store (blocks_dir);
  const auto      buf_a = make_ramp_buffer (1000, 0.0f);
  const auto      buf_b = make_ramp_buffer (1000, 1.0f);
  const auto      buf_c = make_ramp_buffer (1000, 2.0f);
  store.set_cache_budget_bytes (2 * payload_bytes (buf_a));

  const auto id_a = store.write_block (
    buf_a, rate_48k, units::samples (0), units::samples (1000));
  const auto id_b = store.write_block (
    buf_b, rate_48k, units::samples (0), units::samples (1000));
  const auto id_c = store.write_block (
    buf_c, rate_48k, units::samples (0), units::samples (1000));

  (void) store.read_block (id_a);
  (void) store.read_block (id_b);
  // Touch id_a so id_b becomes the least recently used entry.
  (void) store.read_block (id_a);
  (void) store.read_block (id_c);

  EXPECT_EQ (store.cached_block_count (), 2);
  EXPECT_EQ (store.cached_bytes (), 2 * payload_bytes (buf_a));

  // Remove all files on disk: id_a and id_c must still serve from cache, while
  // id_b was evicted and must fail to reload.
  ASSERT_TRUE (utils::io::remove (blocks_dir / id_a.hex));
  ASSERT_TRUE (utils::io::remove (blocks_dir / id_b.hex));
  ASSERT_TRUE (utils::io::remove (blocks_dir / id_c.hex));

  EXPECT_NO_THROW ((void) store.read_block (id_a));
  EXPECT_NO_THROW ((void) store.read_block (id_c));
  EXPECT_THROW ((void) store.read_block (id_b), ZrythmException);
}

TEST_F (AudioBlockStoreTest, ConcurrentReadsOfDistinctBlocksReturnCorrectFrames)
{
  AudioBlockStore store (blocks_dir);

  constexpr size_t                       kBlocks = 8;
  constexpr int                          kFrames = 4096;
  std::vector<utils::audio::AudioBuffer> payloads;
  std::vector<BlockId>                   ids;
  for (const auto i : std::views::iota (size_t{ 0 }, kBlocks))
    {
      payloads.push_back (make_ramp_buffer (kFrames, static_cast<float> (i)));
      ids.push_back (store.write_block (
        payloads.back (), rate_48k, units::samples (0),
        units::samples (kFrames)));
    }

  std::latch                      start (kBlocks);
  std::vector<int>                mismatches (kBlocks);
  std::vector<std::exception_ptr> errors (kBlocks);
  std::vector<std::jthread>       readers;
  for (const auto i : std::views::iota (size_t{ 0 }, kBlocks))
    {
      readers.emplace_back ([&, i] {
        start.arrive_and_wait ();
        try
          {
            mismatches[i] =
              buffers_equal (*store.read_block (ids[i]), payloads[i]) ? 0 : 1;
          }
        catch (...)
          {
            errors[i] = std::current_exception ();
          }
      });
    }
  readers.clear ();

  for (const auto &error : errors)
    {
      if (error)
        {
          std::rethrow_exception (error);
        }
    }
  for (const auto mismatch : mismatches)
    {
      EXPECT_EQ (mismatch, 0);
    }
  EXPECT_EQ (store.cached_block_count (), kBlocks);
}

TEST_F (AudioBlockStoreTest, ConcurrentReadsOfSameBlockShareOneCachedEntry)
{
  AudioBlockStore store (blocks_dir);

  constexpr size_t kReaders = 8;
  constexpr int    kFrames = 4096;
  const auto       payload = make_ramp_buffer (kFrames, 0.5f);
  const auto       id = store.write_block (
    payload, rate_48k, units::samples (0), units::samples (kFrames));

  std::latch                      start (kReaders);
  std::vector<int>                mismatches (kReaders);
  std::vector<std::exception_ptr> errors (kReaders);
  std::vector<std::jthread>       readers;
  std::vector<std::shared_ptr<const utils::audio::AudioBuffer>> blocks (
    kReaders);
  for (const auto i : std::views::iota (size_t{ 0 }, kReaders))
    {
      readers.emplace_back ([&, i] {
        start.arrive_and_wait ();
        try
          {
            blocks[i] = store.read_block (id);
            mismatches[i] = buffers_equal (*blocks[i], payload) ? 0 : 1;
          }
        catch (...)
          {
            errors[i] = std::current_exception ();
          }
      });
    }
  readers.clear ();

  for (const auto &error : errors)
    {
      if (error)
        {
          std::rethrow_exception (error);
        }
    }
  for (const auto mismatch : mismatches)
    {
      EXPECT_EQ (mismatch, 0);
    }
  for (const auto &block : blocks)
    {
      EXPECT_EQ (block, blocks.front ());
    }
  EXPECT_EQ (store.cached_block_count (), 1);
  EXPECT_EQ (store.cached_bytes (), payload_bytes (payload));
}

TEST_F (AudioBlockStoreTest, ConcurrentWritesOfSameBlockStoreOneFile)
{
  AudioBlockStore store (blocks_dir);

  constexpr size_t                kWriters = 8;
  constexpr int                   kFrames = 4096;
  const auto                      payload = make_ramp_buffer (kFrames, 0.5f);
  std::latch                      start (kWriters);
  std::vector<BlockId>            ids (kWriters);
  std::vector<std::exception_ptr> errors (kWriters);
  std::vector<std::jthread>       writers;
  for (const auto i : std::views::iota (size_t{ 0 }, kWriters))
    {
      writers.emplace_back ([&, i] {
        start.arrive_and_wait ();
        try
          {
            ids[i] = store.write_block (
              payload, rate_48k, units::samples (0), units::samples (kFrames));
          }
        catch (...)
          {
            errors[i] = std::current_exception ();
          }
      });
    }
  writers.clear ();

  for (const auto &error : errors)
    {
      if (error)
        {
          std::rethrow_exception (error);
        }
    }
  for (const auto &id : ids)
    {
      EXPECT_EQ (id, ids.front ());
    }
  EXPECT_EQ (store.get_all_block_ids ().size (), 1);
  EXPECT_EQ (count_temp_files (store.get_blocks_directory ()), 0);
  EXPECT_TRUE (buffers_equal (*store.read_block (ids.front ()), payload));
}

TEST_F (AudioBlockStoreTest, DeleteDuringReadLeavesBlockUncached)
{
  AudioBlockStore store (blocks_dir);

  constexpr int kFrames = 16384;
  const auto    payload = make_ramp_buffer (kFrames, 0.f);

  for (const auto _ : std::views::iota (0, 50))
    {
      const auto id = store.write_block (
        payload, rate_48k, units::samples (0), units::samples (kFrames));

      std::latch   start (2);
      bool         deleted = false;
      int          mismatches = 0;
      std::jthread reader ([&] {
        start.arrive_and_wait ();
        // The read fails when the block was deleted before it opened the file.
        if (const auto block = try_read_block (store, id); block != nullptr)
          {
            mismatches = buffers_equal (*block, payload) ? 0 : 1;
          }
      });
      std::jthread deleter ([&] {
        start.arrive_and_wait ();
        deleted = store.delete_block (id);
      });
      reader.join ();
      deleter.join ();

      EXPECT_TRUE (deleted);
      EXPECT_FALSE (store.has_block (id));
      EXPECT_EQ (store.cached_block_count (), 0);
      EXPECT_EQ (mismatches, 0);
      EXPECT_THROW ((void) store.read_block (id), ZrythmException);
    }
}

} // namespace zrythm::dsp
