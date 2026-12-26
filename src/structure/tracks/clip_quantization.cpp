// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <optional>

#include "structure/tracks/clip_quantization.h"
#include "utils/units.h"

#include <au/math.hh>
#include <au/quantity.hh>

namespace zrythm::structure::tracks
{

namespace
{

/**
 * @brief Grid of a quantization option at a timeline position.
 *
 * Bars and beats start at the time signature event that governs the
 * position. The note-value divisions start at tick 0.
 */
struct Grid
{
  units::precise_tick_t origin;
  units::precise_tick_t step;
  /**
   * @brief First tick of the next time signature, when the grid of bars and
   * beats ends there.
   */
  std::optional<units::precise_tick_t> bar_grid_end;
};

[[nodiscard]] Grid
get_grid (
  const dsp::TempoMap  &tempo_map,
  ClipQuantizeOption    option,
  units::precise_tick_t tick)
{
  const units::precise_tick_t ppq = dsp::TempoMap::get_ppq ();
  Grid                        grid{
    .origin = units::ticks (0.0), .step = ppq, .bar_grid_end = std::nullopt
  };

  const bool is_bar_grid = option == ClipQuantizeOption::NextBar;
  const bool is_beat_grid = option == ClipQuantizeOption::NextBeat;
  if (!is_bar_grid && !is_beat_grid)
    {
      switch (option)
        {
        case ClipQuantizeOption::NextEighthBeat:
          grid.step = ppq / 2.0;
          break;
        case ClipQuantizeOption::NextSixteenthBeat:
          grid.step = ppq / 4.0;
          break;
        case ClipQuantizeOption::NextThirtySecondBeat:
          grid.step = ppq / 8.0;
          break;
        case ClipQuantizeOption::NextQuarterBeat:
        case ClipQuantizeOption::NextBar:
        case ClipQuantizeOption::NextBeat:
        case ClipQuantizeOption::Immediate:
          break;
        }
      return grid;
    }

  const auto events = tempo_map.effective_time_signature_events ();
  // The first event sits at tick 0, so an event at or before @p tick exists.
  const auto tick_int = au::floor_as<int64_t> (units::ticks, tick);
  const auto next = std::ranges::upper_bound (
    events, tick_int, {}, &dsp::TempoMap::TimeSignatureEvent::tick);
  assert (next != events.begin ());
  const auto &signature = *std::ranges::prev (next);

  const auto numerator =
    static_cast<double> (signature.time_signature.numerator);
  const auto denominator =
    static_cast<double> (signature.time_signature.denominator);
  // A bar has as many denominator notes as the numerator says.
  const auto ticks_per_bar = ppq * (numerator * 4.0 / denominator);
  grid.origin = signature.tick;
  grid.step = is_bar_grid ? ticks_per_bar : ticks_per_bar / numerator;
  if (next != events.end ())
    {
      grid.bar_grid_end = next->tick;
    }
  return grid;
}

}

QuantizeBoundary
get_next_quantize_boundary (
  const dsp::TempoMap &tempo_map,
  ClipQuantizeOption   option,
  units::sample_t      from_position) noexcept
{
  assert (from_position >= units::samples (0));

  if (option == ClipQuantizeOption::Immediate)
    {
      return QuantizeBoundary{
        .sample = from_position,
        .tick = tempo_map.samples_to_tick (
          static_cast<units::precise_sample_t> (from_position))
      };
    }

  // A boundary half a sample before the position rounds to the position.
  const auto tick =
    tempo_map
      .samples_to_tick (
        static_cast<units::precise_sample_t> (from_position)
        - units::samples (0.5))
      .asQuantity ();

  const auto grid = get_grid (tempo_map, option, tick);
  const auto sample_at = [&] (units::precise_tick_t grid_tick) {
    return tempo_map.tick_to_samples_rounded (dsp::TimelineTick{ grid_tick });
  };

  // The first grid point at or after the position. Rounding can put that
  // point one step off, so the sample positions decide.
  const auto steps =
    std::floor (au::as_raw_number ((tick - grid.origin) / grid.step));
  auto boundary = grid.origin + grid.step * steps;
  if (sample_at (boundary) < from_position)
    {
      boundary += grid.step;
    }
  else if (
    boundary - grid.step >= grid.origin
    && sample_at (boundary - grid.step) >= from_position)
    {
      boundary -= grid.step;
    }

  // A time signature change starts a new bar and a new beat.
  if (grid.bar_grid_end.has_value () && boundary > *grid.bar_grid_end)
    {
      boundary = *grid.bar_grid_end;
    }

  return QuantizeBoundary{
    .sample = sample_at (boundary), .tick = dsp::TimelineTick{ boundary }
  };
}

}
