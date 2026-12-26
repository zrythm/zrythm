// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "dsp/tempo_map.h"
#include "dsp/tick_types.h"
#include "structure/tracks/track_fwd.h"
#include "utils/units.h"

namespace zrythm::structure::tracks
{

/**
 * @brief A quantization boundary on the timeline.
 */
struct QuantizeBoundary
{
  /** Position of the boundary, in samples. */
  units::sample_t sample;
  /** Position of the boundary, in ticks. */
  dsp::TimelineTick tick;
};

/**
 * @brief Returns the first boundary of the grid of @p option at or after
 * @p from_position.
 *
 * ClipQuantizeOption::Immediate returns @p from_position itself. The other
 * options return the next bar, beat, or note-value division of the timeline
 * grid. Bars and beats follow the time signature events of @p tempo_map. A
 * boundary whose rounded sample position equals @p from_position counts as
 * the current position.
 *
 * @pre @p from_position is not negative.
 */
[[nodiscard]] QuantizeBoundary
get_next_quantize_boundary (
  const dsp::TempoMap &tempo_map,
  ClipQuantizeOption   option,
  units::sample_t      from_position) noexcept [[clang::nonblocking]];

}
