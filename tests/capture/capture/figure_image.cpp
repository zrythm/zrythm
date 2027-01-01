// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <expected>
#include <ranges>
#include <vector>

#include <QBrush>
#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QPainter>
#include <QPen>
#include <QPoint>
#include <QPointF>
#include <QPolygon>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QSizeF>
#include <QString>
#include <QtCore/Qt>
#include <QtGlobal>
#include <QtMath>
#include <QtNumeric>
#include <QtTypes>

#include "capture/figure_definition.h"
#include "capture/figure_image.h"

namespace zrythm::capture
{

namespace
{

using namespace Qt::StringLiterals;

/**
 * @brief The empty space around the text in the image that holds its ink,
 * in pixels.
 */
constexpr int kInkMargin{ 2 };

/** @brief The smallest coverage, from 0 to 255, that makes a pixel a
 * part of the ink of a text. */
constexpr int kInkCoverage{ 128 };

/** @brief The outline of the pointer arrow, from its tip at the origin. */
QPolygon
make_pointer_arrow ()
{
  return QPolygon{
    QPoint{ 0,  0  },
    QPoint{ 0,  16 },
    QPoint{ 4,  12 },
    QPoint{ 7,  19 },
    QPoint{ 10, 18 },
    QPoint{ 7,  11 },
    QPoint{ 12, 11 },
  };
}

/**
 * @brief Returns the box of the pixels of at least half coverage that
 * @p font draws for @p text, relative to the point where the text starts
 * at its baseline.
 *
 * A text that starts at whole pixels has this box wherever it is drawn.
 */
QRect
find_ink_rect (const QFont &font, const QString &text)
{
  const QFontMetricsF metrics{ font };
  const QPoint origin{ kInkMargin, kInkMargin + qCeil (metrics.ascent ()) };
  QImage       image{
    QSize{
          qCeil (metrics.horizontalAdvance (text)) + 2 * kInkMargin,
          qCeil (metrics.height ()) + 2 * kInkMargin },
    QImage::Format_Alpha8
  };
  image.fill (Qt::transparent);
  {
    QPainter painter{ &image };
    painter.setFont (font);
    painter.setPen (Qt::black);
    painter.drawText (origin, text);
  }
  const uchar *   bits = image.constBits ();
  const qsizetype bytes_per_line = image.bytesPerLine ();
  QRect           rect;
  for (const auto y : std::views::iota (0, image.height ()))
    {
      for (const auto x : std::views::iota (0, image.width ()))
        {
          if (bits[y * bytes_per_line + x] >= kInkCoverage)
            {
              rect = rect.united (QRect (x, y, 1, 1));
            }
        }
    }
  return rect.translated (-origin);
}

} // namespace

void
draw_pointer (QImage &image, const QPoint &position)
{
  QPainter painter{ &image };
  painter.setRenderHint (QPainter::Antialiasing, false);
  painter.setPen (QPen{ Qt::black, 1 });
  painter.setBrush (QBrush{ Qt::white });
  painter.drawPolygon (make_pointer_arrow ().translated (position));
}

void
draw_callout (QImage &image, const QPoint &position, int number)
{
  QPainter painter{ &image };
  painter.setRenderHint (QPainter::Antialiasing, true);
  painter.setPen (QPen{ Qt::black, 1 });
  painter.setBrush (QBrush{ Qt::white });
  const QRectF circle{
    QPointF{ position }
    - QPointF{ kCalloutRadius, kCalloutRadius },
    QSizeF{ 2 * kCalloutRadius, 2 * kCalloutRadius }
  };
  painter.drawEllipse (circle);
  QFont font = painter.font ();
  font.setBold (true);
  font.setPixelSize (kCalloutRadius + 2);
  painter.setFont (font);
  const QString text = QString::number (number);
  const QRect   ink = find_ink_rect (font, text);
  assert (!ink.isEmpty ());
  // The number is placed by the box of its ink, which has its center at
  // the center of the circle. The line box of the font has more space
  // above a digit than below it.
  const QPoint pen = (QPointF{ position } - QRectF{ ink }.center ()).toPoint ();
  painter.drawText (pen, text);
}

std::expected<QImage, QString>
make_figure_image (
  const QImage                    &frame,
  const std::vector<OverlayImage> &overlays,
  const FigureDefinition          &figure)
{
  if (frame.isNull ())
    return std::unexpected (u"The frame is null."_s);
  const qreal ratio = frame.devicePixelRatio ();

  QImage canvas = frame.convertToFormat (QImage::Format_ARGB32_Premultiplied);
  canvas.setDevicePixelRatio (ratio);
  {
    QPainter painter{ &canvas };
    for (const auto &overlay : overlays)
      {
        if (overlay.image.isNull ())
          continue;
        // The painter works in window coordinates. The overlay takes the
        // ratio of the frame, so each of its pixels covers a pixel of the
        // frame at the window position of the overlay.
        QImage image =
          overlay.image.convertToFormat (QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio (ratio);
        painter.drawImage (QPointF{ overlay.position }, image);
      }
  }

  // The grab rectangle is in window coordinates
  const QRectF window_rect{
    QPointF{},
    QSizeF{
            static_cast<qreal> (frame.width ()), static_cast<qreal> (frame.height ()) }
      / ratio
  };
  const QRectF grab_rect = figure.grab ? QRectF{ *figure.grab } : window_rect;
  const QRect  pixel_rect =
    QRectF{ grab_rect.topLeft () * ratio, grab_rect.size () * ratio }
      .toAlignedRect ()
      .intersected (canvas.rect ());
  if (pixel_rect.isEmpty ())
    {
      return std::unexpected (
        u"No pixel of the grab rectangle lies inside the window."_s);
    }
  QImage result = canvas.copy (pixel_rect);
  result.setDevicePixelRatio (1.0);
  if (figure.band > 0)
    {
      QImage padded (
        QSize{ result.width (), result.height () + qRound (figure.band * ratio) },
        result.format ());
      padded.fill (result.pixelColor (0, 0));
      {
        QPainter painter{ &padded };
        painter.drawImage (0, 0, result);
      }
      result = padded;
    }
  if (figure.zoom > 1)
    {
      result = result.scaled (
        result.width () * figure.zoom, result.height () * figure.zoom,
        Qt::IgnoreAspectRatio, Qt::FastTransformation);
    }
  // The positions of a figure are in window coordinates. The image holds
  // the part of the grab rectangle that lies inside the window and the
  // band below it, so its origin is the origin of that part, in window
  // coordinates.
  const QPointF image_origin = QPointF{ pixel_rect.topLeft () } / ratio;
  const auto    image_position = [&] (const QPoint &window_position) {
    return ((QPointF{ window_position } - image_origin) * ratio * figure.zoom)
      .toPoint ();
  };
  for (const auto &callout : figure.callouts)
    {
      draw_callout (result, image_position (callout.position), callout.number);
    }
  if (figure.pointer)
    {
      draw_pointer (result, image_position (*figure.pointer));
    }
  return result.convertToFormat (QImage::Format_RGB888);
}

QImage
reduce_image (const QImage &image, int factor)
{
  assert (factor >= 1);
  const QImage source =
    image.format () == QImage::Format_RGB888
      ? image
      : image.convertToFormat (QImage::Format_RGB888);
  const int width = (source.width () + factor - 1) / factor;
  const int height = (source.height () + factor - 1) / factor;
  QImage    result (QSize{ width, height }, QImage::Format_RGB888);
  for (const auto y : std::views::iota (0, height))
    {
      const int bottom = std::min ((y + 1) * factor, source.height ());
      for (const auto x : std::views::iota (0, width))
        {
          const int right = std::min ((x + 1) * factor, source.width ());
          int       sums[3]{};
          int       count{};
          for (const auto sy : std::views::iota (y * factor, bottom))
            {
              const uchar * line = source.constScanLine (sy);
              for (const auto sx : std::views::iota (x * factor, right))
                {
                  const uchar * pixel = line + sx * 3;
                  for (const auto channel : std::views::iota (0, 3))
                    {
                      sums[channel] += pixel[channel];
                    }
                  ++count;
                }
            }
          uchar * pixel = result.scanLine (y) + x * 3;
          for (const auto channel : std::views::iota (0, 3))
            {
              pixel[channel] =
                static_cast<uchar> ((sums[channel] + count / 2) / count);
            }
        }
    }
  return result;
}

} // namespace zrythm::capture
