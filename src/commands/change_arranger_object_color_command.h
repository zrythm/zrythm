// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cassert>
#include <optional>

#include "commands/command.h"
#include "structure/arrangement/arranger_object.h"
#include "structure/arrangement/colored_object.h"
#include "utils/color.h"
#include "utils/object_registry.h"
#include "utils/uuid_reference.h"

#include <QObject>

namespace zrythm::commands
{
/**
 * @brief Sets or clears an arranger object's user-set color.
 *
 * A nullopt color resets the object to its owner's color.
 *
 * The owning object is pinned with a UUID reference so it cannot be
 * deleted while the command is on the undo stack.
 *
 * @pre The owner carries an ArrangerObjectColor.
 */
class ChangeArrangerObjectColorCommand : public Command
{

public:
  ChangeArrangerObjectColorCommand (
    structure::arrangement::ArrangerObject &owner,
    utils::IObjectRegistry                 &registry,
    std::optional<utils::Color>             color_after)
      : Command (
          color_after ? QObject::tr ("Change Object Color")
                      : QObject::tr ("Reset Object Color"),
          EngineRequirement::None),
        owner_ (owner), color_after_ (color_after),
        uuid_ref_ (owner.raw_uuid (), registry)
  {
    assert (owner.color () != nullptr);
  }

  void undo () override { apply (color_before_); }
  void redo () override
  {
    auto * color_obj = owner_.color ();
    if (color_obj == nullptr)
      {
        return;
      }

    color_before_ = color_obj->stored_color ();
    apply (color_after_);
  }

private:
  void apply (const std::optional<utils::Color> &color)
  {
    auto * color_obj = owner_.color ();
    if (color_obj == nullptr)
      {
        return;
      }

    color_obj->set_stored_color (color);
  }

  structure::arrangement::ArrangerObject &owner_;
  std::optional<utils::Color>             color_before_;
  std::optional<utils::Color>             color_after_;
  utils::UuidReference                    uuid_ref_;
};

} // namespace zrythm::commands
