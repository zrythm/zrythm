// SPDX-FileCopyrightText: © 2026-2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <iterator>

#include "dsp/time_warp_map.h"

#include <au/math.hh>
#include <au/quantity.hh>

namespace zrythm::dsp
{

bool
TimeWarpMap::is_valid () const noexcept
{
  if (source_length <= units::samples (0) || output_length <= units::samples (0))
    return false;
  if (anchors.size () < 2)
    return false;

  if (
    anchors.front ().source_frame != units::samples (0)
    || anchors.front ().output_frame != units::samples (0))
    return false;
  if (
    anchors.back ().source_frame != source_length
    || anchors.back ().output_frame != output_length)
    return false;

  // Sorted ascending by source_frame, strictly increasing in output_frame.
  for (size_t i = 1; i < anchors.size (); ++i)
    {
      if (anchors[i].source_frame <= anchors[i - 1].source_frame)
        return false;
      if (anchors[i].output_frame <= anchors[i - 1].output_frame)
        return false;
    }
  return true;
}

bool
is_sample_space_identity (
  std::span<const WarpAnchor> anchors,
  units::sample_t             tolerance)
{
  return std::ranges::all_of (anchors, [tolerance] (const WarpAnchor &a) {
    return abs (a.source_frame - a.output_frame) <= tolerance;
  });
}

units::sample_t
get_output_frame_at (const TimeWarpMap &warp, units::sample_t source_frame)
{
  const auto &anchors = warp.anchors;
  if (anchors.empty ())
    return source_frame;
  if (source_frame <= anchors.front ().source_frame)
    return anchors.front ().output_frame;
  const auto upper = std::ranges::upper_bound (
    anchors, source_frame, {}, &WarpAnchor::source_frame);
  if (upper == anchors.end ())
    return anchors.back ().output_frame;
  const auto &lower = *std::ranges::prev (upper);
  const auto  source_span = static_cast<units::precise_sample_t> (
    upper->source_frame - lower.source_frame);
  const auto output_span = static_cast<units::precise_sample_t> (
    upper->output_frame - lower.output_frame);
  // The fraction of the source span that lies before @p source_frame.
  const auto fraction =
    source_span > units::samples (0.0)
      ? au::as_raw_number (
          static_cast<units::precise_sample_t> (source_frame - lower.source_frame)
          / source_span)
      : 0.0;
  return au::round_as<int64_t> (
    units::samples,
    static_cast<units::precise_sample_t> (lower.output_frame)
      + output_span * fraction);
}

units::sample_t
get_source_frame_at (const TimeWarpMap &warp, units::sample_t output_frame)
{
  const auto &anchors = warp.anchors;
  if (anchors.empty ())
    return output_frame;
  if (output_frame <= anchors.front ().output_frame)
    return anchors.front ().source_frame;
  const auto upper = std::ranges::upper_bound (
    anchors, output_frame, {}, &WarpAnchor::output_frame);
  if (upper == anchors.end ())
    return anchors.back ().source_frame;
  const auto &lower = *std::ranges::prev (upper);
  const auto  output_span = static_cast<units::precise_sample_t> (
    upper->output_frame - lower.output_frame);
  const auto source_span = static_cast<units::precise_sample_t> (
    upper->source_frame - lower.source_frame);
  // The fraction of the output span that lies before @p output_frame.
  const auto fraction =
    output_span > units::samples (0.0)
      ? au::as_raw_number (
          static_cast<units::precise_sample_t> (output_frame - lower.output_frame)
          / output_span)
      : 0.0;
  return au::round_as<int64_t> (
    units::samples,
    static_cast<units::precise_sample_t> (lower.source_frame)
      + source_span * fraction);
}

TimeWarpMap
slice_time_warp_map (
  const TimeWarpMap &warp,
  units::sample_t    first_frame,
  units::sample_t    num_frames)
{
  assert (first_frame >= units::samples (0));
  assert (num_frames > units::samples (0));
  assert (
    warp.anchors.empty () || first_frame + num_frames <= warp.source_length);

  const auto output_at_first = get_output_frame_at (warp, first_frame);
  const auto output_length =
    get_output_frame_at (warp, first_frame + num_frames) - output_at_first;
  const auto last_frame = first_frame + num_frames;

  TimeWarpMap slice;
  slice.anchors.push_back (
    { .source_frame = units::samples (0), .output_frame = units::samples (0) });
  for (const auto &anchor : warp.anchors)
    {
      if (
        anchor.source_frame <= first_frame || anchor.source_frame >= last_frame)
        continue;
      const auto output_frame = anchor.output_frame - output_at_first;
      if (
        output_frame >= output_length
        || output_frame <= slice.anchors.back ().output_frame)
        continue;
      slice.anchors.push_back (
        { .source_frame = anchor.source_frame - first_frame,
          .output_frame = output_frame });
    }
  slice.anchors.push_back (
    { .source_frame = num_frames, .output_frame = output_length });
  slice.source_length = num_frames;
  slice.output_length = output_length;
  return slice;
}

} // namespace zrythm::dsp
