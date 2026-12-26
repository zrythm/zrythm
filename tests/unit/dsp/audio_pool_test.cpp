// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
#include <latch>
#include <numbers>
#include <optional>
#include <ranges>
#include <semaphore>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

#include "dsp/audio_block_store.h"
#include "dsp/audio_pool.h"
#include "dsp/file_audio_source.h"
#include "utils/audio.h"
#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/resampler.h"
#include "utils/serialization.h"
#include "utils/utf8_string.h"

#include <QFuture>
#include <QThreadPool>
#include <QtConcurrent>

#include "helpers/scoped_qcoreapplication.h"

using zrythm::utils::ZrythmException;

#include <fmt/format.h>
#include <gtest/gtest.h>

namespace zrythm::dsp
{
class AudioPoolTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    temp_dir_obj = zrythm::utils::io::make_tmp_dir ();
    temp_dir =
      utils::Utf8String::from_qstring (temp_dir_obj->path ()).to_path ();
    pool_dir = temp_dir / "pool";
    backup_dir = temp_dir / "backup-pool";

    path_getter = [this] () { return pool_dir; };
    sample_rate_getter = [] { return units::sample_rate (44100); };
    audio_pool =
      std::make_unique<AudioPool> (registry, path_getter, sample_rate_getter);
  }

  void TearDown () override
  {
    audio_pool.reset ();
    // QTemporaryDir auto-removes when destroyed, no manual cleanup needed
  }

  FileAudioSourceUuidReference
  make_source (const utils::Utf8String &name, int num_frames)
  {
    auto ref = utils::create_object<FileAudioSource> (
      registry, utils::audio::AudioBuffer (2, num_frames),
      FileAudioSource::BitDepth::BIT_DEPTH_32, units::sample_rate (44100),
      units::bpm (120.0), name, nullptr);
    ref.get_object_as<FileAudioSource> ()->set_store (
      audio_pool->get_block_store ());
    return ref;
  }

  /**
   * Creates a source holding a stereo tone of @p num_frames frames at
   * 48 kHz and writes its blocks.
   */
  FileAudioSourceUuidReference
  make_tone_source (const utils::Utf8String &name, int num_frames, float frequency)
  {
    auto ref = utils::create_object<FileAudioSource> (
      registry, make_tone_buffer (num_frames, frequency),
      FileAudioSource::BitDepth::BIT_DEPTH_32, units::sample_rate (48000),
      units::bpm (120.0), name, nullptr);
    auto * source = ref.get_object_as<FileAudioSource> ();
    source->set_store (audio_pool->get_block_store ());
    source->flush_tail ();
    return ref;
  }

  /** Returns a stereo tone of @p num_frames frames at 48 kHz. */
  static utils::audio::AudioBuffer
  make_tone_buffer (int num_frames, float frequency)
  {
    constexpr auto            two_pi = 2.f * std::numbers::pi_v<float>;
    utils::audio::AudioBuffer buf (2, num_frames);
    for (const auto ch : std::views::iota (0, 2))
      {
        const auto harmonic = static_cast<float> (ch + 1);
        for (const auto i : std::views::iota (0, num_frames))
          {
            const auto frame = static_cast<float> (i);
            buf.setSample (
              ch, i,
              0.5f * std::sin (two_pi * frequency * harmonic * frame / 48000.f));
          }
      }
    return buf;
  }

  /**
   * Copies the blocks of the sources into @p dest_blocks_dir, as a
   * save to another directory does.
   */
  bool copy_blocks_to (const std::filesystem::path &dest_blocks_dir) const
  {
    return AudioPool::copy_referenced_blocks (
      audio_pool->collect_referenced_blocks (),
      audio_pool->get_blocks_directory (), dest_blocks_dir);
  }

  /** Frame count that spans three stereo blocks (two full, one partial). */
  static constexpr auto kMultiBlockFrames =
    2 * (AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float))) + 500;

  /**
   * Writes @p num block files into @p blocks_dir and returns their ids.
   * Each file holds its id as text.
   */
  static std::vector<BlockId>
  make_block_files (const std::filesystem::path &blocks_dir, std::size_t num)
  {
    std::filesystem::create_directories (blocks_dir);
    std::vector<BlockId> ids;
    for (const auto i : std::views::iota (0uz, num))
      {
        const BlockId id{ fmt::format ("{:0>64x}", i) };
        utils::io::set_file_contents (
          blocks_dir / id.hex,
          utils::Utf8String::from_utf8_encoded_string (id.hex));
        ids.push_back (id);
      }
    return ids;
  }

  /** Returns @p ids as a set. */
  static std::unordered_set<BlockId, BlockIdHash> to_block_set (const auto &ids)
  {
    return ids | std::ranges::to<std::unordered_set<BlockId, BlockIdHash>> ();
  }

  /** Returns the sorted names of the files in @p dir. */
  static std::set<std::string> file_names_in (const std::filesystem::path &dir)
  {
    return std::ranges::subrange (
             std::filesystem::directory_iterator (dir),
             std::filesystem::directory_iterator ())
           | std::views::transform ([] (const auto &entry) {
               return utils::Utf8String::from_path (entry.path ().filename ())
                 .str ();
             })
           | std::ranges::to<std::set> ();
  }

  /** Returns the contents of @p path. */
  static std::string file_contents_of (const std::filesystem::path &path)
  {
    const auto contents = utils::io::read_file_contents (path);
    return utils::Utf8String::from_utf8_encoded_string (
             std::string_view (
               contents.constData (), static_cast<size_t> (contents.size ())))
      .str ();
  }

  /** Returns the hex names of @p ids. */
  static std::set<std::string> hex_names_of (const auto &ids)
  {
    return ids | std::views::transform ([] (const BlockId &id) { return id.hex; })
           | std::ranges::to<std::set> ();
  }

  /** Returns the hex names of the blocks of @p source. */
  static std::set<std::string> block_hexes_of (const FileAudioSource &source)
  {
    return source.get_spans ()
           | std::views::transform ([] (const FileAudioSource::BlockSpan &span) {
               return span.block.hex;
             })
           | std::ranges::to<std::set> ();
  }

  // Qt creates no global thread pool after an application object was
  // destroyed, so one must be alive when the pool is used
  test_helpers::ScopedQCoreApplication application_;
  std::unique_ptr<QTemporaryDir>       temp_dir_obj;
  std::filesystem::path                temp_dir;
  std::filesystem::path                pool_dir;
  std::filesystem::path                backup_dir;
  utils::ObjectRegistry                registry;
  AudioPool::ProjectPoolPathGetter     path_getter;
  AudioPool::SampleRateGetter          sample_rate_getter;
  std::unique_ptr<AudioPool>           audio_pool;
};

TEST_F (AudioPoolTest, Construction)
{
  EXPECT_NE (audio_pool, nullptr);
}

// A cloned pool resolves its block store through its own
// constructor-injected getters.
TEST_F (AudioPoolTest, ClonedPoolUsesItsOwnGetters)
{
  const auto other_dir = temp_dir / "other-pool";
  const auto clone = utils::clone_unique (
    *audio_pool, utils::ObjectCloneType::Snapshot, registry,
    [other_dir] () { return other_dir; }, sample_rate_getter);

  EXPECT_EQ (
    clone->get_block_store ()->get_blocks_directory (), other_dir / "blocks");
}

TEST_F (AudioPoolTest, FlushPendingTailsWritesBlocks)
{
  auto   ref = make_source (u8"test_clip", 100);
  auto * source = ref.get_object_as<FileAudioSource> ();
  ASSERT_TRUE (source->has_pending_tail ());

  audio_pool->flush_pending_tails ();

  EXPECT_FALSE (source->has_pending_tail ());
  EXPECT_EQ (source->get_num_frames (), units::samples (100));
  EXPECT_EQ (source->get_spans ().size (), 1);
  EXPECT_EQ (audio_pool->get_block_store ()->get_all_block_ids ().size (), 1);
}

TEST_F (AudioPoolTest, InitLoadedWiresStoreToSources)
{
  auto ref = make_source (u8"test_clip", 100);
  audio_pool->flush_pending_tails ();
  auto * source = ref.get_object_as<FileAudioSource> ();

  // Simulate loading with a fresh pool.
  AudioPool new_pool (registry, path_getter, sample_rate_getter);
  EXPECT_NO_THROW (new_pool.init_loaded ());

  // The source reads back through the new pool's store.
  utils::audio::AudioBuffer frames (2, 100);
  const auto                read =
    source->read_span (units::samples (0), units::samples (100), frames);
  EXPECT_TRUE (read.has_value ()) << read.error ();
}

TEST_F (AudioPoolTest, InitLoadedRematerializesOnRateChange)
{
  const auto ref = utils::create_object<FileAudioSource> (
    registry, utils::audio::AudioBuffer (2, 100),
    FileAudioSource::BitDepth::BIT_DEPTH_32, units::sample_rate (48000),
    units::bpm (120.0), u8"rate_test", nullptr);
  auto * source = ref.get_object_as<FileAudioSource> ();
  source->set_store (audio_pool->get_block_store ());
  audio_pool->flush_pending_tails ();
  const auto old_blocks = audio_pool->get_block_store ()->get_all_block_ids ();

  // Load with the pool running at 44.1 kHz.
  AudioPool new_pool (registry, path_getter, sample_rate_getter);
  ASSERT_NO_THROW (new_pool.init_loaded ());

  EXPECT_EQ (source->get_samplerate (), units::sample_rate (44100));
  // 100 frames at 48 kHz become ~92 frames at 44.1 kHz.
  EXPECT_NEAR (source->get_num_frames ().in (units::samples), 92, 2);

  // The old-rate blocks become orphans and are swept; only the rematerialized
  // block remains.
  new_pool.sweep_unused_blocks ();
  const auto new_blocks = audio_pool->get_block_store ()->get_all_block_ids ();
  EXPECT_EQ (new_blocks.size (), 1);
  EXPECT_FALSE (new_blocks.front () == old_blocks.front ());
}

// Rematerializing several sources at a time gives the same blocks as
// rematerializing them one after another.
TEST_F (AudioPoolTest, InitLoadedWithWorkersMatchesOneWorker)
{
  const auto source_rate = units::sample_rate (48000);
  const auto num_frames = static_cast<int> (kMultiBlockFrames);
  const auto block_hexes = [] (const FileAudioSource &source) {
    return source.get_spans ()
           | std::views::transform (&FileAudioSource::BlockSpan::block)
           | std::views::transform (&BlockId::hex)
           | std::ranges::to<std::vector> ();
  };

  std::vector<nlohmann::json>               manifests;
  std::vector<FileAudioSourceUuidReference> refs;
  for (const auto i : std::views::iota (0, 6))
    {
      auto ref = utils::create_object<FileAudioSource> (
        registry,
        make_tone_buffer (num_frames, 110.f * static_cast<float> (i + 1)),
        FileAudioSource::BitDepth::BIT_DEPTH_32, source_rate, units::bpm (120.0),
        utils::Utf8String::from_utf8_encoded_string (
          fmt::format ("workers_source_{}", i)),
        nullptr);
      auto * source = ref.get_object_as<FileAudioSource> ();
      source->set_store (audio_pool->get_block_store ());
      audio_pool->flush_pending_tails ();
      manifests.emplace_back (*source);
      refs.push_back (std::move (ref));
    }

  AudioPool one_worker_pool (registry, path_getter, sample_rate_getter);
  one_worker_pool.init_loaded (1);
  std::vector<std::vector<std::string>> one_worker_hexes;
  for (const auto &ref : refs)
    {
      const auto &source = *ref.get_object_as<FileAudioSource> ();
      ASSERT_EQ (source.get_samplerate (), units::sample_rate (44100));
      // Resampled to 44.1 kHz, the content still spans more than one block.
      ASSERT_GE (source.get_spans ().size (), 2u);
      one_worker_hexes.push_back (block_hexes (source));
    }

  // Put the sources back to the state they were loaded in.
  for (const auto i : std::views::iota (size_t{ 0 }, refs.size ()))
    {
      manifests[i].get_to (*refs[i].get_object_as<FileAudioSource> ());
    }
  // Remove the blocks of the first run so the second run writes its own.
  audio_pool->sweep_unused_blocks ();

  AudioPool many_workers_pool (registry, path_getter, sample_rate_getter);
  many_workers_pool.init_loaded (8);
  for (const auto i : std::views::iota (size_t{ 0 }, refs.size ()))
    {
      EXPECT_EQ (
        block_hexes (*refs[i].get_object_as<FileAudioSource> ()),
        one_worker_hexes[i]);
    }
}

// A source spanning several blocks is rematerialized to the same
// samples a single resampling of its whole content gives.
TEST_F (AudioPoolTest, InitLoadedMatchesWholeBufferResample)
{
  const auto num_frames = static_cast<int> (kMultiBlockFrames);
  const auto original = make_tone_buffer (num_frames, 440.f);
  const auto ref = utils::create_object<FileAudioSource> (
    registry, original, FileAudioSource::BitDepth::BIT_DEPTH_32,
    units::sample_rate (48000), units::bpm (120.0), u8"stream_test", nullptr);
  auto * source = ref.get_object_as<FileAudioSource> ();
  source->set_store (audio_pool->get_block_store ());
  audio_pool->flush_pending_tails ();
  ASSERT_EQ (source->get_spans ().size (), 3);

  AudioPool new_pool (registry, path_getter, sample_rate_getter);
  new_pool.init_loaded (4);

  Resampler resampler (48000, 44100, 2, Resampler::Quality::High);
  utils::audio::AudioBuffer expected;
  utils::audio::AudioBuffer held;
  resampler.process (original, expected);
  resampler.flush (held);

  const auto total = expected.getNumSamples () + held.getNumSamples ();
  ASSERT_EQ (source->get_num_frames (), units::samples (total));
  utils::audio::AudioBuffer result (2, total);
  const auto                read =
    source->read_span (units::samples (0), units::samples (total), result);
  ASSERT_TRUE (read.has_value ()) << read.error ();
  for (const auto ch : std::views::iota (0, 2))
    {
      const auto * actual = result.getReadPointer (ch);
      EXPECT_TRUE (
        std::ranges::equal (
          std::span (actual, static_cast<size_t> (expected.getNumSamples ())),
          std::span (
            expected.getReadPointer (ch),
            static_cast<size_t> (expected.getNumSamples ()))))
        << "Mismatch in the frames of process() on channel " << ch;
      EXPECT_TRUE (
        std::ranges::equal (
          std::span (
            actual + expected.getNumSamples (),
            static_cast<size_t> (held.getNumSamples ())),
          std::span (
            held.getReadPointer (ch),
            static_cast<size_t> (held.getNumSamples ()))))
        << "Mismatch in the frames of flush() on channel " << ch;
    }
}

// An empty source takes the new sample rate and stays empty.
TEST_F (AudioPoolTest, InitLoadedRematerializesAnEmptySource)
{
  const auto ref = utils::create_object<FileAudioSource> (
    registry, FileAudioSource::BitDepth::BIT_DEPTH_32,
    units::sample_rate (48000), units::bpm (120.0), u8"empty_test", nullptr);
  auto * source = ref.get_object_as<FileAudioSource> ();
  source->set_store (audio_pool->get_block_store ());
  audio_pool->flush_pending_tails ();
  ASSERT_EQ (source->get_num_frames (), units::samples (0));

  AudioPool new_pool (registry, path_getter, sample_rate_getter);
  EXPECT_NO_THROW (new_pool.init_loaded (4));

  EXPECT_EQ (source->get_samplerate (), units::sample_rate (44100));
  EXPECT_EQ (source->get_num_frames (), units::samples (0));
  EXPECT_TRUE (source->get_spans ().empty ());
  EXPECT_FALSE (source->has_pending_tail ());
}

// A source that cannot be read makes init_loaded() throw and leaves
// that source unchanged, whatever the other workers did.
TEST_F (AudioPoolTest, InitLoadedWithWorkersReportsAFailingSource)
{
  const auto num_frames = static_cast<int> (kMultiBlockFrames);
  std::vector<FileAudioSourceUuidReference>            refs;
  std::vector<std::vector<FileAudioSource::BlockSpan>> original_spans;
  for (const auto i : std::views::iota (0, 6))
    {
      auto ref = utils::create_object<FileAudioSource> (
        registry,
        make_tone_buffer (num_frames, 110.f * static_cast<float> (i + 1)),
        FileAudioSource::BitDepth::BIT_DEPTH_32, units::sample_rate (48000),
        units::bpm (120.0),
        utils::Utf8String::from_utf8_encoded_string (
          fmt::format ("failing_source_{}", i)),
        nullptr);
      ref.get_object_as<FileAudioSource> ()->set_store (
        audio_pool->get_block_store ());
      audio_pool->flush_pending_tails ();
      original_spans.push_back (
        ref.get_object_as<FileAudioSource> ()->get_spans ());
      refs.push_back (std::move (ref));
    }

  // Make one source unreadable by replacing its first block file.
  auto *     failing = refs.front ().get_object_as<FileAudioSource> ();
  const auto failing_spans = failing->get_spans ();
  ASSERT_FALSE (failing_spans.empty ());
  const auto corrupt_path =
    audio_pool->get_block_store ()->get_blocks_directory ()
    / failing_spans.front ().block.hex;
  std::filesystem::remove (corrupt_path);
  {
    std::ofstream corrupt (corrupt_path, std::ios::binary);
    corrupt << "corrupt";
  }

  AudioPool new_pool (registry, path_getter, sample_rate_getter);
  EXPECT_THROW (new_pool.init_loaded (8), ZrythmException);

  EXPECT_EQ (failing->get_samplerate (), units::sample_rate (48000));
  EXPECT_EQ (failing->get_spans ().size (), failing_spans.size ());
  EXPECT_EQ (failing->get_spans ().front ().block, failing_spans.front ().block);

  // Every other source is either untouched or completely rematerialized.
  for (const auto i : std::views::iota (size_t{ 1 }, refs.size ()))
    {
      const auto &source = *refs[i].get_object_as<FileAudioSource> ();
      if (source.get_samplerate () == units::sample_rate (48000))
        {
          EXPECT_EQ (source.get_spans ().size (), original_spans[i].size ())
            << "source " << i;
        }
      else
        {
          EXPECT_EQ (source.get_samplerate (), units::sample_rate (44100));
          EXPECT_FALSE (source.get_spans ().empty ());
        }
    }
}

// init_loaded() finishes when every thread of the global thread pool is
// taken: the calling thread then rematerializes the sources by itself
TEST_F (AudioPoolTest, InitLoadedFinishesWhenTheThreadPoolIsFull)
{
  // Take every thread of the pool with blocked tasks
  auto *                     pool = QThreadPool::globalInstance ();
  const auto                 num_threads = pool->maxThreadCount ();
  std::latch                 threads_started (num_threads);
  std::latch                 release_threads (1);
  std::vector<QFuture<void>> pool_holders;
  pool_holders.reserve (static_cast<size_t> (num_threads));
  for (const auto _ : std::views::iota (0, num_threads))
    {
      pool_holders.push_back (QtConcurrent::run ([&] {
        threads_started.count_down ();
        release_threads.wait ();
      }));
    }
  threads_started.wait ();

  std::vector<FileAudioSourceUuidReference> refs;
  for (const auto i : std::views::iota (0, 3))
    {
      auto ref = utils::create_object<FileAudioSource> (
        registry, make_tone_buffer (5000, 110.f * static_cast<float> (i + 1)),
        FileAudioSource::BitDepth::BIT_DEPTH_32, units::sample_rate (48000),
        units::bpm (120.0),
        utils::Utf8String::from_utf8_encoded_string (
          fmt::format ("full_pool_source_{}", i)),
        nullptr);
      ref.get_object_as<FileAudioSource> ()->set_store (
        audio_pool->get_block_store ());
      audio_pool->flush_pending_tails ();
      refs.push_back (std::move (ref));
    }

  AudioPool new_pool (registry, path_getter, sample_rate_getter);
  EXPECT_NO_THROW (new_pool.init_loaded (8));
  for (const auto &ref : refs)
    {
      EXPECT_EQ (
        ref.get_object_as<FileAudioSource> ()->get_samplerate (),
        units::sample_rate (44100));
    }

  release_threads.count_down ();
  for (auto &pool_holder : pool_holders)
    {
      pool_holder.waitForFinished ();
    }
}

TEST_F (AudioPoolTest, RemoveUnusedSweepsOrphanBlocks)
{
  auto used_ref = make_source (u8"used_clip", 100);
  std::optional<FileAudioSourceUuidReference> unused_ref (
    make_source (u8"unused_clip", 50));
  audio_pool->flush_pending_tails ();
  ASSERT_EQ (audio_pool->get_block_store ()->get_all_block_ids ().size (), 2);

  // Dropping the reference removes the source from the registry.
  const auto unused_block_id =
    unused_ref->get_object_as<FileAudioSource> ()->get_spans ().front ().block;
  unused_ref.reset ();

  audio_pool->sweep_unused_blocks ();

  const auto remaining = audio_pool->get_block_store ()->get_all_block_ids ();
  ASSERT_EQ (remaining.size (), 1);
  EXPECT_EQ (
    remaining.front (),
    used_ref.get_object_as<FileAudioSource> ()->get_spans ().front ().block);
  EXPECT_NE (remaining.front (), unused_block_id);
}

// A save to another directory copies the blocks of the sources into the
// pool of that directory, and a backup prunes that pool down to them
TEST_F (AudioPoolTest, CopyReferencedBlocksAndPruneAnotherDirectory)
{
  auto ref = make_source (u8"test_clip", 100);
  audio_pool->flush_pending_tails ();

  const auto backup_store_dir = backup_dir / "blocks";
  ASSERT_TRUE (copy_blocks_to (backup_store_dir));
  const auto * source = ref.get_object_as<FileAudioSource> ();
  const auto   block_id = source->get_spans ().front ().block;
  EXPECT_TRUE (std::filesystem::exists (backup_store_dir / block_id.hex));

  // A stale file in the backup blocks directory gets pruned.
  std::ofstream stale (backup_store_dir / std::string (64, 'a'));
  stale.close ();
  AudioPool::remove_unused_in_directory (
    audio_pool->collect_referenced_blocks (), backup_store_dir);
  EXPECT_FALSE (
    std::filesystem::exists (backup_store_dir / std::string (64, 'a')));
}

// The Save As sequence: blocks are copied to the new project's pool, then
// the pool moves to the new directory
TEST_F (AudioPoolTest, MoveToAnotherDirectoryCopiesAndRewires)
{
  auto ref = make_source (u8"test_clip", 100);
  audio_pool->flush_pending_tails ();
  auto *     source = ref.get_object_as<FileAudioSource> ();
  const auto block_hex = source->get_spans ().front ().block.hex;

  const auto new_pool_dir = temp_dir / "moved-pool";
  ASSERT_TRUE (copy_blocks_to (new_pool_dir / "blocks"));
  ASSERT_TRUE (std::filesystem::exists (new_pool_dir / "blocks" / block_hex));

  pool_dir = new_pool_dir;
  audio_pool->rebuild_block_store ();
  EXPECT_EQ (
    audio_pool->get_block_store ()->get_blocks_directory (),
    new_pool_dir / "blocks");

  // The source reads through the new store, where the block was copied.
  utils::audio::AudioBuffer frames (2, 100);
  const auto                read =
    source->read_span (units::samples (0), units::samples (100), frames);
  EXPECT_TRUE (read.has_value ()) << read.error ();

  // New writes land in the new pool directory.
  auto ref2 = make_source (u8"test_clip2", 50);
  audio_pool->flush_pending_tails ();
  const auto block_hex_2 =
    ref2.get_object_as<FileAudioSource> ()->get_spans ().front ().block.hex;
  EXPECT_TRUE (std::filesystem::exists (new_pool_dir / "blocks" / block_hex_2));
}

// Blocks written to the old pool after a save copied it (recording
// continuing during Save As) are migrated when the pool moves.
TEST_F (AudioPoolTest, RebuildMigratesBlocksWrittenAfterPoolCopy)
{
  auto ref = make_source (u8"test_clip", 100);
  audio_pool->flush_pending_tails ();

  const auto new_pool_dir = temp_dir / "moved-pool";
  ASSERT_TRUE (copy_blocks_to (new_pool_dir / "blocks"));

  // Recording continues into the old store after the copy.
  utils::audio::AudioBuffer more (2, 50);
  ref.get_object_as<FileAudioSource> ()->append_frames (more);

  pool_dir = new_pool_dir;
  audio_pool->rebuild_block_store ();

  // Everything written before the move is readable through the new store.
  auto *                    source = ref.get_object_as<FileAudioSource> ();
  const auto                total = source->get_num_frames ();
  utils::audio::AudioBuffer frames (
    2, static_cast<int> (total.in (units::samples)));
  const auto read = source->read_span (units::samples (0), total, frames);
  EXPECT_TRUE (read.has_value ()) << read.error ();
  EXPECT_EQ (source->get_spans ().size (), 2);
  for (const auto &span : source->get_spans ())
    {
      EXPECT_TRUE (
        std::filesystem::exists (new_pool_dir / "blocks" / span.block.hex));
    }

  // The next save's block copy finds every referenced block in the
  // pool's own directory.
  EXPECT_NO_THROW (
    static_cast<void> (copy_blocks_to (temp_dir / "other-pool" / "blocks")));
}

// A project that starts from the file of another project directory reads
// the blocks of its sources from its own pool; the other directory is
// only read
TEST_F (AudioPoolTest, ImportReferencedBlocksFromAnotherPool)
{
  auto ref = make_source (u8"test_clip", 100);
  audio_pool->flush_pending_tails ();
  auto *     source = ref.get_object_as<FileAudioSource> ();
  const auto block_hex = source->get_spans ().front ().block.hex;

  // A fresh pool in another directory, as after a load
  const auto other_dir = temp_dir / "other-project" / "pool";
  AudioPool  new_pool (
    registry, [other_dir] { return other_dir; }, sample_rate_getter);
  new_pool.import_referenced_blocks_from (pool_dir / "blocks");

  EXPECT_TRUE (std::filesystem::exists (other_dir / "blocks" / block_hex));
  // The source directory is only read
  EXPECT_TRUE (std::filesystem::exists (pool_dir / "blocks" / block_hex));

  // The source reads through the new pool
  EXPECT_NO_THROW (new_pool.init_loaded ());
  utils::audio::AudioBuffer frames (2, 100);
  const auto                read =
    source->read_span (units::samples (0), units::samples (100), frames);
  EXPECT_TRUE (read.has_value ()) << read.error ();
}

// A source pool without a referenced block is refused, and the importing
// pool's directory stays uncreated
TEST_F (AudioPoolTest, ImportRefusesABlockMissingFromTheSourcePool)
{
  const auto ref = make_source (u8"test_clip", 100);
  audio_pool->flush_pending_tails ();
  const auto block_hex =
    ref.get_object_as<FileAudioSource> ()->get_spans ().front ().block.hex;
  // The block of the source is in the pool of the source, so only the
  // incomplete directory lacks it
  ASSERT_TRUE (std::filesystem::exists (pool_dir / "blocks" / block_hex));

  const auto other_dir = temp_dir / "other-project" / "pool";
  AudioPool  new_pool (
    registry, [other_dir] { return other_dir; }, sample_rate_getter);
  const auto incomplete_dir = temp_dir / "incomplete-pool" / "blocks";
  std::filesystem::create_directories (incomplete_dir);

  EXPECT_THROW (
    new_pool.import_referenced_blocks_from (incomplete_dir), ZrythmException);
  EXPECT_FALSE (std::filesystem::exists (other_dir));
}

// A registry without blocks imports nothing and creates no directory
TEST_F (AudioPoolTest, ImportWithNoReferencedBlocksCreatesNothing)
{
  utils::ObjectRegistry empty_registry;
  const auto            other_dir = temp_dir / "other-project" / "pool";
  AudioPool             new_pool (
    empty_registry, [other_dir] { return other_dir; }, sample_rate_getter);

  EXPECT_NO_THROW (new_pool.import_referenced_blocks_from (
    temp_dir / "no-such-pool" / "blocks"));
  EXPECT_FALSE (std::filesystem::exists (other_dir));
}

// The blocks directory of the pool follows the pool path, and asking
// for it writes nothing to the disk
TEST_F (AudioPoolTest, GetBlocksDirectoryFollowsThePoolPath)
{
  const auto new_pool_dir = temp_dir / "moved-pool";
  pool_dir = new_pool_dir;
  ASSERT_EQ (audio_pool->get_blocks_directory (), new_pool_dir / "blocks");
  EXPECT_FALSE (std::filesystem::exists (new_pool_dir));

  // The store of the pool lives in that directory.
  EXPECT_EQ (
    audio_pool->get_block_store ()->get_blocks_directory (),
    audio_pool->get_blocks_directory ());
}

// The referenced blocks are the blocks of the sources; the pending tail
// data of a source joins them once the source is flushed
TEST_F (AudioPoolTest, CollectReferencedBlocksReturnsTheBlocksOfTheSources)
{
  const auto ref_a =
    make_tone_source (u8"a", static_cast<int> (kMultiBlockFrames), 440.f);
  const auto   ref_b = make_source (u8"b", 100);
  const auto * b = ref_b.get_object_as<FileAudioSource> ();
  ASSERT_TRUE (b->has_pending_tail ());
  const auto blocks_of_a =
    block_hexes_of (*ref_a.get_object_as<FileAudioSource> ());

  EXPECT_EQ (
    hex_names_of (audio_pool->collect_referenced_blocks ()), blocks_of_a);

  audio_pool->flush_pending_tails ();
  auto expected = blocks_of_a;
  expected.insert_range (block_hexes_of (*b));
  EXPECT_EQ (hex_names_of (audio_pool->collect_referenced_blocks ()), expected);
}

// A block that is already in the destination directory is not copied
// again
TEST_F (AudioPoolTest, CopyReferencedBlocksKeepsABlockAlreadyAtTheDestination)
{
  const auto src_dir = temp_dir / "src-blocks";
  const auto dest_dir = temp_dir / "dest-blocks";
  const auto ids = make_block_files (src_dir, 3);
  const auto existing_path = dest_dir / ids.front ().hex;
  std::filesystem::create_directories (dest_dir);
  utils::io::set_file_contents (
    existing_path, utils::Utf8String::from_utf8_encoded_string ("existing"));

  EXPECT_TRUE (
    AudioPool::copy_referenced_blocks (to_block_set (ids), src_dir, dest_dir));

  EXPECT_EQ (file_names_in (dest_dir), hex_names_of (ids));
  EXPECT_EQ (file_contents_of (existing_path), "existing");
  for (const auto &id : ids | std::views::drop (1))
    {
      EXPECT_EQ (file_contents_of (dest_dir / id.hex), id.hex);
    }
}

// The progress callback runs after every block of the set, after a block
// found in the destination directory as well
TEST_F (AudioPoolTest, CopyReferencedBlocksReportsEveryBlock)
{
  const auto src_dir = temp_dir / "src-blocks";
  const auto dest_dir = temp_dir / "dest-blocks";
  const auto ids = make_block_files (src_dir, 4);
  std::filesystem::create_directories (dest_dir);
  utils::io::copy_file (dest_dir / ids.front ().hex, src_dir / ids.front ().hex);

  std::vector<std::pair<std::size_t, std::size_t>> reports;
  const bool completed = AudioPool::copy_referenced_blocks (
    to_block_set (ids), src_dir, dest_dir,
    [&reports] (std::size_t blocks_done, std::size_t blocks_total) {
      reports.emplace_back (blocks_done, blocks_total);
      return true;
    });

  EXPECT_TRUE (completed);
  EXPECT_EQ (file_names_in (dest_dir), hex_names_of (ids));
  const std::vector<std::pair<std::size_t, std::size_t>> expected{
    { 1, 4 },
    { 2, 4 },
    { 3, 4 },
    { 4, 4 },
  };
  EXPECT_EQ (reports, expected);
}

// A progress callback that returns false ends the copy after the block
// it reported
TEST_F (AudioPoolTest, CopyReferencedBlocksStopsWhenTheCallbackReturnsFalse)
{
  const auto src_dir = temp_dir / "src-blocks";
  const auto dest_dir = temp_dir / "dest-blocks";
  const auto ids = make_block_files (src_dir, 4);

  std::size_t calls = 0;
  const bool  completed = AudioPool::copy_referenced_blocks (
    to_block_set (ids), src_dir, dest_dir,
    [&calls] (std::size_t, std::size_t) { return ++calls < 2; });

  EXPECT_FALSE (completed);
  EXPECT_EQ (calls, 2uz);
  const auto copied = file_names_in (dest_dir);
  ASSERT_EQ (copied.size (), 2uz);
  for (const auto &name : copied)
    {
      EXPECT_TRUE (to_block_set (ids).contains (BlockId{ name }));
    }
}

// An id that is not a valid block file name is refused before a file is
// touched
TEST_F (AudioPoolTest, CopyReferencedBlocksRefusesAnInvalidBlockId)
{
  const auto src_dir = temp_dir / "a" / "src-blocks";
  const auto dest_dir = temp_dir / "b" / "dest-blocks";
  const auto ids = make_block_files (src_dir, 2);
  auto       referenced = to_block_set (ids);
  // Relative to src_dir the id names an existing file; relative to
  // dest_dir it names a file outside the blocks directory.
  utils::io::set_file_contents (
    temp_dir / "a" / "secret",
    utils::Utf8String::from_utf8_encoded_string ("secret"));
  referenced.insert (BlockId{ "../secret" });

  EXPECT_THROW (
    static_cast<void> (
      AudioPool::copy_referenced_blocks (referenced, src_dir, dest_dir)),
    ZrythmException);
  EXPECT_FALSE (std::filesystem::exists (temp_dir / "b"));
}

// A block whose source file is missing makes the copy throw. The
// destination then holds no file of that block and no temporary file
TEST_F (AudioPoolTest, CopyReferencedBlocksLeavesNoFileOfABlockWithAMissingSource)
{
  const auto    src_dir = temp_dir / "src-blocks";
  const auto    dest_dir = temp_dir / "dest-blocks";
  const BlockId missing_id{ fmt::format ("{:0>64x}", 99) };

  // A single missing block leaves the destination empty.
  EXPECT_THROW (
    static_cast<void> (AudioPool::copy_referenced_blocks (
      to_block_set (std::vector{ missing_id }), src_dir, dest_dir)),
    ZrythmException);
  EXPECT_TRUE (file_names_in (dest_dir).empty ());

  // A source that disappears after the first block was copied makes the
  // copy throw. The copied block stays as a complete file, and no
  // temporary file stays behind.
  const auto  ids = make_block_files (src_dir, 2);
  std::size_t reports = 0;
  EXPECT_THROW (
    static_cast<void> (AudioPool::copy_referenced_blocks (
      to_block_set (ids), src_dir, dest_dir,
      [&] (std::size_t, std::size_t) {
        if (++reports == 1)
          {
            for (const auto &id : ids)
              {
                std::filesystem::remove (src_dir / id.hex);
              }
          }
        return true;
      })),
    ZrythmException);
  const auto copied = file_names_in (dest_dir);
  ASSERT_EQ (copied.size (), 1u);
  EXPECT_EQ (file_contents_of (dest_dir / *copied.begin ()), *copied.begin ());
}

// A copied block has the permissions of its source
TEST_F (AudioPoolTest, CopyReferencedBlocksGivesTheCopyThePermissionsOfItsSource)
{
  const auto src_dir = temp_dir / "src-blocks";
  const auto dest_dir = temp_dir / "dest-blocks";
  const auto ids = make_block_files (src_dir, 1);
  const auto src_path = src_dir / ids.front ().hex;
  std::filesystem::permissions (
    src_path,
    std::filesystem::perms::owner_read | std::filesystem::perms::owner_write
      | std::filesystem::perms::group_read | std::filesystem::perms::others_read);

  ASSERT_TRUE (
    AudioPool::copy_referenced_blocks (to_block_set (ids), src_dir, dest_dir));

  EXPECT_EQ (
    std::filesystem::status (dest_dir / ids.front ().hex).permissions (),
    std::filesystem::status (src_path).permissions ());
}

// A progress callback that returns false on the last block ends the copy
TEST_F (AudioPoolTest, CopyReferencedBlocksReportsACancelOnTheLastBlock)
{
  const auto src_dir = temp_dir / "src-blocks";
  const auto dest_dir = temp_dir / "dest-blocks";
  const auto ids = make_block_files (src_dir, 3);

  const bool completed = AudioPool::copy_referenced_blocks (
    to_block_set (ids), src_dir, dest_dir,
    [] (std::size_t blocks_done, std::size_t blocks_total) {
      return blocks_done != blocks_total;
    });

  EXPECT_FALSE (completed);
  EXPECT_EQ (file_names_in (dest_dir), hex_names_of (ids));
}

// A block copied through a reflink is a complete file with its block
// file name. Skipped on file systems without reflinks
TEST_F (AudioPoolTest, CopyReferencedBlocksCopiesACompleteFileThroughAReflink)
{
  const auto src_dir = temp_dir / "src-blocks";
  const auto dest_dir = temp_dir / "dest-blocks";
  const auto ids = make_block_files (src_dir, 2);
  std::filesystem::create_directories (dest_dir);
  // The probe has the preconditions of the copy: the target is an
  // existing empty temporary file of a block.
  bool reflinked = false;
  {
    const auto probe =
      AudioBlockStore::make_temporary_block_file (dest_dir, ids.front ());
    const auto probe_path =
      utils::Utf8String::from_qstring (probe->fileName ()).to_path ();
    reflinked = utils::io::reflink_file (probe_path, src_dir / ids.front ().hex);
    if (reflinked)
      {
        EXPECT_EQ (file_contents_of (probe_path), ids.front ().hex);
      }
  }
  if (!reflinked)
    {
      GTEST_SKIP ()
        << "The temporary directory is on a file system "
           "without reflinks";
    }

  ASSERT_TRUE (
    AudioPool::copy_referenced_blocks (to_block_set (ids), src_dir, dest_dir));

  EXPECT_EQ (file_names_in (dest_dir), hex_names_of (ids));
  for (const auto &id : ids)
    {
      EXPECT_EQ (file_contents_of (dest_dir / id.hex), id.hex);
    }
}

// The copy works from the set alone: it runs on another thread while
// sources are added and removed on this one, and it copies the blocks
// of the set only
TEST_F (AudioPoolTest, CopyReferencedBlocksWorksFromTheSetWhileTheRegistryChanges)
{
  std::optional<FileAudioSourceUuidReference> ref_a (
    make_tone_source (u8"a", static_cast<int> (kMultiBlockFrames), 440.f));
  const auto referenced = audio_pool->collect_referenced_blocks ();
  ASSERT_EQ (referenced.size (), 3uz);
  const auto src_dir = audio_pool->get_blocks_directory ();
  const auto dest_dir = temp_dir / "dest-blocks";

  // The copy reports its first block, then waits until the registry
  // has changed.
  std::binary_semaphore first_block_reported (0);
  std::latch            registry_changed (1);
  std::exception_ptr    error;
  bool                  completed = false;
  std::jthread          copy ([&] {
    try
      {
        completed = AudioPool::copy_referenced_blocks (
          referenced, src_dir, dest_dir,
          [&] (std::size_t blocks_done, std::size_t) {
            if (blocks_done == 1)
              {
                first_block_reported.release ();
                registry_changed.wait ();
              }
            return true;
          });
      }
    catch (...)
      {
        error = std::current_exception ();
      }
  });
  // The bound only decides when a copy that never reports fails.
  const bool copy_started =
    first_block_reported.try_acquire_for (std::chrono::seconds (30));
  // The copy now waits in its progress report while the registry changes.
  const auto ref_b =
    make_tone_source (u8"b", static_cast<int> (kMultiBlockFrames), 660.f);
  ref_a.reset ();
  registry_changed.count_down ();
  copy.join ();

  EXPECT_TRUE (copy_started);
  if (error != nullptr)
    {
      std::rethrow_exception (error);
    }
  EXPECT_TRUE (completed);
  EXPECT_EQ (file_names_in (dest_dir), hex_names_of (referenced));
}

// The prune of a directory keeps the referenced blocks and deletes
// every other block file; a directory that does not exist is left
// alone
TEST_F (AudioPoolTest, RemoveUnusedInDirectoryKeepsTheReferencedBlocks)
{
  const auto blocks_dir = temp_dir / "blocks";
  const auto ids = make_block_files (blocks_dir, 4);
  const auto referenced =
    ids | std::views::take (2)
    | std::ranges::to<std::unordered_set<BlockId, BlockIdHash>> ();

  AudioPool::remove_unused_in_directory (referenced, blocks_dir);
  EXPECT_EQ (file_names_in (blocks_dir), hex_names_of (referenced));

  const auto missing_dir = temp_dir / "no-such-blocks";
  EXPECT_NO_THROW (
    AudioPool::remove_unused_in_directory (referenced, missing_dir));
  EXPECT_FALSE (std::filesystem::exists (missing_dir));
}

} // namespace zrythm::dsp
