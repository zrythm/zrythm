// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <optional>

#include "commands/command.h"
#include "dsp/timebase.h"
#include "utils/object_registry.h"
#include "utils/uuid_identifiable_object.h"
#include "utils/uuid_reference.h"

#include <QObject>

namespace zrythm::commands
{

/**
 * @brief Undoable command that sets or clears a TimebaseProvider's override.
 *
 * Works at any level of the provider chain (track, lane, clip). Pass a
 * concrete Timebase to set an override, or std::nullopt to clear it (inherit
 * from the parent provider).
 *
 * The owning UUID-identifiable object is pinned with a UUID reference so its
 * TimebaseProvider stays alive while the command is on the undo stack.
 */
class ChangeTimebaseOverrideCommand : public Command
{
public:
  ChangeTimebaseOverrideCommand (
    utils::UuidIdentifiableObject &owner,
    dsp::TimebaseProvider         &provider,
    utils::IObjectRegistry        &registry,
    std::optional<dsp::Timebase>   timebase)
      : Command (QObject::tr ("Change Timebase"), EngineRequirement::None),
        provider_ (provider), new_override_ (timebase),
        uuid_ref_ (owner.raw_uuid (), registry)
  {
  }

  void undo () override
  {
    if (old_override_.has_value ())
      provider_.setOverride (*old_override_);
    else
      provider_.clearOverride ();
  }

  void redo () override
  {
    old_override_ = provider_.overrideValue ();
    if (new_override_.has_value ())
      provider_.setOverride (*new_override_);
    else
      provider_.clearOverride ();
  }

private:
  dsp::TimebaseProvider       &provider_;
  std::optional<dsp::Timebase> old_override_;
  std::optional<dsp::Timebase> new_override_;
  utils::UuidReference         uuid_ref_;
};

} // namespace zrythm::commands
