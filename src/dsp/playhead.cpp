// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>

#include "dsp/playhead.h"
#include "dsp/tick_types.h"

#include <nlohmann/json.hpp>

namespace zrythm::dsp
{
void
Playhead::set_position_ticks (TimelineTick ticks)
{
  std::lock_guard lock (position_mutex_);
  position_ticks_ = (std::max) (ticks, TimelineTick{});
  position_samples_.store (
    tempo_map_.tick_to_samples (position_ticks_), std::memory_order_release);
}

void
to_json (nlohmann::json &j, const Playhead &pos)
{
  j[Playhead::kMode] = 0;
  j[Playhead::kValue] = pos.position_ticks ().asDouble ();
}
void
from_json (const nlohmann::json &j, Playhead &pos)
{
  double ticks{};
  j.at (Playhead::kValue).get_to (ticks);
  pos.set_position_ticks (TimelineTick{ units::ticks (ticks) });
}
}
