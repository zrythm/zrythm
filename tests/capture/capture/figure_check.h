// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
#include <filesystem>

#include <QImage>
#include <QString>
#include <QtGlobal>

#include "helpers/golden_image.h"

#include "capture/figure_definition.h"

namespace zrythm::capture
{

/**
 * @brief The largest size of the golden image of a figure. A figure can
 * hold a whole window.
 */
inline constexpr test_helpers::GoldenImageLimits kFigureImageLimits{
  .max_pixels = kMaxWindowPixels,
  .max_bytes = qsizetype{ 4 } * 1024 * 1024,
};

/**
 * @brief The factor by which the golden image of a figure is smaller than
 * the image of the figure. Each pixel of the golden image is the mean of
 * the pixels of a square of this many pixels of the image of the figure.
 */
inline constexpr int kGoldenReductionFactor{ 2 };

/**
 * @brief The files of a figure.
 */
struct FigurePaths
{
  /** @brief The directory of the golden images. */
  std::filesystem::path golden_root;
  /** @brief The golden image of the figure. */
  std::filesystem::path golden;
  /** @brief The directory of the images of the manual. */
  std::filesystem::path manual_root;
  /** @brief The image of the figure in the manual. The figure has none
   * when the path is empty. */
  std::filesystem::path manual;
};

/**
 * @brief What check_figure() writes.
 */
struct FigureCheckOptions
{
  /** @brief Writes the golden images that are missing or different. */
  bool update_goldens{};
  /** @brief Writes the images of the manual, at full size, that are
   * missing or different. */
  bool update_manual{};
};

enum class FigureOutcome
{
  /** @brief The image is within the tolerance of the golden image. */
  Passed,
  /** @brief The golden image is missing or different, or an image could
   * not be written. */
  Failed,
  /** @brief The golden image or the image in the manual was missing or
   * different and was written. */
  Updated,
};

/**
 * @brief The result of the check of one figure.
 */
struct FigureCheck
{
  FigureOutcome outcome{};
  /** @brief The problems and the written images, one per line. Empty when
   * the figure passed. */
  QString message;
};

/**
 * @brief Returns the files of @p figure.
 *
 * @param figure The figure.
 * @param golden_root The directory of the golden images.
 * @param manual_root The directory of the images of the manual.
 * @return The files, or the reason when the name of the figure is not a
 * relative path that stays inside @p golden_root, or the name of the image
 * in the manual is not a file name with the extension .png.
 */
[[nodiscard]] std::expected<FigurePaths, QString>
make_figure_paths (
  const FigureDefinition      &figure,
  const std::filesystem::path &golden_root,
  const std::filesystem::path &manual_root);

/**
 * @brief Compares the image of @p figure with its golden image.
 *
 * The image is reduced by kGoldenReductionFactor before the comparison,
 * and a golden image that the options make the function write is the
 * reduced image. The image in the manual has no reference image: when
 * the options say to write it and the golden image caused no problem,
 * the function writes @p image at full size when the file is missing or
 * different.
 *
 * An image is only written when it is missing or different, so an image
 * that matches keeps its bytes.
 *
 * @param image The image of the figure, at full size.
 * @param figure The figure, for its tolerance.
 * @param paths The files of the figure.
 * @param options What to write.
 * @return The result.
 */
[[nodiscard]] FigureCheck
check_figure (
  const QImage             &image,
  const FigureDefinition   &figure,
  const FigurePaths        &paths,
  const FigureCheckOptions &options);

} // namespace zrythm::capture
