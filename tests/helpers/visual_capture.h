// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <expected>
#include <filesystem>
#include <ranges>
#include <system_error>

#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/utf8_string.h"

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRect>
#include <QRectF>
#include <QString>
#include <QtCore/qtestsupport_core.h>
#include <QtGlobal>

#include "helpers/golden_image.h"
#include "helpers/visual_comparison.h"

namespace zrythm::test_helpers
{

using namespace Qt::StringLiterals;

/**
 * @brief Name of the environment variable that makes the tests write their
 * golden images. Its value must be 1.
 */
inline constexpr char kGoldenUpdateEnvironmentVariable[] =
  "ZRYTHM_UPDATE_GOLDENS";

/**
 * @brief How long capture_item waits for the window of an item to become the
 * active window, in milliseconds.
 */
inline constexpr int kWindowActivationTimeoutMs = 5000;

/**
 * @brief The difference between a captured image and its golden image that
 * still counts as equal.
 */
struct GoldenTolerance
{
  /** @brief Largest difference of one channel (red, green, blue or alpha) of
   * a pixel that counts as equal. */
  int channel{ kGoldenChannelTolerance };
  /** @brief Largest share of pixels that may differ. */
  double max_differing_share{ kGoldenMaxDifferingShare };
};

/**
 * @brief The result of the comparison of a captured image with its golden
 * image.
 */
struct GoldenComparison
{
  /** @brief True when both images have the same size and differ less than the
   * tolerance. */
  bool matches;
  /** @brief The outcome as text for a test report. */
  QString message;
  /** @brief Largest difference of one channel (red, green, blue or alpha)
   * over all pixels. It is 0 when the images have different sizes. */
  int max_channel_difference;
  /** @brief Share of the pixels that differ by more than the channel
   * tolerance. It is 1 when the images have different sizes. */
  double differing_share;
};

/**
 * @brief Returns a path as text.
 *
 * @param path The path.
 */
inline QString
convert_path_to_text (const std::filesystem::path &path)
{
  return zrythm::utils::Utf8String::from_path (path).to_qstring ();
}

/**
 * @brief Renders the items of the window on a transparent background and
 * returns the pixels under an item.
 *
 * The function waits until the window is the active window. With the
 * offscreen platform plugin, a shown window that is not a tooltip becomes
 * the active window through an event that the event loop processes. The
 * function then takes the frame of the window with
 * QQuickWindow::grabWindow(), which renders synchronously, so the image
 * shows the current state of the item tree. The color of the window is
 * transparent, so a pixel that no item paints has an alpha channel of 0.
 *
 * @param item The item. It must be in a shown window, and a part of it must
 * lie inside the window.
 * @return The image, or the reason when the item cannot be captured: the
 * item is null or in no window, its window is not shown or does not become
 * the active window within kWindowActivationTimeoutMs milliseconds, the
 * color of the window is not transparent, the item leaves its window during
 * the wait, the window renders no image or an image without an alpha
 * channel, or no pixel of the item lies inside the window.
 */
inline std::expected<QImage, QString>
capture_item (const QQuickItem * item)
{
  if (item == nullptr)
    return std::unexpected (u"The item is null."_s);
  // The wait runs the event loop, so the item and its window can be deleted
  // or detached during the wait.
  const QPointer<const QQuickItem> guarded_item (item);
  const QPointer<QQuickWindow>     window (item->window ());
  if (window == nullptr)
    return std::unexpected (u"The item is not in a window."_s);
  if (!window->isVisible ())
    return std::unexpected (u"The window of the item is not shown."_s);
  if (window->color ().alpha () != 0)
    {
      return std::unexpected (
        u"The color of the window of the item is not transparent, so the pixels that no item paints are not transparent."_s);
    }
  const bool active = QTest::qWaitFor (
    [&window] { return window && window->isActive (); },
    kWindowActivationTimeoutMs);
  const bool in_window =
    window && guarded_item && guarded_item->window () == window;
  if (!in_window)
    {
      return std::unexpected (
        u"The item or its window was deleted, or the item left its window, while the function waited for the activation of the window."_s);
    }
  if (!active)
    {
      return std::unexpected (
        u"The window of the item did not become the active window within %1 milliseconds."_s
          .arg (kWindowActivationTimeoutMs));
    }
  const QImage frame = window->grabWindow ();
  if (frame.isNull ())
    return std::unexpected (
      u"The window of the item did not render an image."_s);
  if (!frame.hasAlphaChannel ())
    {
      return std::unexpected (
        u"The window of the item rendered an image without an alpha channel."_s);
    }
  // A text input reports the rectangle of its text as its bounding
  // rectangle, so the capture takes the rectangle of the item from its
  // size.
  const QRectF scene_rect =
    item->mapRectToScene (QRectF (0, 0, item->width (), item->height ()));
  const qreal scale = frame.devicePixelRatio ();
  const QRect pixel_rect =
    QRectF (
      scene_rect.left () * scale, scene_rect.top () * scale,
      scene_rect.width () * scale, scene_rect.height () * scale)
      .toAlignedRect ()
      .intersected (frame.rect ());
  if (pixel_rect.isEmpty ())
    return std::unexpected (u"No pixel of the item lies inside its window."_s);
  return frame.copy (pixel_rect);
}

/**
 * @brief Returns the path of a golden image.
 *
 * @param root The directory of the golden images.
 * @param name The name of the golden image without its file extension, for
 * example "style/Button-resting-dark". Each slash starts a subdirectory.
 * @return The path, or the reason when the name is not a relative path that
 * stays inside @p root.
 */
inline std::expected<std::filesystem::path, QString>
make_golden_path (const std::filesystem::path &root, const QString &name)
{
  const std::filesystem::path relative =
    zrythm::utils::Utf8String::from_qstring (name + u".png"_s).to_path ();
  const auto leaves_root = [] (const std::filesystem::path &part) {
    return part.empty () || part == "." || part == "..";
  };
  if (relative.has_root_path () || std::ranges::any_of (relative, leaves_root))
    {
      return std::unexpected (
        u"The golden image name \"%1\" must be a relative path that stays inside the golden image directory."_s
          .arg (name));
    }
  return root / relative;
}

/**
 * @brief Creates the directories on the way to the path of a file.
 *
 * @param path The path of the file.
 * @return Nothing, or the reason when a directory could not be created.
 */
inline std::expected<void, QString>
make_parent_directory (const std::filesystem::path &path)
{
  const auto directory = path.parent_path ();
  if (directory.empty ())
    return {};
  try
    {
      zrythm::utils::io::mkdir (directory);
    }
  catch (const zrythm::utils::ZrythmException &exception)
    {
      return std::unexpected (
        zrythm::utils::Utf8String::from_utf8_encoded_string (exception.what ())
          .to_qstring ());
    }
  return {};
}

/**
 * @brief Saves an image as a PNG file and creates the directories on the way
 * to it.
 *
 * @param image The image.
 * @param path The path of the file.
 * @return Nothing, or the reason when the image could not be written.
 */
inline std::expected<void, QString>
save_image (const QImage &image, const std::filesystem::path &path)
{
  if (const auto made = make_parent_directory (path); !made)
    return std::unexpected (made.error ());
  // The PNG handler maps a compression of 100 to zlib level 9.
  QImageWriter writer (convert_path_to_text (path));
  writer.setCompression (100);
  if (!writer.write (image))
    {
      return std::unexpected (u"Cannot write the image %1: %2"_s.arg (
        convert_path_to_text (path), writer.errorString ()));
    }
  return {};
}

/**
 * @brief Saves an image as a golden image and creates the directories on the
 * way to it.
 *
 * @param image The image.
 * @param path The path of the file of the golden image.
 * @param limits The largest size of the golden image.
 * @return The number of bytes of the file, or the reason when the image is
 * null, is too large for a golden image, or could not be written.
 */
inline std::expected<qsizetype, QString>
save_golden_image (
  const QImage                &image,
  const std::filesystem::path &path,
  const GoldenImageLimits     &limits = {})
{
  const auto encoded = encode_golden_image (image, limits.max_pixels);
  if (!encoded)
    return std::unexpected (encoded.error ());
  if (encoded->size () > limits.max_bytes)
    {
      return std::unexpected (
        u"The golden image %1 takes %2 bytes, and a golden image may take at most %3 bytes."_s
          .arg (
            convert_path_to_text (path), QString::number (encoded->size ()),
            QString::number (limits.max_bytes)));
    }
  if (const auto made = make_parent_directory (path); !made)
    return std::unexpected (made.error ());
  try
    {
      zrythm::utils::io::set_file_contents (
        path, encoded->constData (),
        static_cast<std::size_t> (encoded->size ()));
    }
  catch (const zrythm::utils::ZrythmException &exception)
    {
      return std::unexpected (
        zrythm::utils::Utf8String::from_utf8_encoded_string (exception.what ())
          .to_qstring ());
    }
  return encoded->size ();
}

/**
 * @brief How many bytes of the compressed image data two golden images share.
 */
struct SharedCompressedBytes
{
  /** @brief The bytes that both images have in common. */
  qsizetype shared;
  /** @brief All the bytes of the compressed image data of the second image. */
  qsizetype total;
};

/**
 * @brief Returns how many bytes of their compressed image data two golden
 * image files share: the bytes before their first difference plus the bytes
 * after their last difference.
 *
 * A change in one row of an image changes the data of that row and can change
 * the data of the row below it. The other rows keep their bytes.
 *
 * @param a The path of the first file.
 * @param b The path of the second file.
 * @return The shared bytes and the total bytes, or the reason when a file
 * cannot be read or is not a golden image file.
 */
inline std::expected<SharedCompressedBytes, QString>
measure_shared_compressed_bytes (
  const std::filesystem::path &a,
  const std::filesystem::path &b)
{
  const auto read = [] (const std::filesystem::path &path)
    -> std::expected<QByteArray, QString> {
    try
      {
        return zrythm::utils::io::read_file_contents (path);
      }
    catch (const zrythm::utils::ZrythmException &exception)
      {
        return std::unexpected (
          zrythm::utils::Utf8String::from_utf8_encoded_string (exception.what ())
            .to_qstring ());
      }
  };
  const auto a_file = read (a);
  if (!a_file)
    return std::unexpected (a_file.error ());
  const auto b_file = read (b);
  if (!b_file)
    return std::unexpected (b_file.error ());
  const auto a_data = extract_png_compressed_data (*a_file);
  if (!a_data)
    return std::unexpected (a_data.error ());
  const auto b_data = extract_png_compressed_data (*b_file);
  if (!b_data)
    return std::unexpected (b_data.error ());
  const auto reversed_a = *a_data | std::views::reverse;
  const auto reversed_b = *b_data | std::views::reverse;
  const auto start = std::ranges::distance (
    a_data->cbegin (), std::ranges::mismatch (*a_data, *b_data).in1);
  const auto end = std::ranges::distance (
    reversed_a.begin (), std::ranges::mismatch (reversed_a, reversed_b).in1);
  const auto shorter = (std::min) (a_data->size (), b_data->size ());
  return SharedCompressedBytes{
    .shared = (std::min) (static_cast<qsizetype> (start + end), shorter),
    .total = b_data->size (),
  };
}

/**
 * @brief Returns the directory that holds the captured images of failed
 * comparisons: "zrythm-visual-tests" in the temporary directory of the user.
 */
inline std::filesystem::path
make_difference_directory ()
{
  return zrythm::utils::io::get_temp_path () / "zrythm-visual-tests";
}

/**
 * @brief Reads the image file at @p path.
 *
 * @param path The path of the image file.
 * @param what The kind of the image for the message, for example "golden
 * image".
 * @return The image, or the reason when there is no file at @p path, the file
 * cannot be looked up, or it holds no image.
 */
inline std::expected<QImage, QString>
read_reference_image (const std::filesystem::path &path, const QString &what)
{
  const QString   path_text = convert_path_to_text (path);
  std::error_code lookup_error;
  const bool      exists = std::filesystem::exists (path, lookup_error);
  if (lookup_error)
    {
      const auto reason =
        zrythm::utils::Utf8String::from_utf8_encoded_string (
          lookup_error.message ())
          .to_qstring ();
      return std::unexpected (
        u"Cannot look up the %1 at %2: %3"_s.arg (what, path_text, reason));
    }
  if (!exists)
    {
      return std::unexpected (u"There is no %1 at %2."_s.arg (what, path_text));
    }
  QImageReader reader (path_text);
  const QImage image = reader.read ();
  if (image.isNull ())
    {
      return std::unexpected (u"Cannot read the %1 at %2: %3"_s.arg (
        what, path_text, reader.errorString ()));
    }
  return image;
}

/**
 * @brief Compares a captured image with its golden image, with a given
 * tolerance.
 *
 * When the images differ, the message names the path of the saved captured
 * image. The image is saved in the difference directory under the path that
 * the golden image has in @p golden_root. When the image cannot be saved,
 * the message names the reason.
 *
 * @param captured The captured image.
 * @param golden_path The path of the golden image.
 * @param golden_root The golden image directory.
 * @param tolerance The difference that still counts as equal.
 * @return The comparison, or the reason when the golden image is missing or
 * cannot be read.
 */
inline std::expected<GoldenComparison, QString>
compare_with_reference (
  const QImage                &captured,
  const std::filesystem::path &golden_path,
  const std::filesystem::path &golden_root,
  const GoldenTolerance       &tolerance = {})
{
  const QString golden_text = convert_path_to_text (golden_path);
  const auto    golden = read_reference_image (golden_path, u"golden image"_s);
  if (!golden)
    {
      return std::unexpected (golden.error ());
    }

  GoldenComparison comparison{
    .matches = true,
    .message = {},
    .max_channel_difference = 0,
    .differing_share = 0.0,
  };
  if (captured.size () != golden->size ())
    {
      comparison.matches = false;
      comparison.differing_share = 1.0;
      comparison.message =
        u"The captured image is %1x%2 and the golden image is %3x%4."_s.arg (
          QString::number (captured.width ()),
          QString::number (captured.height ()),
          QString::number (golden->width ()),
          QString::number (golden->height ()));
    }
  else
    {
      const auto difference =
        measure_image_difference (captured, *golden, tolerance.channel);
      comparison.max_channel_difference = difference.max_channel_difference;
      comparison.differing_share = difference.share;
      comparison.matches = difference.share <= tolerance.max_differing_share;
      comparison.message =
        u"%1% of the pixels differ from the golden image by more than %2 per channel. The largest channel difference is %3."_s
          .arg (
            QString::number (difference.share * 100.0, 'f', 2),
            QString::number (tolerance.channel),
            QString::number (difference.max_channel_difference));
    }
  if (comparison.matches)
    {
      comparison.message =
        u"The captured image is within the tolerance of the golden image at %1."_s
          .arg (golden_text);
    }
  else
    {
      const auto                  differences = make_difference_directory ();
      const std::filesystem::path difference_path =
        differences / golden_path.lexically_relative (golden_root);
      if (const auto saved = save_image (captured, difference_path); saved)
        {
          comparison.message += u" Captured image: %1."_s.arg (
            convert_path_to_text (difference_path));
        }
      else
        {
          comparison.message += u" %1"_s.arg (saved.error ());
        }
    }
  return comparison;
}

/**
 * @brief Compares a captured image with its golden image with the tolerance
 * of the golden images of the QML tests.
 *
 * The result is that of compare_with_reference() with the default
 * tolerance. The reason of a missing golden image says how the golden image
 * is written.
 *
 * @param captured The captured image.
 * @param golden_path The path of the golden image.
 * @param golden_root The golden image directory.
 * @return The comparison, or the reason when the golden image is missing or
 * cannot be read.
 */
inline std::expected<GoldenComparison, QString>
compare_with_golden (
  const QImage                &captured,
  const std::filesystem::path &golden_path,
  const std::filesystem::path &golden_root)
{
  auto comparison = compare_with_reference (captured, golden_path, golden_root);
  std::error_code lookup_error;
  if (
    !comparison && !std::filesystem::exists (golden_path, lookup_error)
    && !lookup_error)
    {
      comparison = std::unexpected (
        u"There is no golden image at %1. Set %2=1 and run the tests to write it."_s
          .arg (
            convert_path_to_text (golden_path),
            QString::fromUtf8 (kGoldenUpdateEnvironmentVariable)));
    }
  return comparison;
}

} // namespace zrythm::test_helpers
