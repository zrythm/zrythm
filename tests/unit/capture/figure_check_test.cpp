// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <filesystem>
#include <memory>
#include <ranges>
#include <stdexcept>

#include "utils/io_utils.h"
#include "utils/utf8_string.h"

#include <QByteArray>
#include <QColor>
#include <QFile>
#include <QIODevice>
#include <QImage>
#include <QImageWriter>
#include <QSize>
#include <QString>
#include <QTemporaryDir>
#include <QtCore/Qt>

#include "helpers/visual_capture.h"

#include "capture/figure_check.h"
#include "capture/figure_definition.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace zrythm::capture
{

namespace
{

using namespace Qt::StringLiterals;
using ::testing::HasSubstr;

/** @brief Size of the images of the tests. */
const QSize kSize{ 8, 6 };

/** @brief Size of the golden images of the tests: kSize reduced by
 * kGoldenReductionFactor. */
const QSize kGoldenSize{ 4, 3 };

/** @brief Returns an image of @p size whose pixels are all @p color. */
QImage
solid_image (QColor color, QSize size = kSize)
{
  QImage image (size, QImage::Format_RGB888);
  image.fill (color);
  return image;
}

/** @brief Returns the golden image of a solid image of @p color. */
QImage
golden_of_solid (QColor color)
{
  return solid_image (color, kGoldenSize);
}

/** @brief Returns the image of the file at @p path, in the format of the
 * images of the tests. */
QImage
read_pixels (const std::filesystem::path &path)
{
  return QImage (zrythm::test_helpers::convert_path_to_text (path))
    .convertToFormat (QImage::Format_RGB888);
}

/**
 * @brief Golden and manual directories of one test, removed at the end.
 */
class FigureCheckTest : public ::testing::Test
{
protected:
  FigureCheckTest ()
      : golden_directory_ (
          zrythm::utils::io::make_tmp_dir (u"zrythm-capture-goldens-XXXXXX"_s)),
        manual_directory_ (
          zrythm::utils::io::make_tmp_dir (u"zrythm-capture-manual-XXXXXX"_s))
  {
  }

  /** @brief Returns a figure named interface/toolbar, with the image @p
   * manual_file in the manual when it is not empty. */
  static FigureDefinition figure (const QString &manual_file = {})
  {
    FigureDefinition definition;
    definition.name = u"interface/toolbar"_s;
    definition.title = definition.name;
    if (!manual_file.isEmpty ())
      definition.manual_file_name = manual_file;
    return definition;
  }

  /** @brief Returns the files of @p definition. */
  FigurePaths paths_of (const FigureDefinition &definition) const
  {
    const auto paths =
      make_figure_paths (definition, golden_root (), manual_root ());
    if (!paths)
      throw std::runtime_error (paths.error ().toStdString ());
    return *paths;
  }

  /** @brief Writes @p golden as the golden image of @p definition with
   * QImageWriter. */
  void write_golden_with_other_bytes (
    const FigureDefinition &definition,
    const QImage           &golden) const
  {
    const auto path = paths_of (definition).golden;
    const auto made = zrythm::test_helpers::make_parent_directory (path);
    EXPECT_TRUE (made) << made.error ().toStdString ();
    QImageWriter writer (zrythm::test_helpers::convert_path_to_text (path));
    EXPECT_TRUE (writer.write (golden));
  }

  /** @brief Returns the bytes of the file at @p path. */
  static QByteArray bytes_of (const std::filesystem::path &path)
  {
    QFile file (zrythm::utils::Utf8String::from_path (path).to_qstring ());
    EXPECT_TRUE (file.open (QIODevice::ReadOnly));
    return file.readAll ();
  }

  /** @brief The directory of the golden images. */
  std::filesystem::path golden_root () const
  {
    return zrythm::utils::Utf8String::from_qstring (golden_directory_->path ())
      .to_path ();
  }

  /** @brief The directory of the images of the manual. */
  std::filesystem::path manual_root () const
  {
    return zrythm::utils::Utf8String::from_qstring (manual_directory_->path ())
      .to_path ();
  }

  std::unique_ptr<QTemporaryDir> golden_directory_;
  std::unique_ptr<QTemporaryDir> manual_directory_;
};

TEST_F (FigureCheckTest, PutsTheGoldenImageBelowTheGoldenDirectory)
{
  const auto definition = figure (u"toolbar.png"_s);
  const auto paths =
    make_figure_paths (definition, golden_root (), manual_root ());
  ASSERT_TRUE (paths) << paths.error ().toStdString ();
  EXPECT_EQ (paths->golden_root, golden_root ());
  EXPECT_EQ (paths->golden, golden_root () / "interface" / "toolbar.png");
  EXPECT_EQ (paths->manual_root, manual_root ());
  EXPECT_EQ (paths->manual, manual_root () / "toolbar.png");
}

TEST_F (FigureCheckTest, LeavesTheManualPathEmptyWithoutAManualImage)
{
  const auto paths =
    make_figure_paths (figure (), golden_root (), manual_root ());
  ASSERT_TRUE (paths) << paths.error ().toStdString ();
  EXPECT_TRUE (paths->manual.empty ());
}

TEST_F (FigureCheckTest, RefusesANameThatLeavesTheGoldenDirectory)
{
  auto definition = figure ();
  definition.name = u"../toolbar"_s;
  const auto paths =
    make_figure_paths (definition, golden_root (), manual_root ());
  ASSERT_FALSE (paths);
}

TEST_F (FigureCheckTest, RefusesAManualFileNameWithADirectory)
{
  const auto paths = make_figure_paths (
    figure (u"img/toolbar.png"_s), golden_root (), manual_root ());
  ASSERT_FALSE (paths);
  EXPECT_THAT (paths.error ().toStdString (), HasSubstr ("toolbar.png"));
}

TEST_F (FigureCheckTest, FailsWithoutAGoldenImage)
{
  const auto definition = figure ();
  const auto check =
    check_figure (solid_image (Qt::red), definition, paths_of (definition), {});
  EXPECT_EQ (check.outcome, FigureOutcome::Failed);
  EXPECT_THAT (check.message.toStdString (), HasSubstr ("golden"));
}

TEST_F (FigureCheckTest, FailsWhenTheImageDiffersFromTheGoldenImage)
{
  const auto definition = figure ();
  ASSERT_TRUE (
    zrythm::test_helpers::save_golden_image (
      golden_of_solid (Qt::red), paths_of (definition).golden,
      kFigureImageLimits));
  const auto check = check_figure (
    solid_image (Qt::blue), definition, paths_of (definition), {});
  EXPECT_EQ (check.outcome, FigureOutcome::Failed);
  EXPECT_THAT (check.message.toStdString (), HasSubstr ("differs"));
}

TEST_F (FigureCheckTest, FailsWhenTheImageHasAnotherSize)
{
  const auto definition = figure ();
  ASSERT_TRUE (
    zrythm::test_helpers::save_golden_image (
      golden_of_solid (Qt::red), paths_of (definition).golden,
      kFigureImageLimits));
  const auto check = check_figure (
    solid_image (Qt::red, QSize (8, 7)), definition, paths_of (definition), {});
  EXPECT_EQ (check.outcome, FigureOutcome::Failed);
}

TEST_F (FigureCheckTest, PassesWhenASmallDifferenceShrinksWithTheReduction)
{
  // One pixel differs by 10, which is a difference of 2 in the reduced
  // image, within the channel tolerance of 4
  const auto definition = figure ();
  ASSERT_TRUE (
    zrythm::test_helpers::save_golden_image (
      golden_of_solid (Qt::red), paths_of (definition).golden,
      kFigureImageLimits));
  QImage image = solid_image (Qt::red);
  image.setPixelColor (3, 2, QColor (245, 0, 0));

  const auto check = check_figure (image, definition, paths_of (definition), {});
  EXPECT_EQ (check.outcome, FigureOutcome::Passed);
  EXPECT_TRUE (check.message.isEmpty ());
}

TEST_F (FigureCheckTest, FailsWhenABlockDiffersWithoutATolerance)
{
  // The four pixels of a block differ by 10, so the reduced image differs
  // by 10
  const auto definition = figure ();
  ASSERT_TRUE (
    zrythm::test_helpers::save_golden_image (
      golden_of_solid (Qt::red), paths_of (definition).golden,
      kFigureImageLimits));
  QImage image = solid_image (Qt::red);
  for (const auto y : std::views::iota (0, 2))
    {
      for (const auto x : std::views::iota (0, 2))
        {
          image.setPixelColor (x, y, QColor (245, 0, 0));
        }
    }

  const auto check = check_figure (image, definition, paths_of (definition), {});
  EXPECT_EQ (check.outcome, FigureOutcome::Failed);
  EXPECT_THAT (check.message.toStdString (), HasSubstr ("differs"));
}

TEST_F (FigureCheckTest, PassesWhenTheDifferenceIsWithinTheTolerance)
{
  auto definition = figure ();
  definition.tolerance.channel = 10;
  definition.tolerance.max_differing_share = 0.5;
  QImage golden = golden_of_solid (Qt::red);
  golden.setPixelColor (1, 1, QColor (250, 0, 0));
  ASSERT_TRUE (
    zrythm::test_helpers::save_golden_image (
      golden, paths_of (definition).golden, kFigureImageLimits));
  QImage image = solid_image (Qt::red);
  image.setPixelColor (7, 5, QColor (255, 10, 0));

  const auto check = check_figure (image, definition, paths_of (definition), {});
  EXPECT_EQ (check.outcome, FigureOutcome::Passed);
  EXPECT_TRUE (check.message.isEmpty ());
}

TEST_F (FigureCheckTest, FailsWhenMorePixelsThanAllowedDiffer)
{
  auto definition = figure ();
  definition.tolerance.channel = 10;
  definition.tolerance.max_differing_share = 0.1;
  // The top row of the golden image differs: four of its twelve pixels,
  // which is a third
  QImage golden = golden_of_solid (Qt::red);
  for (const auto x : std::views::iota (0, kGoldenSize.width ()))
    {
      golden.setPixelColor (x, 0, QColor (200, 0, 0));
    }
  ASSERT_TRUE (
    zrythm::test_helpers::save_golden_image (
      golden, paths_of (definition).golden, kFigureImageLimits));
  const auto check =
    check_figure (solid_image (Qt::red), definition, paths_of (definition), {});
  EXPECT_EQ (check.outcome, FigureOutcome::Failed);
  EXPECT_THAT (check.message.toStdString (), HasSubstr ("33.33"));
}

TEST_F (FigureCheckTest, PassesWithAMatchingGoldenImage)
{
  const auto definition = figure ();
  ASSERT_TRUE (
    zrythm::test_helpers::save_golden_image (
      golden_of_solid (Qt::red), paths_of (definition).golden,
      kFigureImageLimits));
  const auto check =
    check_figure (solid_image (Qt::red), definition, paths_of (definition), {});
  EXPECT_EQ (check.outcome, FigureOutcome::Passed);
  EXPECT_TRUE (check.message.isEmpty ());
}

TEST_F (FigureCheckTest, WritesAMissingGoldenImage)
{
  const auto definition = figure ();
  const auto check = check_figure (
    solid_image (Qt::red), definition, paths_of (definition),
    FigureCheckOptions{ .update_goldens = true });
  EXPECT_EQ (check.outcome, FigureOutcome::Updated);
  EXPECT_THAT (check.message.toStdString (), HasSubstr ("golden"));
  const auto written = read_pixels (paths_of (definition).golden);
  ASSERT_FALSE (written.isNull ());
  EXPECT_EQ (written, golden_of_solid (Qt::red));
}

TEST_F (FigureCheckTest, KeepsAMatchingGoldenImageAsItIs)
{
  const auto definition = figure ();
  write_golden_with_other_bytes (definition, golden_of_solid (Qt::red));
  const auto bytes_before = bytes_of (paths_of (definition).golden);

  const auto check = check_figure (
    solid_image (Qt::red), definition, paths_of (definition),
    FigureCheckOptions{ .update_goldens = true });
  EXPECT_EQ (check.outcome, FigureOutcome::Passed);
  EXPECT_EQ (bytes_of (paths_of (definition).golden), bytes_before);
}

TEST_F (FigureCheckTest, WritesADifferentGoldenImage)
{
  const auto definition = figure ();
  write_golden_with_other_bytes (definition, golden_of_solid (Qt::red));
  const auto bytes_before = bytes_of (paths_of (definition).golden);

  const auto check = check_figure (
    solid_image (Qt::blue), definition, paths_of (definition),
    FigureCheckOptions{ .update_goldens = true });
  EXPECT_EQ (check.outcome, FigureOutcome::Updated);
  const auto written = read_pixels (paths_of (definition).golden);
  EXPECT_EQ (written, golden_of_solid (Qt::blue));
  EXPECT_NE (bytes_of (paths_of (definition).golden), bytes_before);
}

TEST_F (FigureCheckTest, PassesWithoutTheImageOfTheManual)
{
  const auto definition = figure (u"toolbar.png"_s);
  const auto paths = paths_of (definition);
  ASSERT_TRUE (
    zrythm::test_helpers::save_golden_image (
      golden_of_solid (Qt::red), paths.golden, kFigureImageLimits));

  const auto check = check_figure (solid_image (Qt::red), definition, paths, {});
  EXPECT_EQ (check.outcome, FigureOutcome::Passed);
  EXPECT_TRUE (check.message.isEmpty ());
}

TEST_F (FigureCheckTest, PassesWhenTheImageOfTheManualDiffers)
{
  const auto definition = figure (u"toolbar.png"_s);
  const auto paths = paths_of (definition);
  ASSERT_TRUE (
    zrythm::test_helpers::save_golden_image (
      golden_of_solid (Qt::red), paths.golden, kFigureImageLimits));
  ASSERT_TRUE (
    zrythm::test_helpers::save_image (solid_image (Qt::green), paths.manual));
  const auto bytes_before = bytes_of (paths.manual);

  const auto check = check_figure (solid_image (Qt::red), definition, paths, {});
  EXPECT_EQ (check.outcome, FigureOutcome::Passed);
  EXPECT_TRUE (check.message.isEmpty ());
  EXPECT_EQ (bytes_of (paths.manual), bytes_before);
}

TEST_F (FigureCheckTest, WritesAMissingImageOfTheManual)
{
  const auto definition = figure (u"toolbar.png"_s);
  const auto paths = paths_of (definition);
  ASSERT_TRUE (
    zrythm::test_helpers::save_golden_image (
      golden_of_solid (Qt::red), paths.golden, kFigureImageLimits));

  const auto check = check_figure (
    solid_image (Qt::red), definition, paths,
    FigureCheckOptions{ .update_manual = true });
  EXPECT_EQ (check.outcome, FigureOutcome::Updated);
  EXPECT_THAT (check.message.toStdString (), HasSubstr ("manual"));
  const auto written = read_pixels (paths.manual);
  ASSERT_FALSE (written.isNull ());
  // The image of the manual has the full size of the capture
  EXPECT_EQ (written, solid_image (Qt::red));
  EXPECT_EQ (paths.manual, manual_root () / "toolbar.png");
}

TEST_F (FigureCheckTest, KeepsAMatchingImageOfTheManualAsItIs)
{
  const auto definition = figure (u"toolbar.png"_s);
  const auto paths = paths_of (definition);
  ASSERT_TRUE (
    zrythm::test_helpers::save_golden_image (
      golden_of_solid (Qt::red), paths.golden, kFigureImageLimits));
  ASSERT_TRUE (
    zrythm::test_helpers::save_image (solid_image (Qt::red), paths.manual));
  const auto bytes_before = bytes_of (paths.manual);

  const auto check = check_figure (
    solid_image (Qt::red), definition, paths,
    FigureCheckOptions{ .update_manual = true });
  EXPECT_EQ (check.outcome, FigureOutcome::Passed);
  EXPECT_TRUE (check.message.isEmpty ());
  EXPECT_EQ (bytes_of (paths.manual), bytes_before);
}

TEST_F (FigureCheckTest, WritesADifferentImageOfTheManual)
{
  const auto definition = figure (u"toolbar.png"_s);
  const auto paths = paths_of (definition);
  ASSERT_TRUE (
    zrythm::test_helpers::save_golden_image (
      golden_of_solid (Qt::red), paths.golden, kFigureImageLimits));
  ASSERT_TRUE (
    zrythm::test_helpers::save_image (solid_image (Qt::green), paths.manual));
  const auto bytes_before = bytes_of (paths.manual);

  const auto check = check_figure (
    solid_image (Qt::red), definition, paths,
    FigureCheckOptions{ .update_manual = true });
  EXPECT_EQ (check.outcome, FigureOutcome::Updated);
  const auto written = read_pixels (paths.manual);
  EXPECT_EQ (written, solid_image (Qt::red));
  EXPECT_NE (bytes_of (paths.manual), bytes_before);
}

TEST_F (FigureCheckTest, WritesBothImagesAndReportsBoth)
{
  const auto definition = figure (u"toolbar.png"_s);
  const auto paths = paths_of (definition);
  const auto check = check_figure (
    solid_image (Qt::red), definition, paths,
    FigureCheckOptions{ .update_goldens = true, .update_manual = true });
  EXPECT_EQ (check.outcome, FigureOutcome::Updated);
  EXPECT_THAT (check.message.toStdString (), HasSubstr ("golden image"));
  EXPECT_THAT (check.message.toStdString (), HasSubstr ("image in the manual"));
  EXPECT_EQ (check.message.count (u'\n'), 1);
  EXPECT_EQ (read_pixels (paths.golden), golden_of_solid (Qt::red));
  EXPECT_EQ (read_pixels (paths.manual), solid_image (Qt::red));
}

TEST_F (FigureCheckTest, WritesNoImageOfTheManualWhenTheImageDiffers)
{
  const auto definition = figure (u"toolbar.png"_s);
  const auto paths = paths_of (definition);
  ASSERT_TRUE (
    zrythm::test_helpers::save_golden_image (
      golden_of_solid (Qt::red), paths.golden, kFigureImageLimits));

  const auto check = check_figure (
    solid_image (Qt::green), definition, paths,
    FigureCheckOptions{ .update_manual = true });
  EXPECT_EQ (check.outcome, FigureOutcome::Failed);
  EXPECT_THAT (
    check.message.toStdString (), HasSubstr ("differs from the golden image"));
  EXPECT_FALSE (std::filesystem::exists (paths.manual));
}

TEST_F (FigureCheckTest, WritesNoImageOfTheManualWhenTheGoldenImageIsNotWritten)
{
  const auto definition = figure (u"toolbar.png"_s);
  const auto paths = paths_of (definition);
  // A file lies where the directory of the golden image goes
  const auto blocked = paths.golden.parent_path ();
  ASSERT_TRUE (zrythm::test_helpers::make_parent_directory (blocked));
  QFile file (zrythm::test_helpers::convert_path_to_text (blocked));
  ASSERT_TRUE (file.open (QIODevice::WriteOnly));

  const auto check = check_figure (
    solid_image (Qt::red), definition, paths,
    FigureCheckOptions{ .update_goldens = true, .update_manual = true });
  EXPECT_EQ (check.outcome, FigureOutcome::Failed);
  EXPECT_THAT (check.message.toStdString (), HasSubstr ("not written"));
  EXPECT_THAT (
    check.message.toStdString (),
    testing::Not (HasSubstr ("image in the manual")));
  EXPECT_FALSE (std::filesystem::exists (paths.manual));
}

TEST_F (FigureCheckTest, FailsWhenAGoldenImageCannotBeWritten)
{
  const auto definition = figure ();
  const auto paths = paths_of (definition);
  // A file lies where the directory of the golden image goes
  const auto blocked = paths.golden.parent_path ();
  ASSERT_TRUE (zrythm::test_helpers::make_parent_directory (blocked));
  QFile file (zrythm::test_helpers::convert_path_to_text (blocked));
  ASSERT_TRUE (file.open (QIODevice::WriteOnly));

  const auto check = check_figure (
    solid_image (Qt::red), definition, paths,
    FigureCheckOptions{ .update_goldens = true });
  EXPECT_EQ (check.outcome, FigureOutcome::Failed);
  EXPECT_THAT (check.message.toStdString (), HasSubstr ("not written"));
}

TEST_F (FigureCheckTest, FailsWhenTheImageOfTheManualCannotBeWritten)
{
  const auto definition = figure (u"toolbar.png"_s);
  // A file lies where the directory of the images of the manual goes
  const auto blocked = golden_root () / "blocked";
  QFile      file (zrythm::test_helpers::convert_path_to_text (blocked));
  ASSERT_TRUE (file.open (QIODevice::WriteOnly));
  file.close ();
  const auto paths = make_figure_paths (definition, golden_root (), blocked);
  ASSERT_TRUE (paths) << paths.error ().toStdString ();
  ASSERT_TRUE (
    zrythm::test_helpers::save_golden_image (
      golden_of_solid (Qt::red), paths->golden, kFigureImageLimits));

  const auto check = check_figure (
    solid_image (Qt::red), definition, *paths,
    FigureCheckOptions{ .update_manual = true });
  EXPECT_EQ (check.outcome, FigureOutcome::Failed);
  EXPECT_THAT (check.message.toStdString (), HasSubstr ("not written"));
}

} // namespace
} // namespace zrythm::capture
