// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ranges>

#include "dsp/audio_block_store.h"
#include "dsp/file_audio_source.h"
#include "dsp/panning.h"
#include "utils/audio.h"
#include "utils/exceptions.h"
#include "utils/icloneable.h"
#include "utils/io_utils.h"
#include "utils/serialization.h"
#include "utils/utf8_string.h"
#include "utils/views.h"

#include <QObject>
#include <QSignalSpy>
#include <QTest>
#include <QThread>

#include "helpers/scoped_qcoreapplication.h"

#include <gtest/gtest.h>
#include <juce_audio_formats/juce_audio_formats.h>

using zrythm::utils::ZrythmException;

namespace zrythm::dsp
{
class FileAudioSourceTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    // Create temporary test file using thread-safe temporary directory
    temp_dir_obj = zrythm::utils::io::make_tmp_dir ();
    temp_dir =
      utils::Utf8String::from_qstring (temp_dir_obj->path ()).to_path ();
    test_wav = temp_dir / "test.wav";

    // Create minimal WAV file
    juce::WavAudioFormat                format;
    juce::File                          file (test_wav.string ());
    std::unique_ptr<juce::OutputStream> out_stream =
      std::make_unique<juce::FileOutputStream> (file);
    if (dynamic_cast<juce::FileOutputStream &> (*out_stream).openedOk ())
      {
        out_stream->setPosition (0);
        dynamic_cast<juce::FileOutputStream &> (*out_stream).truncate ();
        juce::AudioFormatWriterOptions options;
        options =
          options.withSampleRate (44100)
            .withNumChannels (2)
            .withBitsPerSample (16)
            .withQualityOptionIndex (0);
        auto writer = format.createWriterFor (out_stream, options);
        if (writer)
          {
            juce::AudioBuffer<float> buffer (2, 44100);
            buffer.clear ();
            writer->writeFromAudioSampleBuffer (
              buffer, 0, buffer.getNumSamples ());
          }
      }

    test_mono_wav = temp_dir / "test_mono.wav";
    {
      juce::File                          mono_file (test_mono_wav.string ());
      std::unique_ptr<juce::OutputStream> mono_out =
        std::make_unique<juce::FileOutputStream> (mono_file);
      if (dynamic_cast<juce::FileOutputStream &> (*mono_out).openedOk ())
        {
          mono_out->setPosition (0);
          dynamic_cast<juce::FileOutputStream &> (*mono_out).truncate ();
          juce::AudioFormatWriterOptions options;
          options =
            options.withSampleRate (44100)
              .withNumChannels (1)
              .withBitsPerSample (16)
              .withQualityOptionIndex (0);
          auto writer = format.createWriterFor (mono_out, options);
          if (writer)
            {
              juce::AudioBuffer<float> buffer (1, 44100);
              float *                  ch = buffer.getWritePointer (0);
              for (int i = 0; i < 44100; ++i)
                {
                  ch[i] = 1.0f;
                }
              writer->writeFromAudioSampleBuffer (
                buffer, 0, buffer.getNumSamples ());
            }
        }
    }

    store = std::make_shared<AudioBlockStore> (temp_dir / "blocks");

    project_sample_rate = units::sample_rate (44100);
    current_bpm = units::bpm (120.0);
  }

  static utils::audio::AudioBuffer make_ramp_buffer (int num_frames, float base)
  {
    utils::audio::AudioBuffer buf (2, num_frames);
    for (int i = 0; i < num_frames; ++i)
      {
        buf.setSample (0, i, base + static_cast<float> (i));
        buf.setSample (1, i, -(base + static_cast<float> (i)));
      }
    return buf;
  }

  std::unique_ptr<QTemporaryDir>   temp_dir_obj;
  std::filesystem::path            temp_dir;
  std::filesystem::path            test_wav;
  std::filesystem::path            test_mono_wav;
  std::shared_ptr<AudioBlockStore> store;
  units::sample_rate_t             project_sample_rate;
  units::bpm_t                     current_bpm;
};

TEST_F (FileAudioSourceTest, CreateFromFile)
{
  ASSERT_NO_THROW ({
    FileAudioSource src (test_wav, project_sample_rate, nullptr);
    EXPECT_EQ (src.get_num_channels (), 2);
    EXPECT_EQ (src.get_num_frames (), units::samples (44100));
    EXPECT_EQ (src.get_bit_depth (), FileAudioSource::BitDepth::BIT_DEPTH_16);
    EXPECT_EQ (src.get_samplerate (), project_sample_rate);
    EXPECT_TRUE (src.has_pending_tail ());
  });
}

TEST_F (FileAudioSourceTest, CreateFromBuffer)
{
  utils::audio::AudioBuffer buf (2, 100);
  buf.clear ();

  FileAudioSource src (
    buf, FileAudioSource::BitDepth::BIT_DEPTH_32, project_sample_rate,
    current_bpm, u8"buffer_test", nullptr);

  EXPECT_EQ (src.get_num_channels (), 2);
  EXPECT_EQ (src.get_num_frames (), units::samples (100));
  EXPECT_EQ (src.get_bit_depth (), FileAudioSource::BitDepth::BIT_DEPTH_32);
  EXPECT_EQ (src.get_name (), "buffer_test");
}

TEST_F (FileAudioSourceTest, MonoBufferConvertedToStereo)
{
  utils::audio::AudioBuffer mono_buf (1, 100);
  float *                   left = mono_buf.getWritePointer (0);
  for (int i = 0; i < 100; ++i)
    {
      left[i] = 1.0f;
    }

  FileAudioSource src (
    mono_buf, FileAudioSource::BitDepth::BIT_DEPTH_32, project_sample_rate,
    current_bpm, u8"mono_test", nullptr);
  src.set_store (store);
  src.flush_tail ();

  EXPECT_EQ (src.get_num_channels (), 2);
  EXPECT_EQ (src.get_num_frames (), units::samples (100));

  const auto [expected_left_gain, expected_right_gain] =
    calculate_panning (PanLaw::Minus3dB, PanAlgorithm::SquareRoot, 0.5f);
  utils::audio::AudioBuffer result (2, 100);
  const auto                read =
    src.read_span (units::samples (0), units::samples (100), result);
  ASSERT_TRUE (read.has_value ()) << read.error ();
  for (int i = 0; i < 100; ++i)
    {
      EXPECT_NEAR (result.getReadPointer (0)[i], expected_left_gain, 0.0001f);
      EXPECT_NEAR (result.getReadPointer (1)[i], expected_right_gain, 0.0001f);
    }
}

TEST_F (FileAudioSourceTest, MonoFileConvertedToStereo)
{
  FileAudioSource src (test_mono_wav, project_sample_rate, nullptr);
  src.set_store (store);
  src.flush_tail ();

  EXPECT_EQ (src.get_num_channels (), 2);
  EXPECT_EQ (src.get_num_frames (), units::samples (44100));

  const auto [expected_left_gain, expected_right_gain] =
    calculate_panning (PanLaw::Minus3dB, PanAlgorithm::SquareRoot, 0.5f);
  utils::audio::AudioBuffer result (2, 1);
  const auto                read =
    src.read_span (units::samples (0), units::samples (1), result);
  ASSERT_TRUE (read.has_value ()) << read.error ();
  EXPECT_NEAR (result.getReadPointer (0)[0], expected_left_gain, 0.0001f);
  EXPECT_NEAR (result.getReadPointer (1)[0], expected_right_gain, 0.0001f);
}

TEST_F (FileAudioSourceTest, AppendFramesFlushesFullBlocks)
{
  const auto block_frames = static_cast<int64_t> (
    AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float)));

  FileAudioSource src (
    make_ramp_buffer (1000, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"append_test", nullptr);
  src.set_store (store);

  // Appending past the block boundary flushes exactly one block; the
  // remainder stays pending.
  src.append_frames (make_ramp_buffer (static_cast<int> (block_frames), 1000.f));
  EXPECT_EQ (src.get_spans ().size (), 1);
  EXPECT_EQ (
    src.get_spans ().front ().num_frames, units::samples (block_frames));
  EXPECT_EQ (src.get_num_frames (), units::samples (1000 + block_frames));
}

TEST_F (FileAudioSourceTest, FlushTailWritesPartialBlock)
{
  FileAudioSource src (
    make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"flush_test", nullptr);
  src.set_store (store);

  src.flush_tail ();

  EXPECT_FALSE (src.has_pending_tail ());
  ASSERT_EQ (src.get_spans ().size (), 1);
  EXPECT_EQ (src.get_spans ().front ().num_frames, units::samples (100));
  EXPECT_EQ (store->get_all_block_ids ().size (), 1);
}

TEST_F (FileAudioSourceTest, ReadSpanAcrossBlocks)
{
  FileAudioSource src (
    make_ramp_buffer (200000, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"read_test", nullptr);
  src.set_store (store);
  src.flush_tail ();
  ASSERT_GE (src.get_spans ().size (), 2);

  // A window overlapping both spans, read from disk through the store.
  utils::audio::AudioBuffer result (2, 1000);
  const auto                read =
    src.read_span (units::samples (130000), units::samples (1000), result);
  ASSERT_TRUE (read.has_value ()) << read.error ();
  const auto expected = make_ramp_buffer (200000, 0.f);
  for (int ch = 0; ch < 2; ++ch)
    {
      for (int i = 0; i < 1000; ++i)
        {
          EXPECT_EQ (
            result.getSample (ch, i), expected.getSample (ch, 130000 + i))
            << "Mismatch at ch=" << ch << " sample=" << i;
        }
    }
}

// A range past the end of the source is refused, and the reason names the
// range.
TEST_F (FileAudioSourceTest, ReadSpanRefusesARangePastTheEnd)
{
  FileAudioSource src (
    make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"read_past_end", nullptr);
  src.set_store (store);
  src.flush_tail ();

  utils::audio::AudioBuffer result (2, 10);
  const auto                read =
    src.read_span (units::samples (95), units::samples (10), result);

  ASSERT_FALSE (read.has_value ());
  EXPECT_TRUE (read.error ().view ().contains ("[95, 105)"));
}

// A range over a missing block is refused, and the reason names the block.
TEST_F (FileAudioSourceTest, ReadSpanRefusesARangeOverAMissingBlock)
{
  FileAudioSource src (
    make_ramp_buffer (200000, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"read_missing_block", nullptr);
  src.set_store (store);
  src.flush_tail ();
  ASSERT_GE (src.get_spans ().size (), 2);
  const auto missing_block = src.get_spans ().front ().block;
  store->delete_block (missing_block);

  utils::audio::AudioBuffer result (2, 10);
  const auto                read =
    src.read_span (units::samples (0), units::samples (10), result);

  ASSERT_FALSE (read.has_value ());
  EXPECT_TRUE (read.error ().view ().contains (missing_block.hex));
}

TEST_F (FileAudioSourceTest, AppendFramesMultiplePacketsPreserveData)
{
  constexpr int   chunk_size = 100;
  FileAudioSource src (
    make_ramp_buffer (chunk_size, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"multi_append_test", nullptr);
  src.set_store (store);

  constexpr int num_appends = 20;
  for (int append = 0; append < num_appends; ++append)
    {
      src.append_frames (make_ramp_buffer (
        chunk_size, static_cast<float> ((append + 1) * chunk_size)));
    }

  const int expected_total = chunk_size + num_appends * chunk_size;
  EXPECT_EQ (src.get_num_frames (), units::samples (expected_total));

  utils::audio::AudioBuffer result (2, expected_total);
  const auto                read =
    src.read_span (units::samples (0), units::samples (expected_total), result);
  ASSERT_TRUE (read.has_value ()) << read.error ();
  const auto expected = make_ramp_buffer (expected_total, 0.f);
  for (int ch = 0; ch < 2; ++ch)
    {
      for (int i = 0; i < expected_total; ++i)
        {
          EXPECT_FLOAT_EQ (result.getSample (ch, i), expected.getSample (ch, i))
            << "Mismatch at ch=" << ch << " sample=" << i;
        }
    }
}

// Flushing content larger than two blocks shifts the tail over itself by
// more than a block's worth of frames, so the shift must tolerate overlap
TEST_F (FileAudioSourceTest, FlushContentLargerThanTwoBlocksRoundTrips)
{
  const auto block_frames = static_cast<int64_t> (
    AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float)));
  const auto num_frames = block_frames * 3 + block_frames / 2;

  FileAudioSource src (
    make_ramp_buffer (static_cast<int> (num_frames), 0.f),
    FileAudioSource::BitDepth::BIT_DEPTH_32, project_sample_rate, current_bpm,
    u8"large_flush_test", nullptr);
  src.set_store (store);

  src.flush_tail ();
  EXPECT_EQ (src.get_num_frames (), units::samples (num_frames));
  EXPECT_EQ (src.get_spans ().size (), 4);

  const auto expected = make_ramp_buffer (static_cast<int> (num_frames), 0.f);
  for (
    const auto offset :
    { int64_t{ 0 }, block_frames - 100, block_frames + 50, 2 * block_frames,
      num_frames - 100 })
    {
      utils::audio::AudioBuffer result (2, 100);
      const auto                read =
        src.read_span (units::samples (offset), units::samples (100), result);
      ASSERT_TRUE (read.has_value ()) << read.error ();
      for (int ch = 0; ch < 2; ++ch)
        {
          for (int i = 0; i < 100; ++i)
            {
              EXPECT_EQ (
                result.getSample (ch, i),
                expected.getSample (ch, static_cast<int> (offset) + i))
                << "Mismatch at ch=" << ch << " offset=" << offset
                << " sample=" << i;
            }
        }
    }
}

TEST_F (FileAudioSourceTest, SetPropertyAccess)
{
  FileAudioSource src (test_wav, project_sample_rate, nullptr);

  src.set_name (u8"new_name");
  EXPECT_EQ (src.get_name (), "new_name");
}

TEST_F (FileAudioSourceTest, InvalidFile)
{
  ASSERT_THROW (
    { FileAudioSource src (u8"nonexistent.wav", project_sample_rate, nullptr); },
    ZrythmException);
}

TEST_F (FileAudioSourceTest, EmptyBuffer)
{
  utils::audio::AudioBuffer emptyBuf (0, 0);
  ASSERT_THROW (
    {
      FileAudioSource src (
        emptyBuf, FileAudioSource::BitDepth::BIT_DEPTH_32, project_sample_rate,
        current_bpm, u8"empty", nullptr);
    },
    std::exception);
}

TEST_F (FileAudioSourceTest, SerializationRoundTripsManifest)
{
  FileAudioSource src (
    make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"serial_test", nullptr);
  src.set_store (store);
  src.flush_tail ();

  nlohmann::json j;
  j = src;

  FileAudioSource deserialized (nullptr);
  j.get_to (deserialized);

  EXPECT_EQ (deserialized.get_name ().str (), "serial_test");
  EXPECT_EQ (deserialized.get_num_channels (), src.get_num_channels ());
  EXPECT_EQ (deserialized.get_samplerate (), src.get_samplerate ());
  ASSERT_EQ (deserialized.get_spans ().size (), src.get_spans ().size ());
  EXPECT_EQ (
    deserialized.get_spans ().front ().block.hex,
    src.get_spans ().front ().block.hex);

  deserialized.set_store (store);
  utils::audio::AudioBuffer result (2, 100);
  const auto                read =
    deserialized.read_span (units::samples (0), units::samples (100), result);
  ASSERT_TRUE (read.has_value ()) << read.error ();
  const auto expected = make_ramp_buffer (100, 0.f);
  for (int ch = 0; ch < 2; ++ch)
    {
      for (int i = 0; i < 100; ++i)
        {
          EXPECT_EQ (result.getSample (ch, i), expected.getSample (ch, i));
        }
    }
}

TEST_F (FileAudioSourceTest, SerializationRejectsNonContiguousSpans)
{
  nlohmann::json j;
  {
    FileAudioSource src (
      make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
      project_sample_rate, current_bpm, u8"gap_test", nullptr);
    src.set_store (store);
    src.flush_tail ();
    j = src;
  }
  // Introduce a gap in the manifest.
  j["manifest"]["blocks"][0]["destStart"] = 10;

  FileAudioSource deserialized (nullptr);
  EXPECT_THROW (j.get_to (deserialized), std::exception);
}

TEST_F (FileAudioSourceTest, SerializationRejectsZeroChannels)
{
  nlohmann::json j;
  {
    FileAudioSource src (
      make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
      project_sample_rate, current_bpm, u8"zero_channels_test", nullptr);
    src.set_store (store);
    src.flush_tail ();
    j = src;
  }
  j["manifest"]["channels"] = 0;

  FileAudioSource deserialized (nullptr);
  EXPECT_THROW (j.get_to (deserialized), std::exception);
}

TEST_F (FileAudioSourceTest, SerializationRejectsInvalidBlockId)
{
  nlohmann::json j;
  {
    FileAudioSource src (
      make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
      project_sample_rate, current_bpm, u8"invalid_id_test", nullptr);
    src.set_store (store);
    src.flush_tail ();
    j = src;
  }
  j["manifest"]["blocks"][0]["id"] = "not-a-block-id";

  FileAudioSource deserialized (nullptr);
  EXPECT_THROW (j.get_to (deserialized), std::exception);
}

TEST_F (FileAudioSourceTest, SerializationRejectsZeroFrameSpan)
{
  nlohmann::json j;
  {
    FileAudioSource src (
      make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
      project_sample_rate, current_bpm, u8"zero_frames_test", nullptr);
    src.set_store (store);
    src.flush_tail ();
    j = src;
  }
  j["manifest"]["blocks"][0]["numFrames"] = 0;

  FileAudioSource deserialized (nullptr);
  EXPECT_THROW (j.get_to (deserialized), std::exception);
}

TEST_F (FileAudioSourceTest, SerializationRejectsNegativeSrcStart)
{
  nlohmann::json j;
  {
    FileAudioSource src (
      make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
      project_sample_rate, current_bpm, u8"negative_src_start_test", nullptr);
    src.set_store (store);
    src.flush_tail ();
    j = src;
  }
  j["manifest"]["blocks"][0]["srcStart"] = -10;

  FileAudioSource deserialized (nullptr);
  EXPECT_THROW (j.get_to (deserialized), std::exception);
}

TEST_F (FileAudioSourceTest, SerializationRejectsZeroSampleRate)
{
  nlohmann::json j;
  {
    FileAudioSource src (
      make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
      project_sample_rate, current_bpm, u8"zero_rate_test", nullptr);
    src.set_store (store);
    src.flush_tail ();
    j = src;
  }
  j["manifest"]["sampleRate"] = 0;

  FileAudioSource deserialized (nullptr);
  EXPECT_THROW (j.get_to (deserialized), std::exception);
}

TEST_F (FileAudioSourceTest, SerializationRejectsTooManyChannels)
{
  nlohmann::json j;
  {
    FileAudioSource src (
      make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
      project_sample_rate, current_bpm, u8"too_many_channels_test", nullptr);
    src.set_store (store);
    src.flush_tail ();
    j = src;
  }
  j["manifest"]["channels"] = 65;

  FileAudioSource deserialized (nullptr);
  EXPECT_THROW (j.get_to (deserialized), std::exception);
}

// A source with no channels refuses content writes.
TEST_F (FileAudioSourceTest, ZeroChannelSourceRefusesSetContent)
{
  FileAudioSource src (nullptr);
  src.set_store (store);

  utils::audio::AudioBuffer frames (0, 100);
  src.set_content (frames, project_sample_rate);

  EXPECT_EQ (src.get_num_frames (), units::samples (0));
}

// Replacing content with empty frames clears the source.
TEST_F (FileAudioSourceTest, SetContentWithEmptyFramesClearsSource)
{
  FileAudioSource src (
    make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"empty_replacement_test", nullptr);
  src.set_store (store);
  src.flush_tail ();
  ASSERT_EQ (src.get_num_frames (), units::samples (100));

  src.set_content (utils::audio::AudioBuffer (2, 0), units::sample_rate (48000));

  EXPECT_EQ (src.get_num_frames (), units::samples (0));
  EXPECT_TRUE (src.get_spans ().empty ());
  EXPECT_FALSE (src.has_pending_tail ());
  EXPECT_EQ (src.get_samplerate (), units::sample_rate (48000));
}

// Returns the frames [start, start + count) of @p buf as a copy.
utils::audio::AudioBuffer
piece_of (const utils::audio::AudioBuffer &buf, int start, int count)
{
  utils::audio::AudioBuffer piece (buf.getNumChannels (), count);
  for (const auto ch : std::views::iota (0, buf.getNumChannels ()))
    {
      piece.copyFrom (ch, 0, buf, ch, start, count);
    }
  return piece;
}

/**
 * Replaces the content of a fresh source with @p new_content at
 * @p new_rate, appended in pieces of @p append_size frames, and returns
 * the source.
 */
std::unique_ptr<FileAudioSource>
write_in_pieces (
  const utils::audio::AudioBuffer        &new_content,
  int                                     append_size,
  units::sample_rate_t                    new_rate,
  const std::shared_ptr<AudioBlockStore> &store)
{
  auto src = std::make_unique<FileAudioSource> (
    utils::audio::AudioBuffer (2, 1000),
    FileAudioSource::BitDepth::BIT_DEPTH_32, units::sample_rate (44100),
    units::bpm (120.0), u8"write_content_test", nullptr);
  src->set_store (store);
  src->flush_tail ();

  const auto num_frames = new_content.getNumSamples ();
  auto       writer = src->write_content (new_rate);
  for (
    const auto start :
    std::views::iota (0, num_frames) | utils::views::stride (append_size))
    {
      writer.append (piece_of (
        new_content, start, std::min (append_size, num_frames - start)));
    }
  writer.finish ();
  return src;
}

TEST_F (FileAudioSourceTest, WriteContentNeedsAStoreAndChannels)
{
  FileAudioSource with_channels (
    make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"no_store_test", nullptr);
  EXPECT_THROW (
    (void) with_channels.write_content (units::sample_rate (48000)),
    ZrythmException);

  FileAudioSource without_channels (nullptr);
  without_channels.set_store (store);
  EXPECT_THROW (
    (void) without_channels.write_content (units::sample_rate (48000)),
    ZrythmException);
}

TEST_F (FileAudioSourceTest, WriteContentNeedsAPositiveSampleRate)
{
  FileAudioSource src (
    make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"zero_rate_test", nullptr);
  src.set_store (store);
  src.flush_tail ();
  const auto spans_before = src.get_spans ();

  EXPECT_THROW (
    (void) src.write_content (units::sample_rate (0)), ZrythmException);

  EXPECT_EQ (src.get_samplerate (), project_sample_rate);
  EXPECT_EQ (src.get_spans ().size (), spans_before.size ());
}

// The blocks do not depend on how the frames are split into appends.
TEST_F (FileAudioSourceTest, WriteContentInPiecesOfAnySizeGivesTheSameBlocks)
{
  const auto block_frames = static_cast<int> (
    AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float)));
  const auto num_frames = block_frames * 2 + 500;
  const auto new_content = make_ramp_buffer (num_frames, 5000.f);
  const auto new_rate = units::sample_rate (48000);

  const auto whole =
    write_in_pieces (new_content, num_frames, new_rate, store)->get_spans ();
  ASSERT_EQ (whole.size (), 3);

  for (
    const auto append_size :
    { 1, 7, 1000, block_frames - 1, block_frames, block_frames + 1, 70000 })
    {
      const auto spans =
        write_in_pieces (new_content, append_size, new_rate, store)->get_spans ();
      ASSERT_EQ (spans.size (), whole.size ()) << "append size " << append_size;
      for (const auto i : std::views::iota (size_t{ 0 }, whole.size ()))
        {
          EXPECT_EQ (spans[i].block, whole[i].block)
            << "append size " << append_size << ", block " << i;
          EXPECT_EQ (spans[i].num_frames, whole[i].num_frames)
            << "append size " << append_size << ", block " << i;
          EXPECT_EQ (spans[i].dest_start_frame, whole[i].dest_start_frame)
            << "append size " << append_size << ", block " << i;
        }
    }
}

// A content writer writes full blocks as the frames arrive and the last
// partial block at finish(), which replaces the source's content.
TEST_F (FileAudioSourceTest, WriteContentReplacesContentAcrossBlocks)
{
  const auto block_frames = static_cast<int64_t> (
    AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float)));
  const auto    num_frames = static_cast<int> (block_frames * 2 + 500);
  const auto    new_content = make_ramp_buffer (num_frames, 5000.f);
  const auto    new_rate = units::sample_rate (48000);
  constexpr int append_size = 70000;

  FileAudioSource src (
    make_ramp_buffer (1000, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"write_content_test", nullptr);
  src.set_store (store);
  src.flush_tail ();
  const auto old_block = src.get_spans ().front ().block;

  {
    auto writer = src.write_content (new_rate);
    for (
      const auto start :
      std::views::iota (0, num_frames) | utils::views::stride (append_size))
      {
        writer.append (piece_of (
          new_content, start, std::min (append_size, num_frames - start)));
      }

    // The source keeps its previous content until finish().
    EXPECT_EQ (src.get_samplerate (), project_sample_rate);
    EXPECT_EQ (src.get_num_frames (), units::samples (1000));
    writer.finish ();
  }

  EXPECT_EQ (src.get_samplerate (), new_rate);
  EXPECT_EQ (src.get_num_frames (), units::samples (num_frames));
  EXPECT_FALSE (src.has_pending_tail ());
  const auto spans = src.get_spans ();
  ASSERT_EQ (spans.size (), 3);
  EXPECT_EQ (spans[0].num_frames, units::samples (block_frames));
  EXPECT_EQ (spans[1].num_frames, units::samples (block_frames));
  EXPECT_EQ (spans[2].num_frames, units::samples (500));
  EXPECT_FALSE (std::ranges::any_of (spans, [&] (const auto &span) {
    return span.block == old_block;
  }));

  utils::audio::AudioBuffer result (2, num_frames);
  const auto                read =
    src.read_span (units::samples (0), units::samples (num_frames), result);
  ASSERT_TRUE (read.has_value ()) << read.error ();
  for (const auto ch : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, num_frames))
        {
          EXPECT_EQ (result.getSample (ch, i), new_content.getSample (ch, i))
            << "Mismatch at ch=" << ch << " sample=" << i;
        }
    }
}

// A content writer that is destroyed without finish() leaves the source
// as it was.
TEST_F (FileAudioSourceTest, WriteContentWithoutFinishKeepsPreviousContent)
{
  FileAudioSource src (
    make_ramp_buffer (1000, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"abandoned_writer_test", nullptr);
  src.set_store (store);
  src.flush_tail ();
  const auto spans_before = src.get_spans ();
  ASSERT_EQ (spans_before.size (), 1);

  {
    auto writer = src.write_content (units::sample_rate (48000));
    writer.append (make_ramp_buffer (5000, 100.f));
  }

  EXPECT_EQ (src.get_samplerate (), project_sample_rate);
  EXPECT_EQ (src.get_num_frames (), units::samples (1000));
  const auto spans_after = src.get_spans ();
  ASSERT_EQ (spans_after.size (), 1);
  EXPECT_EQ (spans_after.front ().block, spans_before.front ().block);
}

// finish() emits samplesChanged once; frames appended before it do not.
TEST_F (FileAudioSourceTest, FinishEmitsSamplesChangedOnce)
{
  test_helpers::ScopedQCoreApplication app;

  FileAudioSource src (
    make_ramp_buffer (1000, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"writer_signal_test", nullptr);
  src.set_store (store);
  src.flush_tail ();

  QSignalSpy spy (&src, &FileAudioSource::samplesChanged);
  ASSERT_TRUE (spy.isValid ());

  auto writer = src.write_content (units::sample_rate (48000));
  writer.append (make_ramp_buffer (5000, 100.f));
  EXPECT_EQ (spy.size (), 0);
  writer.finish ();

  EXPECT_EQ (spy.size (), 1);
}

// A writer whose source was moved to another block store in the
// meantime cannot finish.
TEST_F (FileAudioSourceTest, FinishRefusesASourceWithAnotherStore)
{
  auto other_store =
    std::make_shared<AudioBlockStore> (temp_dir / "other-blocks");
  FileAudioSource src (
    make_ramp_buffer (1000, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"moved_store_test", nullptr);
  src.set_store (store);
  src.flush_tail ();
  const auto spans_before = src.get_spans ();
  ASSERT_EQ (spans_before.size (), 1);

  auto writer = src.write_content (units::sample_rate (48000));
  writer.append (make_ramp_buffer (5000, 100.f));
  src.set_store (other_store);
  EXPECT_THROW (writer.finish (), ZrythmException);
  EXPECT_THROW (writer.finish (), ZrythmException);

  EXPECT_EQ (src.get_samplerate (), project_sample_rate);
  EXPECT_EQ (src.get_num_frames (), units::samples (1000));
  const auto spans_after = src.get_spans ();
  ASSERT_EQ (spans_after.size (), 1);
  EXPECT_EQ (spans_after.front ().block, spans_before.front ().block);
}

// A failed write closes the writer, so the source keeps its content
// even when finish() is called afterwards.
TEST_F (FileAudioSourceTest, FailedWriteClosesTheWriter)
{
  const auto block_frames = static_cast<int64_t> (
    AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float)));
  const auto new_content =
    make_ramp_buffer (static_cast<int> (block_frames + 100), 5000.f);
  const auto new_rate = units::sample_rate (48000);

  // Discover the first new block's id so a corrupt file can occupy its
  // name.
  AudioBlockStore scratch (temp_dir / "scratch-blocks");
  const auto      first_id = scratch.write_block (
    new_content, new_rate, units::samples (0), units::samples (block_frames));
  std::filesystem::create_directories (store->get_blocks_directory ());
  const auto corrupt_path = store->get_blocks_directory () / first_id.hex;
  {
    std::ofstream corrupt (corrupt_path, std::ios::binary);
    corrupt << "corrupt";
  }

  FileAudioSource src (
    make_ramp_buffer (1000, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"failed_write_test", nullptr);
  src.set_store (store);
  src.flush_tail ();
  const auto old_block = src.get_spans ().front ().block;

  auto writer = src.write_content (new_rate);
  EXPECT_THROW (writer.append (new_content), ZrythmException);

  // The write would succeed now, but the writer stays closed.
  std::filesystem::remove (corrupt_path);
  EXPECT_THROW (writer.append (new_content), ZrythmException);
  EXPECT_THROW (writer.finish (), ZrythmException);

  EXPECT_EQ (src.get_samplerate (), project_sample_rate);
  EXPECT_EQ (src.get_num_frames (), units::samples (1000));
  const auto spans = src.get_spans ();
  ASSERT_EQ (spans.size (), 1);
  EXPECT_EQ (spans.front ().block, old_block);
}

// A write failure part-way through a flush leaves the manifest and the
// pending tail untouched.
TEST_F (FileAudioSourceTest, WriteFailureDuringFlushLeavesSourceUnchanged)
{
  const auto block_frames = static_cast<int64_t> (
    AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float)));
  const auto total_frames = block_frames * 2 + 1000;
  const auto buf = make_ramp_buffer (static_cast<int> (total_frames), 0.f);

  // Discover the second block's id so a corrupt file can occupy its name.
  AudioBlockStore scratch (temp_dir / "scratch-blocks");
  const auto      second_id = scratch.write_block (
    buf, project_sample_rate, units::samples (block_frames),
    units::samples (block_frames));
  std::filesystem::create_directories (store->get_blocks_directory ());
  std::ofstream corrupt (
    store->get_blocks_directory () / second_id.hex, std::ios::binary);
  corrupt << "corrupt";
  corrupt.close ();

  FileAudioSource src (
    buf, FileAudioSource::BitDepth::BIT_DEPTH_32, project_sample_rate,
    current_bpm, u8"flush_failure_test", nullptr);
  src.set_store (store);

  EXPECT_THROW (src.flush_tail (), ZrythmException);
  EXPECT_TRUE (src.get_spans ().empty ());
  EXPECT_TRUE (src.has_pending_tail ());
  EXPECT_EQ (src.get_num_frames (), units::samples (total_frames));

  // Removing the corrupt file lets the flush complete and recover.
  std::filesystem::remove (store->get_blocks_directory () / second_id.hex);
  src.flush_tail ();
  EXPECT_EQ (src.get_num_frames (), units::samples (total_frames));
  EXPECT_EQ (src.get_spans ().size (), 3);

  utils::audio::AudioBuffer result (2, 500);
  const auto                read = src.read_span (
    units::samples (block_frames + 123), units::samples (500), result);
  ASSERT_TRUE (read.has_value ()) << read.error ();
  for (int ch = 0; ch < 2; ++ch)
    {
      for (int i = 0; i < 500; ++i)
        {
          EXPECT_EQ (
            result.getSample (ch, i),
            buf.getSample (ch, static_cast<int> (block_frames) + 123 + i));
        }
    }
}

// Replacing a frame range shares the blocks outside it and references
// boundary blocks partially.
TEST_F (FileAudioSourceTest, ReplaceSpanSharesUntouchedBlocks)
{
  const auto block = static_cast<int64_t> (
    AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float)));
  const auto total = block * 4 + block / 2;
  const auto original = make_ramp_buffer (static_cast<int> (total), 0.f);

  FileAudioSource src (
    original, FileAudioSource::BitDepth::BIT_DEPTH_32, project_sample_rate,
    current_bpm, u8"replace_test", nullptr);
  src.set_store (store);
  src.flush_tail ();
  const auto old_spans = src.get_spans ();
  ASSERT_EQ (old_spans.size (), 5);

  const auto start = units::samples (block * 3 / 2);
  const auto old_len = units::samples (block * 5 / 4);
  const auto replacement = [&] {
    utils::audio::AudioBuffer buf (
      2, static_cast<int> (old_len.in (units::samples)));
    for (const auto ch : std::views::iota (0, buf.getNumChannels ()))
      {
        for (const auto i : std::views::iota (0, buf.getNumSamples ()))
          {
            buf.setSample (ch, i, 999.f);
          }
      }
    return buf;
  }();

  src.replace_span (start, old_len, replacement);

  EXPECT_EQ (src.get_num_frames (), units::samples (total));
  const auto new_spans = src.get_spans ();
  ASSERT_EQ (new_spans.size (), 7);
  // The first and last blocks are shared untouched; the blocks straddling
  // the range boundaries are referenced partially.
  EXPECT_EQ (new_spans.front ().block, old_spans.front ().block);
  EXPECT_EQ (new_spans.front ().num_frames, units::samples (block));
  EXPECT_EQ (new_spans.back ().block, old_spans.back ().block);
  EXPECT_TRUE (std::ranges::any_of (new_spans, [] (const auto &span) {
    return span.src_start_frame > units::samples (0);
  }));

  utils::audio::AudioBuffer result (2, static_cast<int> (total));
  const auto                read =
    src.read_span (units::samples (0), units::samples (total), result);
  ASSERT_TRUE (read.has_value ()) << read.error ();
  for (const auto ch : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (int64_t{ 0 }, total))
        {
          const auto in_replacement =
            i >= start.in (units::samples)
            && i < (start + old_len).in (units::samples);
          const auto expected =
            in_replacement ? 999.f : original.getSample (ch, static_cast<int> (i));
          EXPECT_EQ (result.getSample (ch, static_cast<int> (i)), expected);
        }
    }
}

// A replacement with a different length re-tiles the following spans.
TEST_F (FileAudioSourceTest, ReplaceSpanWithDifferentLengthRetiles)
{
  const auto block = static_cast<int64_t> (
    AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float)));
  const auto total = block * 4 + block / 2;
  const auto original = make_ramp_buffer (static_cast<int> (total), 0.f);

  FileAudioSource src (
    original, FileAudioSource::BitDepth::BIT_DEPTH_32, project_sample_rate,
    current_bpm, u8"replace_len_test", nullptr);
  src.set_store (store);
  src.flush_tail ();

  const auto                start = units::samples (block * 3 / 2);
  const auto                old_len = units::samples (block * 5 / 4);
  constexpr auto            new_len = 50000;
  utils::audio::AudioBuffer replacement (2, new_len);
  for (const auto ch : std::views::iota (0, replacement.getNumChannels ()))
    {
      for (const auto i : std::views::iota (0, replacement.getNumSamples ()))
        {
          replacement.setSample (ch, i, 888.f);
        }
    }

  src.replace_span (start, old_len, replacement);

  const auto new_total_raw = total - old_len.in (units::samples) + new_len;
  EXPECT_EQ (src.get_num_frames (), units::samples (new_total_raw));

  const auto                new_total = src.get_num_frames ();
  utils::audio::AudioBuffer result (
    2, static_cast<int> (new_total.in (units::samples)));
  const auto read = src.read_span (units::samples (0), new_total, result);
  ASSERT_TRUE (read.has_value ()) << read.error ();
  for (const auto ch : std::views::iota (0, 2))
    {
      for (
        const auto i :
        std::views::iota (int64_t{ 0 }, new_total.in (units::samples)))
        {
          const auto in_replacement =
            i >= start.in (units::samples)
            && i < start.in (units::samples) + new_len;
          const auto original_index =
            (i < start.in (units::samples))
              ? i
              : i - new_len + old_len.in (units::samples);
          const auto expected =
            in_replacement
              ? 888.f
              : original.getSample (ch, static_cast<int> (original_index));
          EXPECT_EQ (result.getSample (ch, static_cast<int> (i)), expected);
        }
    }
}

// Empty replacement frames delete the range.
TEST_F (FileAudioSourceTest, ReplaceSpanWithEmptyFramesDeletesRange)
{
  FileAudioSource src (
    make_ramp_buffer (1000, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"replace_del_test", nullptr);
  src.set_store (store);
  src.flush_tail ();
  const auto original = make_ramp_buffer (1000, 0.f);

  src.replace_span (
    units::samples (200), units::samples (500),
    utils::audio::AudioBuffer (2, 0));

  EXPECT_EQ (src.get_num_frames (), units::samples (500));
  utils::audio::AudioBuffer result (2, 500);
  const auto                read =
    src.read_span (units::samples (0), units::samples (500), result);
  ASSERT_TRUE (read.has_value ()) << read.error ();
  for (const auto ch : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, 200))
        {
          EXPECT_EQ (result.getSample (ch, i), original.getSample (ch, i));
        }
      for (const auto i : std::views::iota (200, 500))
        {
          EXPECT_EQ (result.getSample (ch, i), original.getSample (ch, i + 500));
        }
    }
}

// A write failure part-way through a replacement leaves the manifest
// untouched.
TEST_F (FileAudioSourceTest, ReplaceSpanWriteFailureLeavesSourceUnchanged)
{
  const auto block = static_cast<int64_t> (
    AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float)));
  const auto total = block * 4 + block / 2;
  const auto original = make_ramp_buffer (static_cast<int> (total), 0.f);

  FileAudioSource src (
    original, FileAudioSource::BitDepth::BIT_DEPTH_32, project_sample_rate,
    current_bpm, u8"replace_fail_test", nullptr);
  src.set_store (store);
  src.flush_tail ();
  const auto spans_before = src.get_spans ();
  const auto version = src.content_version ();

  const auto                start = units::samples (block * 3 / 2);
  const auto                old_len = units::samples (block * 5 / 4);
  utils::audio::AudioBuffer replacement (
    2, static_cast<int> (old_len.in (units::samples)));
  for (const auto ch : std::views::iota (0, replacement.getNumChannels ()))
    {
      for (const auto i : std::views::iota (0, replacement.getNumSamples ()))
        {
          replacement.setSample (ch, i, 999.f);
        }
    }

  // Discover the replacement's first block id so a corrupt file can
  // occupy its name.
  AudioBlockStore scratch (temp_dir / "scratch-blocks");
  const auto      new_id = scratch.write_block (
    replacement, project_sample_rate, units::samples (0),
    units::samples (block));
  std::ofstream corrupt (
    store->get_blocks_directory () / new_id.hex, std::ios::binary);
  corrupt << "corrupt";
  corrupt.close ();

  EXPECT_THROW (src.replace_span (start, old_len, replacement), ZrythmException);
  EXPECT_EQ (src.get_num_frames (), units::samples (total));
  EXPECT_EQ (src.content_version (), version);
  const auto spans_after = src.get_spans ();
  ASSERT_EQ (spans_after.size (), spans_before.size ());
  for (size_t i = 0; i < spans_before.size (); ++i)
    {
      EXPECT_EQ (spans_after[i].block, spans_before[i].block);
      EXPECT_EQ (spans_after[i].num_frames, spans_before[i].num_frames);
    }
}

// The content version counts the writes of the frames of a source: an
// empty source has version 0, and a source made from a buffer or loaded
// from a file has version 1.
TEST_F (FileAudioSourceTest, ContentVersionCountsTheWritesOfTheFrames)
{
  FileAudioSource empty (nullptr);
  EXPECT_EQ (empty.content_version (), 0);

  FileAudioSource from_buffer (
    make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"version_buffer_test", nullptr);
  EXPECT_EQ (from_buffer.content_version (), 1);

  FileAudioSource from_file (test_wav, project_sample_rate, nullptr);
  EXPECT_EQ (from_file.content_version (), 1);
}

// Reading frames and moving the pending frames to a block leave the
// content version as it is.
TEST_F (FileAudioSourceTest, ContentVersionStaysAfterReadsAndFlush)
{
  FileAudioSource src (
    make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"version_read_test", nullptr);
  src.set_store (store);
  ASSERT_TRUE (src.has_pending_tail ());

  src.flush_tail ();
  EXPECT_EQ (src.content_version (), 1);

  utils::audio::AudioBuffer result (2, 100);
  const auto                read =
    src.read_span (units::samples (0), units::samples (100), result);
  ASSERT_TRUE (read.has_value ()) << read.error ();
  EXPECT_EQ (src.content_version (), 1);
}

// Appending frames, replacing the content, replacing a span and finishing
// a content writer each advance the content version by one.
TEST_F (FileAudioSourceTest, ContentVersionAdvancesOnEveryWrite)
{
  FileAudioSource src (
    make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"version_write_test", nullptr);
  src.set_store (store);
  src.flush_tail ();
  auto version = src.content_version ();

  src.append_frames (make_ramp_buffer (10, 100.f));
  EXPECT_EQ (src.content_version (), version + 1);
  version = src.content_version ();

  src.set_content (make_ramp_buffer (50, 0.f), project_sample_rate);
  EXPECT_EQ (src.content_version (), version + 1);
  version = src.content_version ();

  src.replace_span (
    units::samples (10), units::samples (20), make_ramp_buffer (20, 7.f));
  EXPECT_EQ (src.content_version (), version + 1);
  version = src.content_version ();

  auto writer = src.write_content (project_sample_rate);
  writer.append (make_ramp_buffer (500, 3.f));
  // The source keeps its content until finish().
  EXPECT_EQ (src.content_version (), version);
  writer.finish ();
  EXPECT_EQ (src.content_version (), version + 1);
}

// A content writer that cannot finish leaves the content version as it
// is.
TEST_F (FileAudioSourceTest, ContentVersionStaysAfterAFinishIsRefused)
{
  FileAudioSource src (
    make_ramp_buffer (1000, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"version_refused_test", nullptr);
  src.set_store (store);
  src.flush_tail ();
  const auto version = src.content_version ();

  auto writer = src.write_content (project_sample_rate);
  writer.append (make_ramp_buffer (500, 3.f));
  src.set_store (std::make_shared<AudioBlockStore> (temp_dir / "other-blocks"));
  EXPECT_THROW (writer.finish (), ZrythmException);

  EXPECT_EQ (src.content_version (), version);
}

// A clone has the content version of its original.
TEST_F (FileAudioSourceTest, ContentVersionOfACloneEqualsTheOriginal)
{
  FileAudioSource src (
    make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"version_clone_test", nullptr);
  src.set_store (store);
  src.append_frames (make_ramp_buffer (10, 100.f));

  const auto clone = utils::clone_unique (src);

  EXPECT_EQ (clone->content_version (), src.content_version ());
}

// Deserializing a source into an object counts as one write of its
// frames.
TEST_F (FileAudioSourceTest, ContentVersionAdvancesWhenDeserialized)
{
  nlohmann::json j;
  {
    FileAudioSource src (
      make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
      project_sample_rate, current_bpm, u8"version_json_test", nullptr);
    j = src;
  }

  FileAudioSource deserialized (nullptr);
  EXPECT_EQ (deserialized.content_version (), 0);
  j.get_to (deserialized);
  EXPECT_EQ (deserialized.content_version (), 1);
  j.get_to (deserialized);
  EXPECT_EQ (deserialized.content_version (), 2);
}

// Appending frames emits framesAppended with the number of frames that the
// source had before.
TEST_F (FileAudioSourceTest, AppendFramesEmitsFramesAppendedWithTheFirstNewFrame)
{
  test_helpers::ScopedQCoreApplication app;

  FileAudioSource src (
    make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"signal_test", nullptr);
  src.set_store (store);

  QSignalSpy samples_spy (&src, &FileAudioSource::samplesChanged);
  QSignalSpy appended_spy (&src, &FileAudioSource::framesAppended);
  ASSERT_TRUE (samples_spy.isValid ());
  ASSERT_TRUE (appended_spy.isValid ());

  src.append_frames (make_ramp_buffer (10, 100.f));

  // The frames before the append did not change.
  EXPECT_EQ (samples_spy.size (), 0);
  ASSERT_EQ (appended_spy.size (), 1);
  EXPECT_EQ (
    appended_spy.at (0).at (0).value<units::sample_t> (), units::samples (100));
}

// A flush writes the pending frames to a block and leaves the samples of
// the source as they are, so it emits no signal.
TEST_F (FileAudioSourceTest, FlushesTheTailWithoutASignal)
{
  test_helpers::ScopedQCoreApplication app;

  FileAudioSource src (
    make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"flush_signal_test", nullptr);
  src.set_store (store);
  ASSERT_TRUE (src.has_pending_tail ());

  QSignalSpy samples_spy (&src, &FileAudioSource::samplesChanged);
  QSignalSpy appended_spy (&src, &FileAudioSource::framesAppended);
  ASSERT_TRUE (samples_spy.isValid ());
  ASSERT_TRUE (appended_spy.isValid ());

  src.flush_tail ();
  ASSERT_FALSE (src.has_pending_tail ());

  EXPECT_EQ (samples_spy.size (), 0);
  EXPECT_EQ (appended_spy.size (), 0);
}

// A receiver on another thread gets framesAppended with the number of
// frames that the source had before the append.
TEST_F (FileAudioSourceTest, FramesAppendedReachesAReceiverOnAnotherThread)
{
  test_helpers::ScopedQCoreApplication app;

  FileAudioSource src (
    make_ramp_buffer (100, 0.f), FileAudioSource::BitDepth::BIT_DEPTH_32,
    project_sample_rate, current_bpm, u8"queued_signal_test", nullptr);
  src.set_store (store);

  std::atomic<int64_t> received_first_new_frame{ -1 };
  QThread              receiver_thread;
  QObject              receiver_context;
  receiver_context.moveToThread (&receiver_thread);
  receiver_thread.start ();
  const bool connected = static_cast<bool> (QObject::connect (
    &src, &FileAudioSource::framesAppended, &receiver_context,
    [&received_first_new_frame] (units::sample_t first_new_frame) {
      received_first_new_frame.store (first_new_frame.in (units::samples));
    }));

  src.append_frames (make_ramp_buffer (10, 100.f));

  const bool received = QTest::qWaitFor ([&] {
    return received_first_new_frame.load () >= 0;
  });
  receiver_thread.quit ();
  receiver_thread.wait ();
  ASSERT_TRUE (connected);
  EXPECT_TRUE (received);
  EXPECT_EQ (received_first_new_frame.load (), 100);
}

} // namespace zrythm::dsp
