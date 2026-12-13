// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "structure/arrangement/colored_object.h"

#include <nlohmann/json.hpp>

namespace zrythm::structure::arrangement
{
void
ArrangerObjectColor::setColor (QColor color)
{
  if (!color.isValid ())
    return;

  set_stored_color (Color (color));
}

void
ArrangerObjectColor::set_stored_color (std::optional<Color> color)
{
  if (color_ == color)
    return;

  const bool use_color_changed = color_.has_value () != color.has_value ();
  color_ = color;
  Q_EMIT colorChanged (this->color ());
  if (use_color_changed)
    {
      Q_EMIT useColorChanged (color_.has_value ());
    }
}

void
to_json (nlohmann::json &j, const ArrangerObjectColor &obj)
{
  j[ArrangerObjectColor::kColorKey] = obj.color_;
}

void
from_json (const nlohmann::json &j, ArrangerObjectColor &obj)
{
  j.at (ArrangerObjectColor::kColorKey).get_to (obj.color_);
}

void
init_from (
  ArrangerObjectColor       &obj,
  const ArrangerObjectColor &other,
  utils::ObjectCloneType     clone_type)
{
  obj.color_ = other.color_;
}
}
