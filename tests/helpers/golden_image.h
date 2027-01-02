// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <QByteArray>
#include <QImage>
#include <QString>
#include <QtGlobal>

#include <zlib.h>

namespace zrythm::test_helpers
{

using namespace Qt::StringLiterals;

/**
 * @brief Largest number of pixels of a golden image.
 */
inline constexpr qint64 kGoldenMaxPixels{ qint64{ 800 } * 600 };

/**
 * @brief Largest size in bytes of the file of a golden image.
 */
inline constexpr qsizetype kGoldenMaxBytes{ qsizetype{ 512 } * 1024 };

/**
 * @brief Compression level of zlib in a golden image.
 */
inline constexpr int kGoldenZlibLevel{ 9 };

/**
 * @brief The 8 bytes that start every PNG file.
 */
inline constexpr std::array<std::uint8_t, 8> kPngSignature{
  0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a,
};

/**
 * @brief Number of bytes of one pixel of a golden image: red, green, blue and
 * alpha.
 */
inline constexpr std::size_t kGoldenBytesPerPixel{ 4 };

/**
 * @brief The largest size of a golden image.
 */
struct GoldenImageLimits
{
  /** @brief Largest number of pixels of the image. */
  qint64 max_pixels{ kGoldenMaxPixels };
  /** @brief Largest size in bytes of the file of the image. */
  qsizetype max_bytes{ kGoldenMaxBytes };
};

/**
 * @brief A zlib compression stream that keeps its output in memory.
 */
class ZlibDeflater
{
public:
  /**
   * @param level The compression level, from 0 (no compression) to 9 (the
   * fewest bytes).
   */
  explicit ZlibDeflater (const int level)
      : init_result_ (deflateInit (&stream_, level))
  {
  }

  ~ZlibDeflater () { end (); }

  ZlibDeflater (const ZlibDeflater &) = delete;
  ZlibDeflater (ZlibDeflater &&) = delete;
  auto operator= (const ZlibDeflater &) -> ZlibDeflater & = delete;
  auto operator= (ZlibDeflater &&) -> ZlibDeflater & = delete;

  /**
   * @brief Compresses bytes and ends the deflate data at a byte boundary
   * after them, so that a decompressor can restart there and read the bytes
   * that follow without the bytes before them. The stream stays open until
   * finish().
   *
   * @param bytes The bytes. The stream reads them and does not change them.
   * @return Nothing, or the reason when zlib fails.
   */
  std::expected<void, QString>
  append (const std::span<const std::uint8_t> bytes)
  {
    return run (bytes, Z_FULL_FLUSH);
  }

  /**
   * @brief Ends the stream. Nothing can be appended after this call.
   *
   * @return Nothing, or the reason when zlib fails.
   */
  std::expected<void, QString> finish () { return run ({}, Z_FINISH); }

  /**
   * @brief Returns the bytes of the compressed stream so far.
   */
  [[nodiscard]] std::span<const std::uint8_t> output () const
  {
    return std::span<const std::uint8_t>{ output_.data (), used_ };
  }

private:
  /** @brief Ends the stream of zlib. */
  void end ()
  {
    if (init_result_ == Z_OK)
      deflateEnd (&stream_);
  }

  /**
   * @brief Feeds bytes to deflate until it ends the flush.
   */
  std::expected<void, QString>
  run (const std::span<const std::uint8_t> bytes, const int flush)
  {
    if (init_result_ != Z_OK)
      return std::unexpected (describe_error ("deflateInit", init_result_));
    // zlib does not change the input, but its input pointer is mutable
    // unless ZLIB_CONST is defined.
    stream_.next_in = const_cast<std::uint8_t *> (bytes.data ());
    stream_.avail_in = static_cast<uInt> (bytes.size ());
    // deflate ends Z_FULL_FLUSH when it returns with free output space, and
    // it ends Z_FINISH when it returns Z_STREAM_END.
    for (bool flush_ended = false; !flush_ended;)
      {
        make_output_space ();
        stream_.next_out = output_.data () + used_;
        stream_.avail_out = static_cast<uInt> (output_.size () - used_);
        const int result = deflate (&stream_, flush);
        used_ = output_.size () - stream_.avail_out;
        if (result != Z_OK && result != Z_STREAM_END)
          return std::unexpected (describe_error ("deflate", result));
        flush_ended =
          stream_.avail_in == 0
          && (flush == Z_FINISH ? result == Z_STREAM_END : stream_.avail_out != 0);
      }
    return {};
  }

  /** @brief Makes room for the output of the next call to deflate. */
  void make_output_space ()
  {
    if (output_.size () - used_ >= kMinFreeOutput)
      return;
    // The buffer roughly doubles in size, so a stream needs a logarithmic
    // number of reallocations.
    output_.resize (used_ + (std::max) (kMinFreeOutput, output_.size ()));
  }

  /**
   * @brief Returns the text of an error of zlib.
   *
   * @param function The name of the zlib function.
   * @param code The code that the function returned.
   */
  [[nodiscard]] QString
  describe_error (const char * function, const int code) const
  {
    QString text = u"zlib %1 returned %2"_s.arg (
      QString::fromLatin1 (function), QString::number (code));
    if (stream_.msg != nullptr)
      text += u": %1"_s.arg (QString::fromLatin1 (stream_.msg));
    return text;
  }

  /**
   * @brief The fewest free bytes that a call to deflate gets. zlib needs more
   * than 6 bytes of room for the marker of a flush.
   */
  static constexpr std::size_t kMinFreeOutput{ 4096 };

  z_stream                  stream_{};
  std::vector<std::uint8_t> output_;
  std::size_t               used_{};
  const int                 init_result_;
};

/**
 * @brief Returns the number of bytes that bytes take in a new zlib stream of
 * the golden image level.
 *
 * @param bytes The bytes.
 * @return The number of compressed bytes, or the reason when zlib fails.
 */
inline std::expected<std::size_t, QString>
measure_compressed_size (const std::span<const std::uint8_t> bytes)
{
  ZlibDeflater deflater{ kGoldenZlibLevel };
  if (const auto appended = deflater.append (bytes); !appended)
    return std::unexpected (appended.error ());
  if (const auto finished = deflater.finish (); !finished)
    return std::unexpected (finished.error ());
  return deflater.output ().size ();
}

/**
 * @brief The filter of a row of a PNG image. The value is the filter number
 * of the PNG format.
 */
enum class PngFilter : std::uint8_t
{
  /** @brief The byte itself. */
  None,
  /** @brief The byte minus the byte of the pixel left of it. */
  Sub,
  /** @brief The byte minus the byte above it. */
  Up,
  /** @brief The byte minus the mean of the byte of the pixel left of it and
   * the byte above it. */
  Average,
  /** @brief The byte minus the nearest of three bytes: the byte of the pixel
   * left of it, the byte above it and the byte above left of it. */
  Paeth,
};

/**
 * @brief Every PNG filter, in the order of its filter number.
 */
inline constexpr std::array kPngFilters{
  PngFilter::None,    PngFilter::Sub,   PngFilter::Up,
  PngFilter::Average, PngFilter::Paeth,
};

/**
 * @brief Returns the byte that the Paeth filter selects: of three bytes, the
 * one that is nearest to their sum left + above - above_left. When two bytes
 * are at the same distance, the one that comes first in the parameter list
 * wins.
 */
constexpr int
predict_paeth (const int left, const int above, const int above_left)
{
  const int distance_left = std::abs (above - above_left);
  const int distance_above = std::abs (left - above_left);
  const int distance_above_left = std::abs (left + above - (2 * above_left));
  if (distance_left <= distance_above && distance_left <= distance_above_left)
    return left;
  if (distance_above <= distance_above_left)
    return above;
  return above_left;
}

/**
 * @brief Returns the byte from which a PNG filter derives the byte of a row.
 *
 * @param filter The filter.
 * @param left The byte of the pixel left of the pixel, or 0 at the start of
 * the row.
 * @param above The byte above, or 0 in the first row.
 * @param above_left The byte above left, or 0 at the start of the row or in
 * the first row.
 */
constexpr int
predict_png_byte (
  const PngFilter filter,
  const int       left,
  const int       above,
  const int       above_left)
{
  switch (filter)
    {
    case PngFilter::None:
      return 0;
    case PngFilter::Sub:
      return left;
    case PngFilter::Up:
      return above;
    case PngFilter::Average:
      return (left + above) / 2;
    case PngFilter::Paeth:
      return predict_paeth (left, above, above_left);
    }
  std::unreachable ();
}

/**
 * @brief Applies a PNG filter to a row.
 *
 * @param filter The filter.
 * @param row The bytes of the row: red, green, blue and alpha for each pixel.
 * @param above The bytes of the row above. It is empty for the first row of
 * the image, and it has the size of the row otherwise.
 * @return The filter byte followed by the filtered bytes. A filtered byte is
 * the byte of the row minus the byte that the filter predicts for it, modulo
 * 256.
 */
inline std::vector<std::uint8_t>
filter_png_row (
  const PngFilter                     filter,
  const std::span<const std::uint8_t> row,
  const std::span<const std::uint8_t> above)
{
  std::vector<std::uint8_t> filtered{ static_cast<std::uint8_t> (filter) };
  filtered.reserve (row.size () + 1);
  for (const auto i : std::views::iota (std::size_t{ 0 }, row.size ()))
    {
      const bool has_left = i >= kGoldenBytesPerPixel;
      const int  left = has_left ? row[i - kGoldenBytesPerPixel] : 0;
      const int  up = above.empty () ? 0 : above[i];
      const int  above_left =
        has_left && !above.empty () ? above[i - kGoldenBytesPerPixel] : 0;
      filtered.push_back (
        static_cast<std::uint8_t> (
          row[i] - predict_png_byte (filter, left, up, above_left)));
    }
  return filtered;
}

/**
 * @brief Filters a row with the PNG filter that gives the fewest compressed
 * bytes.
 *
 * @param row The bytes of the row: red, green, blue and alpha for each pixel.
 * @param above The bytes of the row above. It is empty for the first row of
 * the image, and it has the size of the row otherwise.
 * @return The filter byte followed by the filtered bytes, or the reason when
 * zlib fails. When two filters give the same number of bytes, the filter
 * with the lower number wins.
 */
inline std::expected<std::vector<std::uint8_t>, QString>
minimize_png_row (
  const std::span<const std::uint8_t> row,
  const std::span<const std::uint8_t> above)
{
  std::optional<std::size_t> best_size;
  std::vector<std::uint8_t>  best_filtered;
  for (const auto filter : kPngFilters)
    {
      auto       filtered = filter_png_row (filter, row, above);
      const auto size = measure_compressed_size (filtered);
      if (!size)
        return std::unexpected (size.error ());
      if (!best_size || *size < *best_size)
        {
          best_size = *size;
          best_filtered = std::move (filtered);
        }
    }
  return best_filtered;
}

/**
 * @brief Appends a number to bytes, with its most significant byte first.
 *
 * @param bytes The bytes.
 * @param value The number.
 */
inline void
append_big_endian (std::vector<std::uint8_t> &bytes, const std::uint32_t value)
{
  const auto encoded =
    std::views::iota (0, 4)
    | std::views::transform ([value] (const int byte_index) {
        return static_cast<std::uint8_t> (value >> (24 - (8 * byte_index)));
      });
  bytes.append_range (encoded);
}

/**
 * @brief Number of bytes of the type of a chunk of the PNG format.
 */
inline constexpr std::size_t kPngTypeSize{ 4 };

/**
 * @brief Appends a chunk of the PNG format to a file.
 *
 * A chunk is the number of its data bytes, 4 letters, the data, and a CRC-32
 * of the letters and the data. Each number has its most significant byte
 * first.
 *
 * @param file The bytes of the file so far.
 * @param type The chunk type as a string literal of 4 letters, for example
 * "IHDR".
 * @param data The data of the chunk.
 */
inline void
append_png_chunk (
  std::vector<std::uint8_t>              &file,
  std::span<const char, kPngTypeSize + 1> type,
  const std::span<const std::uint8_t>     data)
{
  append_big_endian (file, static_cast<std::uint32_t> (data.size ()));
  const auto letters_and_data_begin = file.size ();
  file.append_range (type.first<kPngTypeSize> ());
  file.append_range (data);
  const uLong crc = crc32 (
    0L, reinterpret_cast<const Bytef *> (file.data () + letters_and_data_begin),
    static_cast<uInt> (kPngTypeSize + data.size ()));
  append_big_endian (file, static_cast<std::uint32_t> (crc));
}

/**
 * @brief Returns the data of the IHDR chunk of a golden image: 8 bits each of
 * red, green, blue and alpha, and no interlacing.
 *
 * @param width The width of the image in pixels.
 * @param height The height of the image in pixels.
 */
inline std::vector<std::uint8_t>
make_png_image_header (const int width, const int height)
{
  std::vector<std::uint8_t> data;
  append_big_endian (data, static_cast<std::uint32_t> (width));
  append_big_endian (data, static_cast<std::uint32_t> (height));
  constexpr std::uint8_t bit_depth{ 8 };
  constexpr std::uint8_t color_type_rgba{ 6 };
  constexpr std::uint8_t no_method{ 0 };
  data.insert (
    data.end (),
    { bit_depth, color_type_rgba, no_method, no_method, no_method });
  return data;
}

/**
 * @brief Encodes an image as a golden image: a PNG file whose zlib stream
 * restarts at every row and that uses, for each row, the PNG filter with the
 * fewest compressed bytes.
 *
 * Each row of the image is compressed on its own. A change in one row changes
 * the bytes of that row, and it can change the bytes of the row below it,
 * because a filter can use the row above. The other rows keep their bytes.
 *
 * @param image The image, in any format. The golden image holds 8-bit red,
 * green, blue and alpha.
 * @param max_pixels The largest number of pixels of the image.
 * @return The bytes of the file, or the reason when the image is null or has
 * more pixels than @p max_pixels.
 */
inline std::expected<QByteArray, QString>
encode_golden_image (const QImage &image, qint64 max_pixels = kGoldenMaxPixels)
{
  if (image.isNull ())
    return std::unexpected (u"The image is null."_s);
  const auto pixel_count =
    static_cast<qint64> (image.width ()) * image.height ();
  if (pixel_count > max_pixels)
    {
      return std::unexpected (
        u"The image is %1x%2 and has %3 pixels. A golden image may have at most %4 pixels."_s
          .arg (
            QString::number (image.width ()), QString::number (image.height ()),
            QString::number (pixel_count), QString::number (max_pixels)));
    }
  const QImage      rgba = image.convertToFormat (QImage::Format_RGBA8888);
  const std::size_t row_size =
    static_cast<std::size_t> (rgba.width ()) * kGoldenBytesPerPixel;
  ZlibDeflater                  stream{ kGoldenZlibLevel };
  std::span<const std::uint8_t> above;
  for (const auto y : std::views::iota (0, rgba.height ()))
    {
      const std::span row{
        reinterpret_cast<const std::uint8_t *> (rgba.constScanLine (y)), row_size
      };
      auto filtered_row = minimize_png_row (row, above);
      if (!filtered_row)
        return std::unexpected (filtered_row.error ());
      if (const auto appended = stream.append (*filtered_row); !appended)
        return std::unexpected (appended.error ());
      above = row;
    }
  if (const auto finished = stream.finish (); !finished)
    return std::unexpected (finished.error ());

  std::vector<std::uint8_t> file;
  file.insert (file.end (), kPngSignature.begin (), kPngSignature.end ());
  const auto header = make_png_image_header (rgba.width (), rgba.height ());
  append_png_chunk (file, "IHDR", header);
  append_png_chunk (file, "IDAT", stream.output ());
  append_png_chunk (file, "IEND", {});
  return QByteArray (
    reinterpret_cast<const char *> (file.data ()),
    static_cast<qsizetype> (file.size ()));
}

/**
 * @brief The types of the chunks of a golden image file, in their order.
 */
inline constexpr std::array<std::string_view, 3> kPngChunkTypes{
  "IHDR",
  "IDAT",
  "IEND",
};

/**
 * @brief Number of bytes of the checksum at the end of a zlib stream.
 */
inline constexpr std::size_t kZlibChecksumSize{ 4 };

/**
 * @brief Number of bytes of the length of a chunk of the PNG format.
 */
inline constexpr std::size_t kPngLengthSize{ 4 };

/**
 * @brief Number of bytes of the CRC-32 of a chunk of the PNG format.
 */
inline constexpr std::size_t kPngCrcSize{ 4 };

/**
 * @brief Number of bytes before the data of a chunk of the PNG format: the
 * length and the type.
 */
inline constexpr std::size_t kPngChunkHeaderSize{
  kPngLengthSize + kPngTypeSize
};

/**
 * @brief Returns the number in 4 bytes, with the most significant byte first.
 */
constexpr std::uint32_t
read_big_endian (const std::span<const std::uint8_t, 4> bytes)
{
  return std::ranges::fold_left (
    bytes, std::uint32_t{ 0 },
    [] (const std::uint32_t value, const std::uint8_t byte) {
      return (value << 8) | static_cast<std::uint32_t> (byte);
    });
}

/**
 * @brief Returns the compressed image data of a golden image file: the data
 * of its IDAT chunk without the checksum of the zlib stream.
 *
 * Each row of the image is a part of the data on its own.
 *
 * @param file The bytes of the file. Its chunks are IHDR, IDAT and IEND, in
 * this order.
 * @return The data, or the reason when the file does not have this layout.
 */
inline std::expected<QByteArray, QString>
extract_png_compressed_data (const QByteArray &file)
{
  const auto fail = [] -> std::expected<QByteArray, QString> {
    return std::unexpected (
      u"The file is not a PNG file with an IHDR chunk, one IDAT chunk and an IEND chunk, in this order."_s);
  };
  const auto * const bytes =
    reinterpret_cast<const std::uint8_t *> (file.constData ());
  const std::span file_bytes{ bytes, static_cast<std::size_t> (file.size ()) };
  if (!std::ranges::starts_with (file_bytes, kPngSignature))
    return fail ();
  std::size_t   offset = kPngSignature.size ();
  std::size_t   idat_offset{};
  std::uint32_t idat_length{};
  for (const auto type : kPngChunkTypes)
    {
      if (file_bytes.size () - offset < kPngChunkHeaderSize + kPngCrcSize)
        return fail ();
      const std::span<const std::uint8_t, kPngChunkHeaderSize> header{
        bytes + offset, kPngChunkHeaderSize
      };
      const auto length = read_big_endian (header.first<kPngLengthSize> ());
      offset += kPngChunkHeaderSize;
      if (
        !std::ranges::equal (header.last<kPngTypeSize> (), type)
        || file_bytes.size () - offset < length + kPngCrcSize)
        return fail ();
      if (type == "IDAT")
        {
          idat_offset = offset;
          idat_length = length;
        }
      offset += length + kPngCrcSize;
    }
  if (offset != file_bytes.size () || idat_length <= kZlibChecksumSize)
    return fail ();
  return file.sliced (
    static_cast<qsizetype> (idat_offset),
    static_cast<qsizetype> (idat_length - kZlibChecksumSize));
}

} // namespace zrythm::test_helpers
