// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <span>
#include <utility>

#include <QColor>
#include <QImage>
#include <QRgb>
#include <QtGlobal>

namespace zrythm::test_helpers
{

/**
 * @brief The bits of a pixel that hold red, green and blue.
 */
inline constexpr QRgb kRgbMask{ 0x00FF'FF'FF };

/**
 * @brief Largest difference of one color channel that still counts as equal
 * between a captured image and its golden image.
 */
inline constexpr int kGoldenChannelTolerance{ 0 };

/**
 * @brief Largest share of pixels that may differ between a captured image and
 * its golden image.
 */
inline constexpr double kGoldenMaxDifferingShare{ 0.0 };

/**
 * @brief How much two images of the same size differ.
 */
struct ImageDifference
{
  /** @brief Largest difference of one color channel over all pixels. */
  int max_channel_difference;
  /** @brief Share of pixels where one color channel differs by more than the
   * channel tolerance. */
  double share;
};

/**
 * @brief Returns the largest difference of red, green or blue between two
 * pixels.
 *
 * @param a The first pixel.
 * @param b The second pixel.
 */
constexpr int
measure_channel_difference (const QRgb a, const QRgb b)
{
  return (std::max) ({
    qAbs (qRed (a) - qRed (b)),
    qAbs (qGreen (a) - qGreen (b)),
    qAbs (qBlue (a) - qBlue (b)),
  });
}

/**
 * @brief Returns the pixels of an image as rows of 32-bit ARGB values.
 *
 * @param image The image, in any format.
 */
inline QImage
convert_to_argb (const QImage &image)
{
  return image.convertToFormat (QImage::Format_ARGB32);
}

/**
 * @brief Measures how much of an image is painted.
 *
 * A pixel is painted when its red, green or blue differs from @p background.
 *
 * @param image The image, in any format.
 * @param background The color of the surface under the image.
 * @return 0 when no pixel is painted, 1 when every pixel is painted.
 */
inline double
measure_painted_share (const QImage &image, const QColor &background)
{
  const QImage   argb = convert_to_argb (image);
  const QRgb     background_rgb = background.rgb () & kRgbMask;
  std::ptrdiff_t painted = 0;
  for (const auto y : std::views::iota (0, argb.height ()))
    {
      const auto * line =
        reinterpret_cast<const QRgb *> (argb.constScanLine (y));
      painted += std::ranges::count_if (
        std::span (line, static_cast<std::size_t> (argb.width ())),
        [background_rgb] (const QRgb pixel) {
          return (pixel & kRgbMask) != background_rgb;
        });
    }
  const auto pixel_count =
    static_cast<std::ptrdiff_t> (argb.width ())
    * static_cast<std::ptrdiff_t> (argb.height ());
  return pixel_count == 0
           ? 0.0
           : static_cast<double> (painted) / static_cast<double> (pixel_count);
}

/**
 * @brief Measures how much one image differs from another.
 *
 * @param actual The captured image, in any format.
 * @param expected The image to compare against, in any format. It must have
 * the same size as @p actual.
 * @param channel_tolerance The largest difference of one color channel of a
 * pixel that counts as equal.
 * @return The largest channel difference and the share of differing pixels.
 */
inline ImageDifference
measure_image_difference (
  const QImage &actual,
  const QImage &expected,
  const int     channel_tolerance)
{
  const QImage actual_argb = convert_to_argb (actual);
  const QImage expected_argb = convert_to_argb (expected);
  assert (actual_argb.size () == expected_argb.size ());
  ImageDifference difference{ .max_channel_difference = 0, .share = 0.0 };
  std::ptrdiff_t  differing = 0;
  for (const auto y : std::views::iota (0, actual_argb.height ()))
    {
      const auto * actual_line =
        reinterpret_cast<const QRgb *> (actual_argb.constScanLine (y));
      const auto * expected_line =
        reinterpret_cast<const QRgb *> (expected_argb.constScanLine (y));
      const auto count = static_cast<std::size_t> (actual_argb.width ());
      for (
        const auto [actual_pixel, expected_pixel] : std::views::zip (
          std::span (actual_line, count), std::span (expected_line, count)))
        {
          const int pixel_difference =
            measure_channel_difference (actual_pixel, expected_pixel);
          difference.max_channel_difference =
            (std::max) (difference.max_channel_difference, pixel_difference);
          differing +=
            static_cast<std::ptrdiff_t> (pixel_difference > channel_tolerance);
        }
    }
  const auto pixel_count =
    static_cast<std::ptrdiff_t> (actual_argb.width ())
    * static_cast<std::ptrdiff_t> (actual_argb.height ());
  difference.share =
    pixel_count == 0
      ? 0.0
      : static_cast<double> (differing) / static_cast<double> (pixel_count);
  return difference;
}

} // namespace zrythm::test_helpers
