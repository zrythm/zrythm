// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <string>

#include "dsp/tick_types.h"
#include "utils/units.h"
#include "utils/uuid_identifiable_object.h"

#include "operations/param_types.h"

namespace zrythm::operations
{

/** The UUID of @p object in the string form of reports. */
inline std::string
id_of (const utils::UuidIdentifiableObject &object)
{
  return uuid_to_string (object.raw_uuid ());
}

/** The timeline position @p ticks. */
inline dsp::TimelineTick
at (double ticks)
{
  return dsp::TimelineTick{ units::ticks (ticks) };
}

/** The position @p ticks from the start of a clip. */
inline dsp::ContentTick
inside (double ticks)
{
  return dsp::ContentTick{ units::ticks (ticks) };
}

} // namespace zrythm::operations
