// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <list>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "utils/audio.h"
#include "utils/units.h"

class QTemporaryFile;

namespace zrythm::dsp
{

/**
 * @brief Content hash identifying an audio block file.
 *
 * The hash covers the block's audio metadata (channel count, sample rate,
 * frame count) and uncompressed planar float32 samples, so identical audio at
 * different sample rates or channel counts gets distinct ids, and the id stays
 * independent of payload compression.
 */
struct BlockId
{
  /** 64 lowercase hex characters (SHA-256). */
  std::string hex;

  bool operator== (const BlockId &other) const = default;

  /** Returns whether @ref hex is a valid block file name. */
  [[nodiscard]] bool is_valid () const;
};

struct BlockIdHash
{
  size_t operator() (const BlockId &id) const noexcept
  {
    return std::hash<std::string>{}(id.hex);
  }
};

/**
 * @brief Storage for immutable, content-addressed audio blocks.
 *
 * A block is a binary file holding a fixed header followed by a lossless
 * WavPack payload (or uncompressed little-endian float32 planes when
 * compression does not reduce size), named after the SHA-256 of its
 * uncompressed audio and metadata, under the blocks directory. Blocks are
 * written once and never modified; identical contents deduplicate to a single
 * file regardless of how many sources reference them.
 *
 * Cold reads decode the payload and verify the SHA-256 block id before
 * caching. Reads are served through a bounded least-recently-used cache.
 * Blocks returned to callers are kept alive through shared ownership, so
 * eviction never invalidates data in use.
 *
 * Encoding and decoding run without the store lock, so threads can encode
 * and decode different blocks in parallel. The lock guards the read cache
 * and the commit of a block file under its final name.
 *
 * Realtime audio threads never access the store; playback reads the rendered
 * playback caches. The filesystem query methods (has_block, get_all_block_ids)
 * take no lock and are meant for quiescent points such as the post-save
 * garbage collection.
 */
class AudioBlockStore final
{
public:
  /**
   * Maximum uncompressed payload size of a block, and the target size writers
   * use when splitting audio into blocks. Smaller blocks are allowed; larger
   * blocks are rejected.
   */
  static constexpr size_t kTargetBlockPayloadBytes = 1024 * 1024;

  /**
   * @param blocks_directory Directory the block files live in. Created on
   * first write. Temporary files left behind by interrupted writes or
   * copies are removed.
   */
  explicit AudioBlockStore (std::filesystem::path blocks_directory);

  AudioBlockStore (const AudioBlockStore &) = delete;
  AudioBlockStore &operator= (const AudioBlockStore &) = delete;

  /**
   * @brief Creates and opens a temporary file for the block @p id in
   * @p blocks_directory.
   *
   * @p blocks_directory must exist. The file is open for reading and
   * writing, and the returned object removes it when it is destroyed, as
   * long as auto-remove is on.
   *
   * @throw ZrythmException if @p id is not a valid block file name, or if
   *   the file cannot be created.
   */
  [[nodiscard]] static std::unique_ptr<QTemporaryFile>
  make_temporary_block_file (
    const std::filesystem::path &blocks_directory,
    const BlockId               &id);

  /**
   * @brief Writes a block and returns its id.
   *
   * If a block with the same contents already exists, no file is written
   * and the existing id is returned.
   *
   * @param frames Planar frames to store the range
   * [start_frame, start_frame + num_frames) of, one channel per buffer
   * channel. The uncompressed range size must not exceed
   * @ref kTargetBlockPayloadBytes.
   *
   * @throw ZrythmException on invalid input or I/O failure.
   */
  BlockId write_block (
    const utils::audio::AudioBuffer &frames,
    units::sample_rate_t             sample_rate,
    units::sample_t                  start_frame,
    units::sample_t                  num_frames);

  /**
   * @brief Returns the block's frames.
   *
   * The block file is read and cached if not cached already.
   *
   * @throw ZrythmException if @p id is invalid, or if the block file is
   * missing or corrupt.
   */
  std::shared_ptr<const utils::audio::AudioBuffer>
  read_block (const BlockId &id);

  /**
   * @brief Returns whether a block file with this id exists on disk.
   *
   * @throw ZrythmException if @p id is invalid.
   */
  [[nodiscard]] bool has_block (const BlockId &id) const;

  /**
   * @brief Deletes the block file and drops it from the cache.
   *
   * Waits for decodes of @p id that are in flight.
   *
   * @return Whether the file existed.
   * @throw ZrythmException if @p id is invalid or deletion fails.
   */
  bool delete_block (const BlockId &id);

  /**
   * @brief Returns the ids of all block files in the blocks directory.
   *
   * Files whose names are not valid block ids are ignored.
   */
  [[nodiscard]] std::vector<BlockId> get_all_block_ids () const;

  [[nodiscard]] const std::filesystem::path &get_blocks_directory () const;

  /** Sets the maximum number of decoded sample bytes the read cache holds. */
  void set_cache_budget_bytes (size_t bytes);

  /** Number of blocks currently held in the read cache. */
  [[nodiscard]] size_t cached_block_count () const;

  /** Sum of decoded sample bytes currently held in the read cache. */
  [[nodiscard]] size_t cached_bytes () const;

private:
  struct CacheEntry
  {
    BlockId                                          id;
    std::shared_ptr<const utils::audio::AudioBuffer> data;
    size_t                                           bytes{};
  };

  /**
   * @brief Marks a block as being decoded until the scope exits.
   *
   * @ref delete_block waits for the marks of the block it deletes to clear.
   */
  class PendingRead
  {
  public:
    PendingRead (AudioBlockStore &store, BlockId id);
    PendingRead (const PendingRead &) = delete;
    PendingRead &operator= (const PendingRead &) = delete;
    ~PendingRead ();

  private:
    AudioBlockStore &store_;
    BlockId          id_;
  };

  [[nodiscard]] std::filesystem::path block_path (const BlockId &id) const;
  void                                ensure_blocks_directory () const;
  void                                evict_over_budget ();

  /**
   * @brief Adds a decoded block to the read cache and returns the cached
   * block.
   *
   * Requires @ref mutex_ to be held.
   */
  std::shared_ptr<const utils::audio::AudioBuffer> cache_decoded_block (
    const BlockId                                   &id,
    std::shared_ptr<const utils::audio::AudioBuffer> data);

  std::filesystem::path blocks_directory_;

  mutable std::mutex mutex_;

  /** Signalled when a block's pending read count changes. */
  std::condition_variable pending_reads_cv_;

  /** Number of threads decoding each block. */
  std::unordered_map<BlockId, size_t, BlockIdHash> pending_reads_;

  /** Cached entries in use order; front = most recently used. */
  std::list<CacheEntry> lru_order_;

  std::unordered_map<BlockId, std::list<CacheEntry>::iterator, BlockIdHash>
    cache_;

  size_t cache_bytes_ = 0;
  size_t cache_budget_bytes_ = 256 * 1024 * 1024;
};

} // namespace zrythm::dsp
