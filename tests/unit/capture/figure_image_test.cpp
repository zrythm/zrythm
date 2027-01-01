// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <ranges>

#include "frontends/gui/backend/bundled_fonts.h"

#include <QColor>
#include <QImage>
#include <QLineF>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QSize>
#include <QString>
#include <QtCore/Qt>
#include <QtGlobal>
#include <QtTypes>

#include "helpers/scoped_qguiapplication.h"

#include "capture/figure_definition.h"
#include "capture/figure_image.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace zrythm::capture
{

namespace
{

using namespace Qt::StringLiterals;

/** @brief A frame of @p size whose pixels are all @p color. */
QImage
solid_frame (const QSize &size, QColor color, qreal ratio = 1.0)
{
  QImage frame (size, QImage::Format_RGB32);
  frame.fill (color);
  frame.setDevicePixelRatio (ratio);
  return frame;
}

/** @brief Returns whether @p image holds only pixels of @p color. */
bool
is_solid (const QImage &image, const QColor &color)
{
  for (const auto y : std::views::iota (0, image.height ()))
    {
      for (const auto x : std::views::iota (0, image.width ()))
        {
          if (image.pixelColor (x, y) != color)
            return false;
        }
    }
  return true;
}

/** @brief Returns an RGB image of @p size whose pixels are the grays of
 * @p values, row by row from the top left. */
QImage
gray_image (const QSize &size, std::initializer_list<int> values)
{
  QImage      image (size, QImage::Format_RGB888);
  const int * value = values.begin ();
  for (const auto y : std::views::iota (0, size.height ()))
    {
      for (const auto x : std::views::iota (0, size.width ()))
        {
          image.setPixelColor (x, y, QColor (*value, *value, *value));
          ++value;
        }
    }
  return image;
}

/** @brief Returns the gray of the pixel of @p image at @p x, @p y. */
int
gray_at (const QImage &image, int x, int y)
{
  return image.pixelColor (x, y).red ();
}

/** @brief A figure with no grab rectangle and no pointer. */
FigureDefinition
plain_figure ()
{
  FigureDefinition figure;
  figure.name = u"plain"_s;
  return figure;
}

/**
 * @brief Returns the center of the dark pixels inside the circle of the
 * callout whose center is @p center in @p image, in pixels.
 *
 * The result is empty when the circle holds no dark pixel.
 */
std::optional<QPointF>
ink_center_of_callout (const QImage &image, const QPoint &center)
{
  // The ring of the circle is dark too, so only pixels whose center lies
  // two pixels inside the radius are read.
  constexpr int scan_radius = kCalloutRadius - 2;
  int           left = image.width (), right = -1;
  int           top = image.height (), bottom = -1;
  for (
    const auto y :
    std::views::iota (center.y () - scan_radius, center.y () + scan_radius + 1))
    {
      for (
        const auto x : std::views::iota (
          center.x () - scan_radius, center.x () + scan_radius + 1))
        {
          const QPointF offset{ x + 0.5 - center.x (), y + 0.5 - center.y () };
          if (QLineF{ QPointF{}, offset }.length () > scan_radius)
            continue;
          if (image.pixelColor (x, y).lightness () < 128)
            {
              left = std::min (left, x);
              right = std::max (right, x);
              top = std::min (top, y);
              bottom = std::max (bottom, y);
            }
        }
    }
  if (left > right)
    return std::nullopt;
  // A pixel covers the interval from its index to the next one
  return QPointF{ (left + right + 1) / 2.0, (top + bottom + 1) / 2.0 };
}

} // namespace

TEST (MakeFigureImage, ReturnsTheWholeWindowAsRGBBytes)
{
  const auto image = make_figure_image (
    solid_frame (QSize (20, 10), Qt::red), {}, plain_figure ());
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->size (), QSize (20, 10));
  EXPECT_EQ (image->format (), QImage::Format_RGB888);
  EXPECT_EQ (image->devicePixelRatio (), 1.0);
  EXPECT_TRUE (is_solid (*image, Qt::red));
}

TEST (MakeFigureImage, RefusesANullFrame)
{
  const auto image = make_figure_image (QImage{}, {}, plain_figure ());
  ASSERT_FALSE (image);
  EXPECT_THAT (image.error ().toStdString (), testing::HasSubstr ("null"));
}

TEST (MakeFigureImage, CropsToTheGrabRectangle)
{
  QImage frame (QSize (20, 10), QImage::Format_RGB32);
  frame.fill (Qt::red);
  frame.setPixelColor (2, 3, Qt::green);
  frame.setPixelColor (5, 7, Qt::blue);
  auto figure = plain_figure ();
  figure.grab = QRect (2, 3, 4, 5);

  const auto image = make_figure_image (frame, {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->size (), QSize (4, 5));
  EXPECT_EQ (image->pixelColor (0, 0), QColor (Qt::green));
  EXPECT_EQ (image->pixelColor (3, 4), QColor (Qt::blue));
  EXPECT_EQ (image->pixelColor (3, 0), QColor (Qt::red));
}

TEST (MakeFigureImage, RefusesAGrabRectangleOutsideTheWindow)
{
  auto figure = plain_figure ();
  figure.grab = QRect (30, 0, 5, 5);
  const auto image =
    make_figure_image (solid_frame (QSize (20, 10), Qt::red), {}, figure);
  ASSERT_FALSE (image);
  EXPECT_THAT (image.error ().toStdString (), testing::HasSubstr ("grab"));
}

TEST (MakeFigureImage, KeepsThePartOfTheGrabRectangleInsideTheWindow)
{
  auto figure = plain_figure ();
  figure.grab = QRect (18, 8, 5, 5);
  const auto image =
    make_figure_image (solid_frame (QSize (20, 10), Qt::red), {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->size (), QSize (2, 2));
}

TEST (MakeFigureImage, DrawsAnOverlayAtItsWindowPosition)
{
  QImage overlay (QSize (2, 2), QImage::Format_ARGB32_Premultiplied);
  overlay.fill (Qt::blue);
  const auto image = make_figure_image (
    solid_frame (QSize (20, 10), Qt::red),
    {
      OverlayImage{ .image = overlay, .position = QPoint (5, 5) }
  },
    plain_figure ());
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->pixelColor (5, 5), QColor (Qt::blue));
  EXPECT_EQ (image->pixelColor (6, 6), QColor (Qt::blue));
  EXPECT_EQ (image->pixelColor (4, 5), QColor (Qt::red));
  EXPECT_EQ (image->pixelColor (7, 6), QColor (Qt::red));
}

TEST (MakeFigureImage, DrawsAnOverlayOverAnOverlayBeforeIt)
{
  QImage first (QSize (4, 4), QImage::Format_ARGB32_Premultiplied);
  first.fill (Qt::blue);
  QImage second (QSize (2, 2), QImage::Format_ARGB32_Premultiplied);
  second.fill (Qt::green);
  const auto image = make_figure_image (
    solid_frame (QSize (20, 10), Qt::red),
    {
      OverlayImage{ .image = first,  .position = QPoint (5, 5) },
      OverlayImage{ .image = second, .position = QPoint (6, 6) }
  },
    plain_figure ());
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->pixelColor (5, 5), QColor (Qt::blue));
  EXPECT_EQ (image->pixelColor (6, 6), QColor (Qt::green));
  EXPECT_EQ (image->pixelColor (8, 8), QColor (Qt::blue));
}

TEST (MakeFigureImage, DrawsThePointerArrowAtItsPosition)
{
  auto figure = plain_figure ();
  figure.pointer = QPoint (10, 10);
  const auto image =
    make_figure_image (solid_frame (QSize (40, 40), Qt::red), {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  // The arrow is 12 pixels wide and 20 pixels high, so the pixels outside
  // its box keep the color of the frame
  EXPECT_EQ (image->pixelColor (9, 10), QColor (Qt::red));
  EXPECT_EQ (image->pixelColor (23, 10), QColor (Qt::red));
  EXPECT_EQ (image->pixelColor (10, 30), QColor (Qt::red));
  // The tip is outlined, and the body is white
  EXPECT_NE (image->pixelColor (10, 10), QColor (Qt::red));
  EXPECT_EQ (image->pixelColor (11, 15), QColor (Qt::white));
}

TEST (MakeFigureImage, ScalesTheGrabRectangleWithTheDevicePixelRatio)
{
  QImage frame (QSize (40, 20), QImage::Format_RGB32);
  frame.fill (Qt::red);
  frame.setPixelColor (4, 6, Qt::green);
  frame.setPixelColor (11, 15, Qt::blue);
  frame.setDevicePixelRatio (2.0);
  auto figure = plain_figure ();
  figure.grab = QRect (2, 3, 4, 5);

  const auto image = make_figure_image (frame, {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->size (), QSize (8, 10));
  EXPECT_EQ (image->pixelColor (0, 0), QColor (Qt::green));
  EXPECT_EQ (image->pixelColor (7, 9), QColor (Qt::blue));
}

TEST (MakeFigureImage, ScalesAnOverlayWithTheDevicePixelRatio)
{
  QImage overlay (QSize (4, 4), QImage::Format_ARGB32_Premultiplied);
  overlay.fill (Qt::blue);
  const auto image = make_figure_image (
    solid_frame (QSize (40, 20), Qt::red, 2.0),
    {
      OverlayImage{ .image = overlay, .position = QPoint (5, 5) }
  },
    plain_figure ());
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->pixelColor (10, 10), QColor (Qt::blue));
  EXPECT_EQ (image->pixelColor (13, 13), QColor (Qt::blue));
  EXPECT_EQ (image->pixelColor (9, 10), QColor (Qt::red));
  EXPECT_EQ (image->pixelColor (14, 13), QColor (Qt::red));
}

TEST (MakeFigureImage, DrawsThePointerRelativeToTheGrabRectangle)
{
  auto figure = plain_figure ();
  figure.grab = QRect (5, 5, 20, 20);
  figure.pointer = QPoint (15, 15);
  const auto image =
    make_figure_image (solid_frame (QSize (40, 40), Qt::red), {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->pixelColor (9, 9), QColor (Qt::red));
  EXPECT_NE (image->pixelColor (10, 10), QColor (Qt::red));
  EXPECT_EQ (image->pixelColor (11, 15), QColor (Qt::white));
}

TEST (MakeFigureImage, DrawsThePointerRelativeToTheKeptPartOfAGrabRectangle)
{
  // The grab rectangle starts above and left of the window, so the image
  // holds the part of it that starts at the origin of the window
  auto figure = plain_figure ();
  figure.grab = QRect (-5, -5, 20, 20);
  figure.pointer = QPoint (5, 5);
  const auto image =
    make_figure_image (solid_frame (QSize (40, 40), Qt::red), {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->size (), QSize (15, 15));
  // The tip is at [5, 5] of the image
  EXPECT_EQ (image->pixelColor (4, 4), QColor (Qt::red));
  EXPECT_NE (image->pixelColor (5, 5), QColor (Qt::red));
  EXPECT_EQ (image->pixelColor (6, 10), QColor (Qt::white));
}

TEST (MakeFigureImage, EnlargesTheGrabRectangleByTheZoom)
{
  QImage frame (QSize (20, 10), QImage::Format_RGB32);
  frame.fill (Qt::red);
  frame.setPixelColor (2, 3, Qt::green);
  auto figure = plain_figure ();
  figure.grab = QRect (2, 3, 4, 5);
  figure.zoom = 3;

  const auto image = make_figure_image (frame, {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->size (), QSize (12, 15));
  // Every pixel of the frame is a block of 3 x 3 pixels
  EXPECT_EQ (image->pixelColor (0, 0), QColor (Qt::green));
  EXPECT_EQ (image->pixelColor (2, 2), QColor (Qt::green));
  EXPECT_EQ (image->pixelColor (3, 0), QColor (Qt::red));
  EXPECT_EQ (image->pixelColor (11, 14), QColor (Qt::red));
}

TEST (MakeFigureImage, AppendsABandInTheColorOfTheTopLeftPixel)
{
  QImage frame (QSize (4, 2), QImage::Format_RGB32);
  frame.fill (Qt::red);
  frame.setPixelColor (0, 0, Qt::green);
  auto figure = plain_figure ();
  figure.band = 3;

  const auto image = make_figure_image (frame, {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->size (), QSize (4, 5));
  EXPECT_EQ (image->pixelColor (0, 0), QColor (Qt::green));
  EXPECT_EQ (image->pixelColor (1, 0), QColor (Qt::red));
  EXPECT_TRUE (is_solid (image->copy (0, 2, 4, 3), QColor (Qt::green)));
}

TEST (MakeFigureImage, FillsTheBandWithTheTopLeftPixelOfTheGrab)
{
  QImage frame (QSize (4, 2), QImage::Format_RGB32);
  frame.fill (Qt::red);
  frame.setPixelColor (1, 1, Qt::green);
  auto figure = plain_figure ();
  figure.grab = QRect (1, 1, 3, 1);
  figure.band = 2;

  const auto image = make_figure_image (frame, {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->size (), QSize (3, 3));
  EXPECT_EQ (image->pixelColor (0, 0), QColor (Qt::green));
  EXPECT_EQ (image->pixelColor (1, 0), QColor (Qt::red));
  EXPECT_TRUE (is_solid (image->copy (0, 1, 3, 2), QColor (Qt::green)));
}

TEST (MakeFigureImage, ScalesTheBandWithTheDevicePixelRatio)
{
  QImage frame (QSize (40, 20), QImage::Format_RGB32);
  frame.fill (Qt::red);
  frame.setPixelColor (4, 4, Qt::green);
  frame.setDevicePixelRatio (2.0);
  auto figure = plain_figure ();
  figure.grab = QRect (2, 2, 4, 2);
  figure.band = 3;

  const auto image = make_figure_image (frame, {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->size (), QSize (8, 10));
  EXPECT_EQ (image->pixelColor (0, 0), QColor (Qt::green));
  EXPECT_EQ (image->pixelColor (3, 3), QColor (Qt::red));
  EXPECT_TRUE (is_solid (image->copy (0, 4, 8, 6), QColor (Qt::green)));
}

TEST (MakeFigureImage, EnlargesTheBandByTheZoom)
{
  QImage frame (QSize (4, 2), QImage::Format_RGB32);
  frame.fill (Qt::red);
  frame.setPixelColor (0, 0, Qt::green);
  auto figure = plain_figure ();
  figure.zoom = 2;
  figure.band = 2;

  const auto image = make_figure_image (frame, {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->size (), QSize (8, 8));
  EXPECT_EQ (image->pixelColor (0, 0), QColor (Qt::green));
  EXPECT_EQ (image->pixelColor (2, 0), QColor (Qt::red));
  EXPECT_TRUE (is_solid (image->copy (0, 4, 8, 4), QColor (Qt::green)));
}

TEST (MakeFigureImage, DrawsThePointerInTheBand)
{
  auto figure = plain_figure ();
  figure.band = 20;
  figure.pointer = QPoint (10, 25);
  const auto image =
    make_figure_image (solid_frame (QSize (40, 20), Qt::red), {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->size (), QSize (40, 40));
  EXPECT_EQ (image->pixelColor (9, 25), QColor (Qt::red));
  EXPECT_NE (image->pixelColor (10, 25), QColor (Qt::red));
  EXPECT_EQ (image->pixelColor (11, 30), QColor (Qt::white));
}

TEST (MakeFigureImage, DrawsThePointerAtItsZoomedPosition)
{
  auto figure = plain_figure ();
  figure.zoom = 2;
  figure.pointer = QPoint (10, 10);
  const auto image =
    make_figure_image (solid_frame (QSize (40, 40), Qt::red), {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->size (), QSize (80, 80));
  // The tip is at [20, 20], and the arrow keeps its size
  EXPECT_EQ (image->pixelColor (19, 20), QColor (Qt::red));
  EXPECT_NE (image->pixelColor (20, 20), QColor (Qt::red));
  EXPECT_EQ (image->pixelColor (21, 25), QColor (Qt::white));
}

/** @brief A test of the callouts, which are drawn with the font of the
 * application. */
class CalloutImageTest : public ::testing::Test
{
protected:
  CalloutImageTest ()
  {
    // Sets up the bundled fonts for the callouts
    zrythm::frontends::gui::set_up_bundled_fonts ();
  }

  test_helpers::ScopedQGuiApplication app_;
};

TEST_F (CalloutImageTest, DrawsTheCalloutsAtTheirPositions)
{
  auto figure = plain_figure ();
  figure.callouts = {
    Callout{ .number = 1, .position = QPoint (20, 20) },
    Callout{ .number = 2, .position = QPoint (60, 20) },
  };
  const auto image =
    make_figure_image (solid_frame (QSize (80, 40), Qt::red), {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  // The circle of a callout has a radius of 9 pixels, so the pixels
  // outside it keep the color of the frame
  EXPECT_EQ (image->pixelColor (20, 9), QColor (Qt::red));
  EXPECT_EQ (image->pixelColor (9, 20), QColor (Qt::red));
  EXPECT_EQ (image->pixelColor (40, 20), QColor (Qt::red));
  // The circle is white, and the number is drawn in it
  EXPECT_EQ (image->pixelColor (14, 20), QColor (Qt::white));
  EXPECT_EQ (image->pixelColor (20, 26), QColor (Qt::white));
  EXPECT_EQ (image->pixelColor (54, 20), QColor (Qt::white));
  EXPECT_EQ (image->pixelColor (60, 26), QColor (Qt::white));
  // The two callouts show different numbers
  EXPECT_NE (
    image->copy (QRect (11, 11, 18, 18)), image->copy (QRect (51, 11, 18, 18)));
}

TEST_F (CalloutImageTest, DrawsACalloutAtItsZoomedPosition)
{
  auto figure = plain_figure ();
  figure.zoom = 2;
  figure.callouts = {
    Callout{ .number = 1, .position = QPoint (10, 10) }
  };
  const auto image =
    make_figure_image (solid_frame (QSize (40, 40), Qt::red), {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  // The center is at [20, 20], and the circle keeps its size
  EXPECT_EQ (image->pixelColor (20, 9), QColor (Qt::red));
  EXPECT_EQ (image->pixelColor (14, 20), QColor (Qt::white));
  EXPECT_EQ (image->pixelColor (20, 26), QColor (Qt::white));
}

TEST_F (CalloutImageTest, DrawsACalloutInTheBand)
{
  QImage frame (QSize (100, 60), QImage::Format_RGB32);
  frame.fill (Qt::red);
  frame.setPixelColor (5, 5, Qt::green);
  auto figure = plain_figure ();
  figure.grab = QRect (5, 5, 80, 40);
  figure.band = 30;
  figure.callouts = {
    Callout{ .number = 1, .position = QPoint (25, 55) }
  };

  const auto image = make_figure_image (frame, {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  EXPECT_EQ (image->size (), QSize (80, 70));
  // The band starts below the grab rectangle, and the callout has its
  // center at [20, 50] of the image
  EXPECT_EQ (image->pixelColor (20, 39), QColor (Qt::red));
  EXPECT_EQ (image->pixelColor (60, 40), QColor (Qt::green));
  EXPECT_EQ (image->pixelColor (14, 50), QColor (Qt::white));
  EXPECT_EQ (image->pixelColor (20, 56), QColor (Qt::white));
}

TEST (DrawPointer, DrawsAnArrowWithItsTipAtThePosition)
{
  QImage image (QSize (40, 40), QImage::Format_RGB888);
  image.fill (Qt::red);
  draw_pointer (image, QPoint (20, 10));
  EXPECT_EQ (image.pixelColor (19, 10), QColor (Qt::red));
  EXPECT_NE (image.pixelColor (20, 10), QColor (Qt::red));
  EXPECT_EQ (image.pixelColor (21, 15), QColor (Qt::white));
}

TEST (ReduceImage, TakesTheMeanOfEachBlock)
{
  // Four blocks of 2 x 2 pixels with the means 10, 30, 50 and 70
  const QImage image = gray_image (
    QSize (4, 4),
    { 8, 12, 28, 32, 8, 12, 28, 32, 48, 52, 68, 72, 48, 52, 68, 72 });
  const QImage reduced = reduce_image (image, 2);
  EXPECT_EQ (reduced.size (), QSize (2, 2));
  EXPECT_EQ (reduced.format (), QImage::Format_RGB888);
  EXPECT_EQ (gray_at (reduced, 0, 0), 10);
  EXPECT_EQ (gray_at (reduced, 1, 0), 30);
  EXPECT_EQ (gray_at (reduced, 0, 1), 50);
  EXPECT_EQ (gray_at (reduced, 1, 1), 70);
}

TEST (ReduceImage, TakesTheMeanOfEachColorChannel)
{
  QImage image (QSize (2, 2), QImage::Format_RGB888);
  image.setPixelColor (0, 0, QColor (10, 20, 30));
  image.setPixelColor (1, 0, QColor (14, 40, 60));
  image.setPixelColor (0, 1, QColor (18, 60, 90));
  image.setPixelColor (1, 1, QColor (22, 80, 120));
  const QImage reduced = reduce_image (image, 2);
  EXPECT_EQ (reduced.size (), QSize (1, 1));
  EXPECT_EQ (reduced.pixelColor (0, 0), QColor (16, 50, 75));
}

TEST (ReduceImage, RoundsTheMeanToTheNearestValue)
{
  // The means of the four blocks are 10.25, 10.5, 10.75 and 11.25
  const QImage image = gray_image (
    QSize (8, 2),
    { 10, 10, 10, 10, 10, 11, 11, 11, 10, 11, 11, 11, 11, 11, 11, 12 });
  const QImage reduced = reduce_image (image, 2);
  EXPECT_EQ (reduced.size (), QSize (4, 1));
  EXPECT_EQ (gray_at (reduced, 0, 0), 10);
  EXPECT_EQ (gray_at (reduced, 1, 0), 11);
  EXPECT_EQ (gray_at (reduced, 2, 0), 11);
  EXPECT_EQ (gray_at (reduced, 3, 0), 11);
}

TEST (ReduceImage, TakesTheMeanOfThePixelsOfAPartialBlock)
{
  // The last column and the last row give blocks of 2, 2 and 1 pixels,
  // with the means 10, 20, 30 and 41
  const QImage image =
    gray_image (QSize (3, 3), { 8, 12, 19, 8, 12, 20, 31, 29, 41 });
  const QImage reduced = reduce_image (image, 2);
  EXPECT_EQ (reduced.size (), QSize (2, 2));
  EXPECT_EQ (gray_at (reduced, 0, 0), 10);
  EXPECT_EQ (gray_at (reduced, 1, 0), 20);
  EXPECT_EQ (gray_at (reduced, 0, 1), 30);
  EXPECT_EQ (gray_at (reduced, 1, 1), 41);
}

TEST (ReduceImage, ReducesAnImageOfOddSize)
{
  // 5 x 3 pixels give 3 x 2 pixels; the blocks at the right and the
  // bottom edges hold one pixel
  QImage image (QSize (5, 3), QImage::Format_RGB888);
  image.fill (QColor (100, 150, 200));
  const QImage reduced = reduce_image (image, 2);
  EXPECT_EQ (reduced.size (), QSize (3, 2));
  EXPECT_TRUE (is_solid (reduced, QColor (100, 150, 200)));
}

TEST (ReduceImage, TakesTheMeanWithALargerFactor)
{
  // Four blocks of 3 x 3 pixels around the means 10, 20, 30 and 40
  const QImage image = gray_image (
    QSize (6, 6),
    { 8,  10, 12, 18, 20, 22, 8,  10, 12, 18, 20, 22, 8,  10, 12, 18, 20, 22,
      28, 30, 32, 38, 40, 42, 28, 30, 32, 38, 40, 42, 28, 30, 32, 38, 40, 42 });
  const QImage reduced = reduce_image (image, 3);
  EXPECT_EQ (reduced.size (), QSize (2, 2));
  EXPECT_EQ (gray_at (reduced, 0, 0), 10);
  EXPECT_EQ (gray_at (reduced, 1, 0), 20);
  EXPECT_EQ (gray_at (reduced, 0, 1), 30);
  EXPECT_EQ (gray_at (reduced, 1, 1), 40);
}

TEST (ReduceImage, KeepsThePixelsWithAFactorOfOne)
{
  const QImage image = gray_image (QSize (3, 2), { 1, 2, 3, 4, 5, 6 });
  EXPECT_EQ (reduce_image (image, 1), image);
}

TEST (ReduceImage, ReturnsANullImageForANullImage)
{
  EXPECT_TRUE (reduce_image (QImage{}, 2).isNull ());
}

TEST (ReduceImage, ConvertsAnImageOfAnotherFormat)
{
  QImage image (QSize (2, 2), QImage::Format_ARGB32);
  image.fill (QColor (10, 20, 30));
  const QImage reduced = reduce_image (image, 2);
  EXPECT_EQ (reduced.format (), QImage::Format_RGB888);
  EXPECT_EQ (reduced.pixelColor (0, 0), QColor (10, 20, 30));
}

TEST_F (CalloutImageTest, DrawsANumberInACircleWithItsCenterAtThePosition)
{
  QImage image (QSize (40, 40), QImage::Format_RGB888);
  image.fill (Qt::red);
  draw_callout (image, QPoint (20, 20), 7);
  EXPECT_EQ (image.pixelColor (20, 9), QColor (Qt::red));
  EXPECT_NE (image.pixelColor (20, 11), QColor (Qt::red));
  EXPECT_EQ (image.pixelColor (14, 20), QColor (Qt::white));
  EXPECT_EQ (image.pixelColor (20, 26), QColor (Qt::white));
}

TEST_F (CalloutImageTest, CentersTheInkOfTheNumberInTheCircle)
{
  for (const auto number : std::views::iota (1, 10))
    {
      SCOPED_TRACE (::testing::Message () << "number " << number);
      QImage image (QSize (40, 40), QImage::Format_RGB888);
      image.fill (Qt::red);
      const QPoint center (20, 20);
      draw_callout (image, center, number);
      const auto ink_center = ink_center_of_callout (image, center);
      ASSERT_TRUE (ink_center.has_value ());
      EXPECT_NEAR (ink_center->x (), center.x (), 0.5);
      EXPECT_NEAR (ink_center->y (), center.y (), 0.5);
    }
}

TEST_F (CalloutImageTest, CentersTheInkOfTheCalloutsOfAFigure)
{
  // The numbers 1 to 9 in a row. With the zoom of 2, the circle of the
  // number n has its center at [20 + 40 * (n - 1), 20].
  auto figure = plain_figure ();
  figure.zoom = 2;
  for (const auto number : std::views::iota (1, 10))
    {
      figure.callouts.push_back (
        Callout{
          .number = number, .position = QPoint (10 + 20 * (number - 1), 10) });
    }
  const auto image =
    make_figure_image (solid_frame (QSize (200, 40), Qt::red), {}, figure);
  ASSERT_TRUE (image) << image.error ().toStdString ();
  for (const auto number : std::views::iota (1, 10))
    {
      SCOPED_TRACE (::testing::Message () << "number " << number);
      const QPoint center (20 + 40 * (number - 1), 20);
      const auto   ink_center = ink_center_of_callout (*image, center);
      ASSERT_TRUE (ink_center.has_value ());
      EXPECT_NEAR (ink_center->x (), center.x (), 0.5);
      EXPECT_NEAR (ink_center->y (), center.y (), 0.5);
    }
}

} // namespace zrythm::capture
