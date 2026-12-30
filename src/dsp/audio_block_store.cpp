// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <fmt/std.h>

#include "dsp/audio_block_codec.h"
#include "dsp/audio_block_store.h"
#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include <QByteArrayView>
#include <QCryptographicHash>
#include <QFile>
#include <QIODevice>
#include <QTemporaryFile>
#include <QtGlobal>

#include <fmt/format.h>

using zrythm::utils::ZrythmException;

namespace zrythm::dsp
{

namespace
{

constexpr std::array<unsigned char, 6> kMagic = { 'Z', 'B', 'L', 'O', 'C', 'K' };
constexpr uint16_t kFormatVersion = 2;
constexpr size_t   kIdentityHeaderSize = 18;
constexpr size_t   kHeaderSize = 24;

enum class BlockCodec : uint16_t
{
  WavPack = 1,
  Uncompressed = 2,
};

struct ParsedHeader
{
  AudioBlockFormat format;
  uint32_t         payload_size{};
  BlockCodec       codec{ BlockCodec::Uncompressed };
};

void
put_u16 (unsigned char * dest, uint16_t value)
{
  dest[0] = static_cast<unsigned char> (value & 0xff);
  dest[1] = static_cast<unsigned char> ((value >> 8) & 0xff);
}

void
put_u32 (unsigned char * dest, uint32_t value)
{
  for (int byte = 0; byte < 4; ++byte)
    {
      dest[byte] = static_cast<unsigned char> ((value >> (8 * byte)) & 0xff);
    }
}

uint16_t
get_u16 (const unsigned char * src)
{
  return static_cast<uint16_t> (src[0]) | (static_cast<uint16_t> (src[1]) << 8);
}

uint32_t
get_u32 (const unsigned char * src)
{
  uint32_t value = 0;
  for (int byte = 0; byte < 4; ++byte)
    {
      value |= static_cast<uint32_t> (src[byte]) << (8 * byte);
    }
  return value;
}

std::array<unsigned char, kIdentityHeaderSize>
make_identity_header (AudioBlockFormat format)
{
  std::array<unsigned char, kIdentityHeaderSize> header{};
  std::ranges::copy (kMagic, header.begin ());
  put_u16 (header.data () + 6, kFormatVersion);
  put_u16 (header.data () + 8, format.channels);
  put_u32 (header.data () + 10, format.sample_rate);
  put_u32 (header.data () + 14, format.frame_count);
  return header;
}

std::array<unsigned char, kHeaderSize>
make_file_header (AudioBlockFormat format, uint32_t payload_size, BlockCodec codec)
{
  std::array<unsigned char, kHeaderSize> header{};
  const auto identity = make_identity_header (format);
  std::ranges::copy (identity, header.begin ());
  put_u32 (header.data () + 18, payload_size);
  put_u16 (header.data () + 22, static_cast<uint16_t> (codec));
  return header;
}

ParsedHeader
parse_file_header (
  std::span<const unsigned char, kHeaderSize> header,
  const std::filesystem::path                &path)
{
  if (!std::equal (kMagic.begin (), kMagic.end (), header.begin ()))
    {
      throw ZrythmException (
        fmt::format ("Block '{}' has an invalid magic value", path));
    }
  if (get_u16 (header.data () + 6) != kFormatVersion)
    {
      throw ZrythmException (
        fmt::format ("Block '{}' has an unsupported version", path));
    }
  const auto channels = get_u16 (header.data () + 8);
  const auto rate = get_u32 (header.data () + 10);
  const auto frame_count = get_u32 (header.data () + 14);
  const auto payload_size = get_u32 (header.data () + 18);
  const auto codec_raw = get_u16 (header.data () + 22);
  if (channels == 0 || rate == 0 || frame_count == 0 || payload_size == 0)
    {
      throw ZrythmException (
        fmt::format ("Block '{}' has an invalid header", path));
    }
  if (
    codec_raw != static_cast<uint16_t> (BlockCodec::WavPack)
    && codec_raw != static_cast<uint16_t> (BlockCodec::Uncompressed))
    {
      throw ZrythmException (
        fmt::format ("Block '{}' has an unsupported codec {}", path, codec_raw));
    }

  return ParsedHeader{
    .format =
      AudioBlockFormat{
                       .channels = channels,
                       .sample_rate = rate,
                       .frame_count = frame_count,
                       },
    .payload_size = payload_size,
    .codec = static_cast<BlockCodec> (codec_raw),
  };
}

std::vector<unsigned char>
encode_planar_le (std::span<const float> samples)
{
  std::vector<unsigned char> bytes (samples.size () * sizeof (float));
  if constexpr (std::endian::native == std::endian::little)
    {
      std::memcpy (bytes.data (), samples.data (), bytes.size ());
    }
  else
    {
      for (size_t i = 0; i < samples.size (); ++i)
        {
          const auto bits = std::bit_cast<uint32_t> (samples[i]);
          put_u32 (bytes.data () + i * sizeof (float), bits);
        }
    }
  return bytes;
}

std::vector<float>
decode_planar_le (std::span<const unsigned char> bytes)
{
  std::vector<float> dest (bytes.size () / sizeof (float));
  if constexpr (std::endian::native == std::endian::little)
    {
      std::memcpy (dest.data (), bytes.data (), dest.size () * sizeof (float));
    }
  else
    {
      for (size_t i = 0; i < dest.size (); ++i)
        {
          const auto bits = get_u32 (bytes.data () + i * sizeof (float));
          dest[i] = std::bit_cast<float> (bits);
        }
    }
  return dest;
}

BlockId
compute_block_id (AudioBlockFormat format, std::span<const float> planar_samples)
{
  const auto         identity = make_identity_header (format);
  QCryptographicHash hash (QCryptographicHash::Sha256);
  hash.addData (QByteArrayView (
    reinterpret_cast<const char *> (identity.data ()),
    static_cast<qsizetype> (identity.size ())));
  if constexpr (std::endian::native == std::endian::little)
    {
      hash.addData (QByteArrayView (
        reinterpret_cast<const char *> (planar_samples.data ()),
        static_cast<qsizetype> (planar_samples.size () * sizeof (float))));
    }
  else
    {
      const auto le_bytes = encode_planar_le (planar_samples);
      hash.addData (QByteArrayView (
        reinterpret_cast<const char *> (le_bytes.data ()),
        static_cast<qsizetype> (le_bytes.size ())));
    }
  return BlockId{ hash.result ().toHex ().toStdString () };
}

void
validate_existing_block_file (
  const std::filesystem::path &path,
  AudioBlockFormat             expected_format,
  uint64_t                     uncompressed_payload_bytes)
{
  QFile in (path);
  if (!in.open (QIODevice::ReadOnly))
    {
      throw ZrythmException (
        fmt::format (
          "Failed to open existing block file '{}': {}", path,
          utils::Utf8String::from_qstring (in.errorString ())));
    }
  std::array<unsigned char, kHeaderSize> header_bytes{};
  if (
    in.read (
      reinterpret_cast<char *> (header_bytes.data ()),
      static_cast<qint64> (header_bytes.size ()))
    != static_cast<qint64> (header_bytes.size ()))
    {
      throw ZrythmException (
        fmt::format ("Existing block file '{}' is truncated", path));
    }
  const auto header = parse_file_header (header_bytes, path);
  if (
    header.format.channels != expected_format.channels
    || header.format.sample_rate != expected_format.sample_rate
    || header.format.frame_count != expected_format.frame_count)
    {
      throw ZrythmException (
        fmt::format (
          "Existing block file '{}' has a header that does not match the block",
          path));
    }

  const auto end_pos = in.size ();
  if (std::cmp_less (end_pos, kHeaderSize))
    {
      throw ZrythmException (
        fmt::format ("Existing block file '{}' is truncated", path));
    }
  const auto actual_payload_size = static_cast<uint64_t> (end_pos) - kHeaderSize;
  if (actual_payload_size != header.payload_size)
    {
      throw ZrythmException (
        fmt::format (
          "Existing block file '{}' has an unexpected size (expected {}, "
          "found {})",
          path, kHeaderSize + header.payload_size,
          static_cast<uint64_t> (end_pos)));
    }
  if (
    header.codec == BlockCodec::Uncompressed
    && header.payload_size != uncompressed_payload_bytes)
    {
      throw ZrythmException (
        fmt::format (
          "Existing uncompressed block file '{}' has unexpected payload size "
          "(expected {}, found {})",
          path, uncompressed_payload_bytes, header.payload_size));
    }
}

/**
 * @brief Writes @p bytes to @p file.
 *
 * @return Whether all bytes were written.
 */
[[nodiscard]] bool
write_all (QTemporaryFile &file, std::span<const unsigned char> bytes)
{
  const auto size = static_cast<qint64> (bytes.size ());
  return file.write (reinterpret_cast<const char *> (bytes.data ()), size) == size;
}

/**
 * @brief Returns whether the file at @p path exists and holds the block
 * described by @p format.
 *
 * @throw ZrythmException if the file exists but does not hold the block.
 */
[[nodiscard]] bool
block_file_holds_block (
  const std::filesystem::path &path,
  AudioBlockFormat             format,
  uint64_t                     uncompressed_payload_bytes)
{
  std::error_code ec;
  if (!std::filesystem::exists (path, ec))
    {
      return false;
    }
  validate_existing_block_file (path, format, uncompressed_payload_bytes);
  return true;
}

/**
 * @brief Reads, decodes and verifies the block file at @p path.
 */
[[nodiscard]] std::shared_ptr<const utils::audio::AudioBuffer>
decode_block_file (const BlockId &id, const std::filesystem::path &path)
{
  std::ifstream in (path, std::ios::binary);
  if (!in.is_open ())
    {
      throw ZrythmException (fmt::format ("Block '{}' not found", path));
    }

  std::array<unsigned char, kHeaderSize> header_bytes{};
  in.read (
    reinterpret_cast<char *> (header_bytes.data ()),
    static_cast<std::streamsize> (header_bytes.size ()));
  if (in.gcount () != static_cast<std::streamsize> (header_bytes.size ()))
    {
      throw ZrythmException (fmt::format ("Block '{}' is truncated", path));
    }

  const auto header = parse_file_header (header_bytes, path);
  const auto decoded_payload_bytes =
    static_cast<uint64_t> (header.format.frame_count) * header.format.channels
    * sizeof (float);
  if (
    decoded_payload_bytes > AudioBlockStore::kTargetBlockPayloadBytes
    || header.format.frame_count
         > static_cast<uint32_t> (std::numeric_limits<int>::max ()))
    {
      throw ZrythmException (
        fmt::format ("Block '{}' exceeds maximum decoded block size", path));
    }

  // The header comes from the file and its payload size is untrusted: verify
  // it matches the bytes left in the file before allocating the read buffer.
  in.seekg (0, std::ios::end);
  const auto end_pos = in.tellg ();
  in.seekg (kHeaderSize, std::ios::beg);
  if (end_pos < static_cast<std::streamoff> (kHeaderSize))
    {
      throw ZrythmException (fmt::format ("Block '{}' is truncated", path));
    }
  const auto file_size = static_cast<std::uint64_t> (end_pos);
  if (header.payload_size != file_size - kHeaderSize)
    {
      throw ZrythmException (
        fmt::format (
          "Block '{}' payload size {} does not match file size {}", path,
          header.payload_size, file_size - kHeaderSize));
    }
  if (
    header.codec == BlockCodec::Uncompressed
    && header.payload_size != decoded_payload_bytes)
    {
      throw ZrythmException (
        fmt::format (
          "Block '{}' uncompressed payload size {} does not match header {}",
          path, header.payload_size, decoded_payload_bytes));
    }

  std::vector<unsigned char> payload (header.payload_size);
  in.read (
    reinterpret_cast<char *> (payload.data ()),
    static_cast<std::streamsize> (payload.size ()));
  if (in.gcount () != static_cast<std::streamsize> (payload.size ()))
    {
      throw ZrythmException (fmt::format ("Block '{}' is truncated", path));
    }

  std::vector<float> decoded;
  if (header.codec == BlockCodec::WavPack)
    {
      auto decompressed =
        decompress_audio_block_wavpack (payload, header.format);
      if (!decompressed.has_value ())
        {
          throw ZrythmException (
            fmt::format (
              "Block '{}' is corrupt: {}", path, decompressed.error ()));
        }
      decoded = std::move (*decompressed);
    }
  else
    {
      decoded = decode_planar_le (payload);
    }

  const auto computed_id = compute_block_id (header.format, decoded);
  if (computed_id != id)
    {
      throw ZrythmException (
        fmt::format (
          "Block '{}' failed integrity check (expected {}, computed {})", path,
          id.hex, computed_id.hex));
    }

  auto data = std::make_shared<utils::audio::AudioBuffer> (
    header.format.channels, static_cast<int> (header.format.frame_count));
  for (int channel = 0; channel < header.format.channels; ++channel)
    {
      data->copyFrom (
        channel, 0,
        decoded.data ()
          + static_cast<size_t> (channel) * header.format.frame_count,
        static_cast<int> (header.format.frame_count));
    }

  return data;
}

} // namespace

bool
BlockId::is_valid () const
{
  if (hex.size () != 64)
    {
      return false;
    }
  return std::all_of (hex.begin (), hex.end (), [] (char character) {
    return (character >= '0' && character <= '9')
           || (character >= 'a' && character <= 'f');
  });
}

std::unique_ptr<QTemporaryFile>
AudioBlockStore::make_temporary_block_file (
  const std::filesystem::path &blocks_directory,
  const BlockId               &id)
{
  if (!id.is_valid ())
    {
      throw ZrythmException (fmt::format ("Invalid block id '{}'", id.hex));
    }
  return utils::io::make_tmp_file (
    utils::Utf8String::from_path (
      blocks_directory / fmt::format (".{}.XXXXXX.tmp", id.hex)),
    false);
}

AudioBlockStore::AudioBlockStore (std::filesystem::path blocks_directory)
    : blocks_directory_ (std::move (blocks_directory))
{
  // Removes temporary block files left by an interrupted write or copy.
  std::error_code ec;
  for (
    auto it = std::filesystem::directory_iterator (blocks_directory_, ec);
    it != std::filesystem::directory_iterator (); ++it)
    {
      if (ec)
        {
          break;
        }
      const auto name = utils::Utf8String::from_path (it->path ().filename ());
      if (name.view ().starts_with ('.') && name.view ().ends_with (".tmp"))
        {
          if (
            const auto removed = utils::io::try_remove (it->path ());
            !removed.has_value ())
            {
              z_warning (
                "Failed to remove stale temporary block file '{}': {}",
                it->path (), removed.error ().message ());
            }
        }
    }
}

std::filesystem::path
AudioBlockStore::block_path (const BlockId &id) const
{
  if (!id.is_valid ())
    {
      throw ZrythmException (fmt::format ("Invalid block id '{}'", id.hex));
    }
  return blocks_directory_ / id.hex;
}

void
AudioBlockStore::ensure_blocks_directory () const
{
  std::error_code ec;
  std::filesystem::create_directories (blocks_directory_, ec);
  if (ec)
    {
      throw ZrythmException (
        fmt::format (
          "Failed to create blocks directory '{}': {}", blocks_directory_,
          ec.message ()));
    }
}

AudioBlockStore::PendingRead::PendingRead (AudioBlockStore &store, BlockId id)
    : store_ (store), id_ (std::move (id))
{
  const std::lock_guard lock (store_.mutex_);
  ++store_.pending_reads_[id_];
}

AudioBlockStore::PendingRead::~PendingRead ()
{
  {
    const std::lock_guard lock (store_.mutex_);
    const auto            it = store_.pending_reads_.find (id_);
    assert (it != store_.pending_reads_.end ());
    if (--it->second == 0)
      {
        store_.pending_reads_.erase (it);
      }
  }
  store_.pending_reads_cv_.notify_all ();
}

BlockId
AudioBlockStore::write_block (
  const utils::audio::AudioBuffer &frames,
  units::sample_rate_t             sample_rate,
  units::sample_t                  start_frame,
  units::sample_t                  num_frames)
{
  const auto start_frame_raw = start_frame.in (units::samples);
  const auto num_frames_raw = num_frames.in (units::samples);

  const auto channels = frames.getNumChannels ();
  if (channels <= 0 || channels > std::numeric_limits<uint16_t>::max ())
    {
      throw ZrythmException (
        fmt::format ("Block channel count {} is out of range", channels));
    }
  if (
    num_frames_raw <= 0
    || num_frames_raw > std::numeric_limits<uint32_t>::max ())
    {
      throw ZrythmException (
        fmt::format ("Block frame count {} is out of range", num_frames_raw));
    }
  if (
    start_frame_raw < 0
    || start_frame_raw + num_frames_raw > frames.getNumSamples ())
    {
      throw ZrythmException ("Block frame range is outside the buffer");
    }
  const auto rate = sample_rate.in (units::sample_rate);
  if (rate <= 0)
    {
      throw ZrythmException (
        fmt::format ("Block sample rate {} is out of range", rate));
    }
  const auto uncompressed_payload_bytes =
    static_cast<uint64_t> (num_frames_raw) * static_cast<uint64_t> (channels)
    * sizeof (float);
  if (uncompressed_payload_bytes > kTargetBlockPayloadBytes)
    {
      throw ZrythmException (
        fmt::format (
          "Block uncompressed payload size {} exceeds maximum {}",
          uncompressed_payload_bytes, kTargetBlockPayloadBytes));
    }

  const AudioBlockFormat format{
    .channels = static_cast<uint16_t> (channels),
    .sample_rate = static_cast<uint32_t> (rate),
    .frame_count = static_cast<uint32_t> (num_frames_raw),
  };

  // Gather the frame range into the block's planar payload layout.
  const auto num_samples =
    static_cast<size_t> (num_frames_raw) * static_cast<size_t> (channels);
  std::vector<float> payload_samples (num_samples);
  for (int channel = 0; channel < channels; ++channel)
    {
      const float * src = frames.getReadPointer (channel) + start_frame_raw;
      std::copy (
        src, src + num_frames_raw,
        payload_samples.begin ()
          + static_cast<ptrdiff_t> (channel) * num_frames_raw);
    }

  const BlockId id = compute_block_id (format, payload_samples);
  const auto    path = block_path (id);

  // A stored block needs no encoding. This check runs without the lock: it
  // reports whether the file exists now, and delete_block() may remove the
  // block at any time.
  if (block_file_holds_block (path, format, uncompressed_payload_bytes))
    {
      return id;
    }

  // Encoding runs without the lock so that other blocks can be encoded and
  // decoded in parallel. The block is committed under the lock below.
  BlockCodec                 codec = BlockCodec::Uncompressed;
  std::vector<unsigned char> payload;
  auto compressed = compress_audio_block_wavpack (payload_samples, format);
  if (!compressed.has_value ())
    {
      z_warning (
        "WavPack compression failed for block {} ({}); storing uncompressed",
        id.hex, compressed.error ());
    }
  else if (compressed->size () < uncompressed_payload_bytes)
    {
      const auto round_tripped =
        decompress_audio_block_wavpack (*compressed, format);
      if (
        round_tripped.has_value ()
        && round_tripped->size () == payload_samples.size ()
        && std::memcmp (
             round_tripped->data (), payload_samples.data (),
             static_cast<size_t> (uncompressed_payload_bytes))
             == 0)
        {
          codec = BlockCodec::WavPack;
          payload = std::move (*compressed);
        }
      else
        {
          z_warning (
            "WavPack round-trip verification failed for block {}{}; storing "
            "uncompressed",
            id.hex,
            round_tripped.has_value ()
              ? std::string{}
              : fmt::format (" ({})", round_tripped.error ()));
        }
    }

  if (codec == BlockCodec::Uncompressed)
    {
      payload = encode_planar_le (payload_samples);
    }

  const auto header =
    make_file_header (format, static_cast<uint32_t> (payload.size ()), codec);

  ensure_blocks_directory ();
  const auto temp_file = make_temporary_block_file (blocks_directory_, id);
  if (!write_all (*temp_file, header) || !write_all (*temp_file, payload))
    {
      throw ZrythmException (fmt::format ("Failed to write block '{}'", path));
    }

  const std::lock_guard lock (mutex_);
  if (block_file_holds_block (path, format, uncompressed_payload_bytes))
    {
      // Another writer stored the block while this one was encoding it.
      return id;
    }

  if (!temp_file->rename (path))
    {
      throw ZrythmException (
        fmt::format (
          "Failed to move block file '{}' to '{}': {}",
          utils::Utf8String::from_qstring (temp_file->fileName ()), path,
          utils::Utf8String::from_qstring (temp_file->errorString ())));
    }
  // The renamed file is the block. Without this the temporary file object
  // removes it when it is destroyed.
  temp_file->setAutoRemove (false);

  return id;
}

std::shared_ptr<const utils::audio::AudioBuffer>
AudioBlockStore::cache_decoded_block (
  const BlockId                                   &id,
  std::shared_ptr<const utils::audio::AudioBuffer> data)
{
  if (const auto it = cache_.find (id); it != cache_.end ())
    {
      // Another reader decoded and cached the same block first.
      lru_order_.splice (lru_order_.begin (), lru_order_, it->second);
      return it->second->data;
    }

  const auto entry_bytes =
    static_cast<size_t> (data->getNumChannels ())
    * static_cast<size_t> (data->getNumSamples ()) * sizeof (float);
  lru_order_.push_front (
    CacheEntry{ .id = id, .data = std::move (data), .bytes = entry_bytes });
  auto cached = lru_order_.front ().data;
  try
    {
      cache_.emplace (id, lru_order_.begin ());
    }
  catch (...)
    {
      lru_order_.pop_front ();
      throw;
    }
  cache_bytes_ += entry_bytes;

  evict_over_budget ();

  return cached;
}

std::shared_ptr<const utils::audio::AudioBuffer>
AudioBlockStore::read_block (const BlockId &id)
{
  const auto path = block_path (id);

  {
    const std::lock_guard lock (mutex_);
    if (const auto it = cache_.find (id); it != cache_.end ())
      {
        lru_order_.splice (lru_order_.begin (), lru_order_, it->second);
        return it->second->data;
      }
  }

  // Decoding runs without the lock. The pending read keeps delete_block()
  // from removing the file while the decode runs, so the block is never
  // cached after its file was removed.
  const PendingRead pending_read (*this, id);
  auto              data = decode_block_file (id, path);

  const std::lock_guard lock (mutex_);
  return cache_decoded_block (id, std::move (data));
}

bool
AudioBlockStore::has_block (const BlockId &id) const
{
  std::error_code ec;
  return std::filesystem::exists (block_path (id), ec);
}

bool
AudioBlockStore::delete_block (const BlockId &id)
{
  const auto path = block_path (id);

  std::unique_lock lock (mutex_);

  // A decode in flight holds the block file open and would cache the block
  // again after it was removed here.
  pending_reads_cv_.wait (lock, [&] { return !pending_reads_.contains (id); });

  if (const auto it = cache_.find (id); it != cache_.end ())
    {
      cache_bytes_ -= it->second->bytes;
      lru_order_.erase (it->second);
      cache_.erase (it);
    }

  return utils::io::remove (path);
}

std::vector<BlockId>
AudioBlockStore::get_all_block_ids () const
{
  std::vector<BlockId> ids;
  std::error_code      ec;
  for (
    auto it = std::filesystem::directory_iterator (blocks_directory_, ec);
    it != std::filesystem::directory_iterator (); ++it)
    {
      if (!it->is_regular_file (ec))
        {
          continue;
        }
      BlockId id{
        utils::Utf8String::from_path (it->path ().filename ()).str (),
      };
      if (id.is_valid ())
        {
          ids.push_back (std::move (id));
        }
    }
  return ids;
}

const std::filesystem::path &
AudioBlockStore::get_blocks_directory () const
{
  return blocks_directory_;
}

void
AudioBlockStore::set_cache_budget_bytes (size_t bytes)
{
  const std::lock_guard lock (mutex_);
  cache_budget_bytes_ = bytes;
  evict_over_budget ();
}

size_t
AudioBlockStore::cached_block_count () const
{
  const std::lock_guard lock (mutex_);
  return cache_.size ();
}

size_t
AudioBlockStore::cached_bytes () const
{
  const std::lock_guard lock (mutex_);
  return cache_bytes_;
}

void
AudioBlockStore::evict_over_budget ()
{
  while (cache_bytes_ > cache_budget_bytes_ && !lru_order_.empty ())
    {
      const auto &oldest = lru_order_.back ();
      cache_bytes_ -= oldest.bytes;
      cache_.erase (oldest.id);
      lru_order_.pop_back ();
    }
}

} // namespace zrythm::dsp
