// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <expected>
#include <filesystem>
#include <system_error>
#include <utility>

#include <QImage>
#include <QString>
#include <QStringList>

#include "helpers/visual_capture.h"
#include "helpers/visual_comparison.h"

#include "capture/figure_check.h"
#include "capture/figure_definition.h"
#include "capture/figure_image.h"

namespace zrythm::capture
{

namespace
{

using namespace Qt::StringLiterals;

/**
 * @brief The lines that the check of a figure collects.
 */
struct CheckLines
{
  /** @brief A line for each problem. */
  QStringList problems;
  /** @brief The name of each written image. */
  QStringList written;
};

/**
 * @brief Returns whether @p image differs from the image file at @p path.
 *
 * @param image The image.
 * @param path The path of the image file. A missing file differs.
 * @param tolerance The difference that still counts as equal.
 * @return Whether the images differ, or the reason when the file cannot be
 * looked up or read.
 */
std::expected<bool, QString>
differs_from_file (
  const QImage                        &image,
  const std::filesystem::path         &path,
  const test_helpers::GoldenTolerance &tolerance)
{
  auto reference = test_helpers::read_reference_image (path, u"image"_s);
  if (!reference)
    {
      std::error_code lookup_error;
      if (!std::filesystem::exists (path, lookup_error) && !lookup_error)
        return true;
      return std::unexpected (reference.error ());
    }
  if (reference->size () != image.size ())
    return true;
  return test_helpers::measure_image_difference (
           image, *reference, tolerance.channel)
           .share
         > tolerance.max_differing_share;
}

/**
 * @brief Writes @p image to @p path when the file there is missing or
 * differs from @p image.
 *
 * @param image The image.
 * @param path The path of the image file. A missing file differs.
 * @param tolerance The difference that still counts as equal.
 * @param what The name of the image for a message, for example "golden
 * image".
 * @param write Writes @p image to @p path.
 * @param lines Receives a problem or the name of the written image.
 */
template <typename Write>
void
write_image_when_different (
  const QImage                        &image,
  const std::filesystem::path         &path,
  const test_helpers::GoldenTolerance &tolerance,
  const QString                       &what,
  Write                                write,
  CheckLines                          &lines)
{
  const auto differs = differs_from_file (image, path, tolerance);
  if (!differs)
    {
      lines.problems << u"The %1 cannot be read: %2"_s.arg (
        what, differs.error ());
      return;
    }
  if (!*differs)
    return;
  if (const auto result = write (); !result)
    {
      lines.problems << u"The %1 was not written: %2"_s.arg (
        what, result.error ());
      return;
    }
  lines.written << what;
}

/**
 * @brief Compares @p reduced_image with the golden image of @p paths, or
 * writes the golden image when @p update is set.
 *
 * @param reduced_image The image of the figure, reduced by
 * kGoldenReductionFactor.
 * @param figure The figure, for its tolerance.
 * @param paths The files of the figure.
 * @param update Whether to write the golden image when it is missing or
 * different.
 * @param lines Receives a problem or the name of the written golden image.
 */
void
check_golden_image (
  const QImage           &reduced_image,
  const FigureDefinition &figure,
  const FigurePaths      &paths,
  bool                    update,
  CheckLines             &lines)
{
  if (update)
    {
      write_image_when_different (
        reduced_image, paths.golden, figure.tolerance, u"golden image"_s,
        [&] {
          return test_helpers::save_golden_image (
            reduced_image, paths.golden, kFigureImageLimits);
        },
        lines);
      return;
    }
  auto comparison = test_helpers::compare_with_reference (
    reduced_image, paths.golden, paths.golden_root, figure.tolerance);
  if (!comparison)
    {
      lines.problems << u"The golden image cannot be read: %1"_s.arg (
        comparison.error ());
    }
  else if (!comparison->matches)
    {
      lines.problems << u"The image differs from the golden image: %1"_s.arg (
        comparison->message);
    }
}

} // namespace

std::expected<FigurePaths, QString>
make_figure_paths (
  const FigureDefinition      &figure,
  const std::filesystem::path &golden_root,
  const std::filesystem::path &manual_root)
{
  auto golden = test_helpers::make_golden_path (golden_root, figure.name);
  if (!golden)
    return std::unexpected (golden.error ());
  FigurePaths paths;
  paths.golden_root = golden_root;
  paths.golden = std::move (*golden);
  paths.manual_root = manual_root;
  if (figure.manual_file_name)
    {
      auto manual = make_manual_path (manual_root, *figure.manual_file_name);
      if (!manual)
        return std::unexpected (manual.error ());
      paths.manual = std::move (*manual);
    }
  return paths;
}

FigureCheck
check_figure (
  const QImage             &image,
  const FigureDefinition   &figure,
  const FigurePaths        &paths,
  const FigureCheckOptions &options)
{
  CheckLines   lines;
  const QImage reduced_image = reduce_image (image, kGoldenReductionFactor);
  check_golden_image (
    reduced_image, figure, paths, options.update_goldens, lines);
  // The image of a figure that failed its golden image does not go into
  // the manual
  if (
    options.update_manual && !paths.manual.empty () && lines.problems.isEmpty ())
    {
      write_image_when_different (
        image, paths.manual, figure.tolerance, u"image in the manual"_s,
        [&] { return test_helpers::save_image (image, paths.manual); }, lines);
    }
  QStringList message = lines.problems;
  for (const auto &what : lines.written)
    {
      message << u"Wrote the %1."_s.arg (what);
    }
  if (!lines.problems.isEmpty ())
    return FigureCheck{
      .outcome = FigureOutcome::Failed, .message = message.join (u'\n')
    };
  if (!lines.written.isEmpty ())
    {
      return FigureCheck{
        .outcome = FigureOutcome::Updated, .message = message.join (u'\n')
      };
    }
  return FigureCheck{ .outcome = FigureOutcome::Passed, .message = {} };
}

} // namespace zrythm::capture
