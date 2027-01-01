// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
#include <vector>

#include <QImage>
#include <QPoint>
#include <QString>

#include "capture/figure_definition.h"

namespace zrythm::capture
{

/**
 * @brief The image of a window that lies over the window of a figure, for
 * example a dialog.
 */
struct OverlayImage
{
  /** @brief The pixels of the window. */
  QImage image;
  /** @brief Position of the top left pixel of the image, in window
   * coordinates. */
  QPoint position;
};

/**
 * @brief Radius of the circle of a callout, in pixels of the image.
 */
inline constexpr int kCalloutRadius{ 9 };

/**
 * @brief Draws a pointer arrow with its tip at @p position.
 *
 * @param image The image. Its format must be one that QPainter can paint
 * on.
 * @param position Position of the tip of the arrow, in pixels of the
 * image.
 */
void
draw_pointer (QImage &image, const QPoint &position);

/**
 * @brief Draws the number @p number in a circle with its center at
 * @p position.
 *
 * The number is drawn with the font of the application, so a
 * QGuiApplication must exist.
 *
 * @param image The image. Its format must be one that QPainter can paint
 * on.
 * @param position Position of the center of the circle, in pixels of the
 * image.
 * @param number The number.
 */
void
draw_callout (QImage &image, const QPoint &position, int number);

/**
 * @brief Returns the image of @p figure from a rendered frame of its
 * window.
 *
 * The overlays are drawn over the frame at their positions. The result holds
 * the grab rectangle of the figure, or the whole window when the figure
 * names none, and the band of the figure below it, as opaque red, green and
 * blue bytes, enlarged by the zoom of the figure. The band has the color of
 * the top left pixel of the grab rectangle or window. The numbers of the
 * callouts and the pointer arrow are drawn when the figure names their
 * positions; a position may lie in the band.
 *
 * @param frame The rendered window, in any format. Its device pixel ratio is
 * the ratio between a pixel of the frame and a window coordinate.
 * @param overlays The windows that lie over the frame, in any format.
 * @param figure The figure.
 * @return The image, or the reason when the frame is null or no pixel of
 * the grab rectangle lies inside the window.
 */
[[nodiscard]] std::expected<QImage, QString>
make_figure_image (
  const QImage                    &frame,
  const std::vector<OverlayImage> &overlays,
  const FigureDefinition          &figure);

/**
 * @brief Returns @p image reduced by @p factor.
 *
 * Each pixel of the result is the mean of the pixels of a square of
 * @p factor by @p factor pixels of @p image, rounded to the nearest
 * value. A square at the right or the bottom edge that leaves the image
 * takes the mean of its pixels inside the image. The result has
 * ceil(width / factor) by ceil(height / factor) pixels and opaque red,
 * green and blue bytes. A null image gives a null image.
 *
 * @param image The image, in any format.
 * @param factor The reduction factor, at least 1.
 * @return The reduced image, with the pixels of @p image when the factor
 * is 1.
 */
[[nodiscard]] QImage
reduce_image (const QImage &image, int factor);

} // namespace zrythm::capture
