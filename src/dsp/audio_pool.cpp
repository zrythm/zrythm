// SPDX-FileCopyrightText: © 2019-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <latch>
#include <mutex>
#include <ranges>
#include <system_error>
#include <utility>
#include <vector>

#include <fmt/std.h>

#include "dsp/audio_block_store.h"
#include "dsp/audio_pool.h"
#include "utils/audio.h"
#include "utils/disk_sync.h"
#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/logger.h"
#include "utils/registry_utils.h"
#include "utils/resampler.h"
#include "utils/serialization.h"
#include "utils/utf8_string.h"
#include "utils/uuid_identifiable_object.h"

#include <QScopeGuard>
#include <QTemporaryFile>
#include <QThreadPool>

#include <fmt/format.h>

using zrythm::utils::ZrythmException;

namespace zrythm::dsp
{

namespace
{

/** Frames read back from a source per rematerialization window. */
constexpr auto kRematerializeWindowFrames = units::samples (131072);

/**
 * Replaces the content of @p src with its frames resampled to
 * @p target_rate.
 *
 * The frames are read back in windows and written to new blocks as the
 * resampler produces them.
 *
 * @throw ZrythmException if the source could not be read or rewritten.
 */
void
rematerialize_source (FileAudioSource &src, units::sample_rate_t target_rate)
{
  auto writer = src.write_content (target_rate);

  const auto num_frames = src.get_num_frames ();
  if (num_frames > units::samples (0))
    {
      const auto num_channels = src.get_num_channels ();
      Resampler  resampler (
        static_cast<double> (src.get_samplerate ().in (units::sample_rate)),
        static_cast<double> (target_rate.in (units::sample_rate)), num_channels,
        Resampler::Quality::High);
      const auto window_frames = min (kRematerializeWindowFrames, num_frames);
      utils::audio::AudioBuffer window (
        num_channels, static_cast<int> (window_frames.in (units::samples)));
      utils::audio::AudioBuffer resampled;
      for (
        auto start = units::samples (0); start < num_frames;
        start += window_frames)
        {
          const auto count = min (window_frames, num_frames - start);
          window.setSize (
            num_channels, static_cast<int> (count.in (units::samples)), false,
            false, true);
          const auto read = src.read_span (start, count, window);
          if (!read.has_value ())
            {
              throw ZrythmException (
                fmt::format (
                  "Could not read the frames at {} of the source '{}': {}",
                  start.in (units::samples), src.get_name ().str (),
                  read.error ().str ()));
            }
          resampler.process (window, resampled);
          writer.append (resampled);
        }
      resampler.flush (resampled);
      writer.append (resampled);
    }
  writer.finish ();

  if (
    num_frames > units::samples (0)
    && src.get_num_frames () == units::samples (0))
    {
      z_warning (
        "resampling source '{}' discarded all of its frames - the source "
        "becomes empty",
        src.get_name ().str ());
    }
}

/**
 * Copies the block file of @p id from @p src_blocks_dir to
 * @p dest_blocks_dir.
 *
 * The copy is written to the temporary file of the block in
 * @p dest_blocks_dir and takes the block's file name once it is
 * complete. It shares the storage of its source when the file system
 * allows it and is written byte by byte otherwise. A copy written byte
 * by byte is written to the disk before it takes its name. The copy has
 * the permissions of its source. A file that exists under the block's
 * name at that moment is replaced.
 *
 * @throw ZrythmException when the block cannot be copied.
 */
void
copy_block_file (
  const std::filesystem::path &src_blocks_dir,
  const std::filesystem::path &dest_blocks_dir,
  const BlockId               &id)
{
  const auto src_path = src_blocks_dir / id.hex;
  const auto dest_path = dest_blocks_dir / id.hex;
  const auto temp_file =
    AudioBlockStore::make_temporary_block_file (dest_blocks_dir, id);
  const auto temp_path =
    utils::Utf8String::from_qstring (temp_file->fileName ()).to_path ();

  if (!utils::io::reflink_file (temp_path, src_path))
    {
      // The copy is written into an empty file.
      if (!temp_file->resize (0))
        {
          throw ZrythmException (
            fmt::format (
              "Failed to empty the temporary file '{}' for a block copy: {}",
              temp_path,
              utils::Utf8String::from_qstring (temp_file->errorString ()).str ()));
        }
      const auto contents = utils::io::read_file_contents (src_path);
      if (temp_file->write (contents) != contents.size ())
        {
          throw ZrythmException (
            fmt::format (
              "Failed to write the copy of block '{}' to '{}'", id.hex,
              temp_path));
        }
      utils::io::sync_file_to_disk (*temp_file);
    }

  // A copy has the permissions of its source.
  std::error_code status_ec;
  const auto      source_permissions =
    std::filesystem::status (src_path, status_ec).permissions ();
  if (status_ec)
    {
      throw ZrythmException (
        fmt::format (
          "Failed to read the permissions of block '{}' at '{}': {}", id.hex,
          src_path, status_ec.message ()));
    }
  std::error_code permissions_ec;
  std::filesystem::permissions (temp_path, source_permissions, permissions_ec);
  if (permissions_ec)
    {
      throw ZrythmException (
        fmt::format (
          "Failed to give the copy of block '{}' at '{}' the permissions of "
          "'{}': {}",
          id.hex, temp_path, src_path, permissions_ec.message ()));
    }

  if (!temp_file->renameOverwrite (dest_path))
    {
      throw ZrythmException (
        fmt::format (
          "Failed to move the copy of block '{}' from '{}' to '{}': {}", id.hex,
          temp_path, dest_path,
          utils::Utf8String::from_qstring (temp_file->errorString ()).str ()));
    }
  // Disables auto-remove, so the block file stays after the temporary
  // file object is destroyed.
  temp_file->setAutoRemove (false);
}

} // namespace

AudioPool::AudioPool (
  utils::IObjectRegistry &registry,
  ProjectPoolPathGetter   path_getter,
  SampleRateGetter        sr_getter)
    : sample_rate_getter_ (std::move (sr_getter)),
      project_pool_path_getter_ (std::move (path_getter)), registry_ (registry)
{
}

std::filesystem::path
AudioPool::blocks_directory_of (const std::filesystem::path &pool_dir)
{
  return pool_dir / "blocks";
}

void
AudioPool::for_each_clip (
  std::function<void (dsp::FileAudioSource &)> visitor) const
{
  registry_.for_each_matching<dsp::FileAudioSource> (std::move (visitor));
}

void
AudioPool::init_loaded (unsigned max_workers)
{
  const auto store = get_block_store ();
  const auto current_rate = sample_rate_getter_ ();

  std::vector<FileAudioSource *> sources;
  for_each_clip ([&] (dsp::FileAudioSource &src) {
    src.set_store (store);
    if (src.get_samplerate () != current_rate)
      {
        sources.push_back (&src);
      }
  });
  if (sources.empty ())
    {
      return;
    }

  const auto worker_count =
    std::min<size_t> (std::max (1u, max_workers), sources.size ());
  z_debug (
    "rematerializing {} sources at {} Hz with up to {} workers",
    sources.size (), current_rate.in (units::sample_rate), worker_count);

  std::atomic<size_t> next_index{ 0 };
  std::atomic<bool>   failed{ false };
  std::mutex          error_mutex;
  std::exception_ptr  first_error;

  // Each worker takes the next source that was not started yet. A source
  // that fails stops the others from starting new ones; the first error
  // is rethrown once every worker has finished.
  const auto work = [&] {
    while (!failed.load (std::memory_order_relaxed))
      {
        const auto index = next_index.fetch_add (1, std::memory_order_relaxed);
        if (index >= sources.size ())
          {
            return;
          }
        try
          {
            rematerialize_source (*sources[index], current_rate);
          }
        catch (...)
          {
            const std::scoped_lock lock (error_mutex);
            if (!first_error)
              {
                first_error = std::current_exception ();
              }
            failed.store (true, std::memory_order_relaxed);
          }
      }
  };

  // The workers share the threads of the global thread pool with the
  // other background work. The pool can be out of free threads, for
  // example when each of its threads waits for the main thread while
  // this runs on it, and it does not exist after the application
  // object was destroyed. A worker the pool cannot start is not
  // queued: the calling thread covers its share.
  std::latch finished (static_cast<std::ptrdiff_t> (worker_count - 1));
  const auto worker = [&] {
    work ();
    finished.count_down ();
  };
  auto * pool = QThreadPool::globalInstance ();
  for (const auto _ : std::views::iota (size_t{ 1 }, worker_count))
    {
      if (pool == nullptr || !pool->tryStart (worker))
        {
          finished.count_down ();
        }
    }
  work ();
  finished.wait ();

  if (first_error)
    {
      std::rethrow_exception (first_error);
    }
}

void
init_from (
  AudioPool             &obj,
  const AudioPool       &other,
  utils::ObjectCloneType clone_type)
{
  // The pool's getters and registry are constructor-injected per
  // instance: nothing is copied from the source pool.
}

std::shared_ptr<AudioBlockStore>
AudioPool::get_block_store ()
{
  // The store is created lazily because the pool path is only resolvable
  // once the owning project knows its directory.
  if (!store_)
    {
      store_ = std::make_shared<AudioBlockStore> (
        blocks_directory_of (project_pool_path_getter_ ()));
    }
  return store_;
}

std::filesystem::path
AudioPool::get_blocks_directory () const
{
  return blocks_directory_of (project_pool_path_getter_ ());
}

void
AudioPool::rebuild_block_store ()
{
  const auto replacement = std::make_shared<AudioBlockStore> (
    blocks_directory_of (project_pool_path_getter_ ()));

  // Pending data is flushed to the previous store and each source is
  // rewired, so the migration below sees every block the sources
  // reference.
  for_each_clip ([&replacement] (dsp::FileAudioSource &src) {
    if (src.has_pending_tail ())
      {
        src.flush_tail ();
      }
    src.set_store (replacement);
  });

  // Blocks written to the previous directory after a save copied the pool
  // (recording continuing during Save As) are migrated here.
  if (
    store_
    && store_->get_blocks_directory () != replacement->get_blocks_directory ())
    {
      copy_referenced_blocks (
        store_->get_blocks_directory (), replacement->get_blocks_directory ());
    }

  store_ = std::move (replacement);
}

void
AudioPool::flush_pending_tails ()
{
  const auto store = get_block_store ();
  for_each_clip ([&] (dsp::FileAudioSource &src) {
    src.set_store (store);
    if (src.has_pending_tail ())
      {
        src.flush_tail ();
      }
  });
}

std::unordered_set<BlockId, BlockIdHash>
AudioPool::collect_referenced_blocks () const
{
  std::unordered_set<BlockId, BlockIdHash> referenced;
  for_each_clip ([&] (const dsp::FileAudioSource &src) {
    for (const auto &span : src.get_spans ())
      {
        referenced.insert (span.block);
      }
  });
  return referenced;
}

void
AudioPool::import_referenced_blocks_from (
  const std::filesystem::path &source_blocks_dir) const
{
  const auto blocks_dir = blocks_directory_of (project_pool_path_getter_ ());
  if (blocks_dir == source_blocks_dir)
    {
      return;
    }

  const auto referenced = collect_referenced_blocks ();
  if (referenced.empty ())
    {
      return;
    }
  // The pool's directory stays uncreated unless every referenced block
  // is in the source directory
  for (const auto &id : referenced)
    {
      if (!std::filesystem::exists (source_blocks_dir / id.hex))
        {
          throw ZrythmException (
            fmt::format (
              "Block {} is missing from the pool directory {}", id.hex,
              source_blocks_dir));
        }
    }
  static_cast<void> (
    copy_referenced_blocks (referenced, source_blocks_dir, blocks_dir));
}

bool
AudioPool::copy_referenced_blocks (
  const std::unordered_set<BlockId, BlockIdHash> &referenced,
  const std::filesystem::path                    &src_blocks_dir,
  const std::filesystem::path                    &dest_blocks_dir,
  const CopyProgress                             &on_progress)
{
  // A block id is used as a file name, so every id is checked before a
  // file is touched.
  for (const auto &id : referenced)
    {
      if (!id.is_valid ())
        {
          throw ZrythmException (fmt::format ("Invalid block id '{}'", id.hex));
        }
    }
  std::filesystem::create_directories (dest_blocks_dir);
  const auto  blocks_total = referenced.size ();
  std::size_t blocks_done = 0;
  std::size_t blocks_copied = 0;
  // Writes the entries of the destination directory to the disk when the
  // copy ends, also when a block cannot be copied.
  const auto sync_directory_on_exit = qScopeGuard ([&] {
    if (blocks_copied > 0)
      {
        utils::io::sync_directory_to_disk (dest_blocks_dir);
      }
  });
  bool       cancelled = false;
  for (const auto &id : referenced)
    {
      const auto dest_path = dest_blocks_dir / id.hex;
      if (!std::filesystem::exists (dest_path))
        {
          copy_block_file (src_blocks_dir, dest_blocks_dir, id);
          ++blocks_copied;
        }
      ++blocks_done;
      if (on_progress && !on_progress (blocks_done, blocks_total))
        {
          cancelled = true;
          break;
        }
    }
  return !cancelled;
}

void
AudioPool::copy_referenced_blocks (
  const std::filesystem::path &src_blocks_dir,
  const std::filesystem::path &dest_blocks_dir) const
{
  static_cast<void> (copy_referenced_blocks (
    collect_referenced_blocks (), src_blocks_dir, dest_blocks_dir));
}

void
AudioPool::sweep_unused_blocks ()
{
  const auto store = get_block_store ();
  if (!std::filesystem::exists (store->get_blocks_directory ()))
    {
      return;
    }

  const auto referenced = collect_referenced_blocks ();
  size_t     removed = 0;
  for (const auto &id : store->get_all_block_ids ())
    {
      if (!referenced.contains (id))
        {
          store->delete_block (id);
          ++removed;
        }
    }
  if (removed > 0)
    {
      z_info ("removed {} unused blocks from the pool", removed);
    }
}

void
AudioPool::remove_unused_in_directory (
  const std::unordered_set<BlockId, BlockIdHash> &referenced,
  const std::filesystem::path                    &blocks_dir)
{
  if (!std::filesystem::exists (blocks_dir))
    {
      return;
    }

  // The sweep runs through a store limited to the given directory; the
  // project's own store only knows the main pool.
  AudioBlockStore dir_store (blocks_dir);
  for (const auto &id : dir_store.get_all_block_ids ())
    {
      if (!referenced.contains (id))
        {
          dir_store.delete_block (id);
        }
    }
}

} // namespace zrythm::dsp
