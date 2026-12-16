// SPDX-FileCopyrightText: © 2020, 2022, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>

#include "structure/project/editor_settings.h"
#include "utils/math_utils.h"

#include <nlohmann/json.hpp>

namespace zrythm::structure::project
{
void
EditorSettings::setX (double x)
{
  auto clamped_x = clamp_scroll_start_x (x);
  if (utils::math::floats_equal (scroll_start_x_, clamped_x))
    return;

  scroll_start_x_ = clamped_x;
  Q_EMIT xChanged (scroll_start_x_);
}

void
EditorSettings::setY (double y)
{
  auto clamped_y = clamp_scroll_start_y (y);
  if (utils::math::floats_equal (scroll_start_y_, clamped_y))
    return;
  scroll_start_y_ = clamped_y;
  Q_EMIT yChanged (scroll_start_y_);
}

void
EditorSettings::setMaxScrollY (double max_scroll_y)
{
  const auto clamped_max = std::max (max_scroll_y, 0.0);
  if (utils::math::floats_equal (max_scroll_y_, clamped_max))
    return;
  max_scroll_y_ = clamped_max;
  Q_EMIT maxScrollYChanged (max_scroll_y_);
}

void
EditorSettings::setHorizontalZoomLevel (double hzoom_level)
{
  if (utils::math::floats_equal (hzoom_level_, hzoom_level))
    return;
  hzoom_level_ = hzoom_level;
  Q_EMIT horizontalZoomLevelChanged (hzoom_level);
}

double
EditorSettings::clamp_scroll_start_x (double x)
{
  return std::max (x, 0.0);
  /*z_debug ("scrolled horizontally to {}", scroll_start_x_);*/
}

double
EditorSettings::clamp_scroll_start_y (double y)
{
  return std::clamp (y, 0.0, max_scroll_y_);
}

/**
 * Appends the given deltas to the scroll x/y values.
 */
void
EditorSettings::append_scroll (double dx, double dy, bool validate)
{
  // TODO
  // scroll_start_x_ = set_scroll_start_x (scroll_start_x_ + dx);
  // scroll_start_y_ = set_scroll_start_y (scroll_start_y_ + dy);
  /*z_debug ("scrolled to ({}, {})", scroll_start_x_,
   * scroll_start_y_);*/
}

void
to_json (nlohmann::json &j, const EditorSettings &settings)
{
  j[EditorSettings::kScrollStartXKey] = settings.scroll_start_x_;
  j[EditorSettings::kScrollStartYKey] = settings.scroll_start_y_;
  j[EditorSettings::kHZoomLevelKey] = settings.hzoom_level_;
}
void
from_json (const nlohmann::json &j, EditorSettings &settings)
{
  j.at (EditorSettings::kScrollStartXKey).get_to (settings.scroll_start_x_);
  j.at (EditorSettings::kScrollStartYKey).get_to (settings.scroll_start_y_);
  j.at (EditorSettings::kHZoomLevelKey).get_to (settings.hzoom_level_);
}
}
