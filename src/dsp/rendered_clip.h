// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "dsp/midi_event.h"
#include "dsp/tick_types.h"
#include "utils/units.h"

#include <au/math.hh>
#include <au/quantity.hh>
#include <juce_audio_basics/juce_audio_basics.h>

namespace zrythm::dsp
{

/**
 * @brief MIDI events of a clip as its passes play them.
 *
 * The clip plays a first pass from the clip start to the loop end, then
 * repeats its loop pass. A clip rendered as one pass has no loop pass and
 * plays its first pass only. Events are stored in ticks. Their sample
 * positions follow the tempo map of the processing cycle.
 */
struct RenderedMidiClip
{
  /** One pass of the clip. */
  struct Pass
  {
    /** Start and end of the pass, in ticks from the clip start. */
    TimelineTick start;
    TimelineTick end;
    /** Events of the pass, in ticks from @ref start. Sorted by time, with
     * note-offs before note-ons at the same time. */
    std::span<const TickBasedMidiEvent> events;
  };

  /** Events of the first pass, in ticks from the clip start. */
  std::vector<TickBasedMidiEvent> intro_events;
  /** Events of the loop pass, in ticks from the loop start. A note-off of a
   * note held over the end of a pass has time 0, so it sounds when the next
   * pass begins. */
  std::vector<TickBasedMidiEvent> loop_events;
  /** Length of the first pass, in ticks. */
  TimelineTick intro_length;
  /** Length of the loop pass, in ticks. */
  TimelineTick loop_length;

  /**
   * @brief Returns the pass that plays at @p clip_offset ticks after the
   * clip start. Positions before the clip start lie in a loop pass that
   * ends at the clip start at the latest.
   *
   * @return std::nullopt when the loop pass is empty and @p clip_offset
   * lies outside the first pass.
   */
  [[nodiscard]] std::optional<Pass>
  pass_at (TimelineTick clip_offset) const noexcept;
};

/**
 * @brief Audio of a clip as its passes play them, in two channels at the
 * sample rate of the project.
 *
 * Buffer index 0 is the clip start. The first @ref intro_length samples hold
 * the first pass, which plays from the clip start to the loop end. The next
 * @ref loop_length samples hold the loop pass, which plays from the loop
 * start to the loop end and repeats after the first pass. The clip gain is
 * applied. Fades are applied when the clip is read.
 *
 * A clip rendered as one pass holds its whole span in the first pass and
 * has an empty loop pass, so nothing repeats.
 */
struct RenderedAudioClip
{
  /** One pass of the clip. */
  struct Pass
  {
    /** Start and end of the pass, in samples from the clip start. */
    units::sample_t start;
    units::sample_t end;
    /** Index in @ref samples of the sample that plays at @ref start. */
    units::sample_t source_start;
  };

  juce::AudioSampleBuffer samples;
  /** Length of the first pass, in samples. */
  units::sample_t intro_length{};
  /** Length of the loop pass, in samples. Zero when nothing repeats, at
   * least one sample otherwise. */
  units::sample_t loop_length{};

  /** Returns whether the loop pass repeats after the first pass. */
  [[nodiscard]] bool repeats () const noexcept
  {
    return loop_length > units::samples (0);
  }

  /**
   * @brief Returns the pass that plays at @p clip_offset samples after the
   * clip start. Positions before the clip start lie in a loop pass.
   *
   * @return std::nullopt when the loop pass is empty and @p clip_offset
   * lies outside the first pass.
   */
  [[nodiscard]] std::optional<Pass>
  pass_at (units::sample_t clip_offset) const noexcept;
};

inline std::optional<RenderedMidiClip::Pass>
RenderedMidiClip::pass_at (TimelineTick clip_offset) const noexcept
{
  if (clip_offset >= TimelineTick{} && clip_offset < intro_length)
    return Pass{
      .start = TimelineTick{}, .end = intro_length, .events = intro_events
    };

  if (loop_length <= TimelineTick{})
    return std::nullopt;

  // The division gives the wrong pass when its result lies near a whole
  // number. The checks move the index so that the position lies in its pass.
  auto index = std::floor ((clip_offset - intro_length) / loop_length);
  if (intro_length + loop_length * index > clip_offset)
    index -= 1.0;
  if (intro_length + loop_length * (index + 1.0) <= clip_offset)
    index += 1.0;
  const auto start = intro_length + loop_length * index;
  const auto end =
    start < TimelineTick{}
      ? std::min (start + loop_length, TimelineTick{})
      : start + loop_length;
  return Pass{ .start = start, .end = end, .events = loop_events };
}

inline std::optional<RenderedAudioClip::Pass>
RenderedAudioClip::pass_at (units::sample_t clip_offset) const noexcept
{
  if (clip_offset < units::samples (0))
    {
      if (loop_length <= units::samples (0))
        return std::nullopt;
      // The pass index is negative before the clip start. The division
      // rounds toward zero, so a position inside a pass moves to the pass
      // before it.
      const auto in_loop = clip_offset - intro_length;
      auto       index =
        au::as_raw_number (in_loop / au::unblock_int_div (loop_length));
      if (in_loop % loop_length != units::samples (0))
        --index;
      const auto start = intro_length + loop_length * index;
      // A pass before the clip start ends at the clip start at the latest.
      return Pass{
        .start = start,
        .end = min (start + loop_length, units::samples (0)),
        .source_start = intro_length
      };
    }

  if (clip_offset < intro_length)
    return Pass{
      .start = units::samples (0),
      .end = intro_length,
      .source_start = units::samples (0)
    };

  if (loop_length <= units::samples (0))
    return std::nullopt;

  const auto in_loop = clip_offset - intro_length;
  const auto index =
    au::as_raw_number (in_loop / au::unblock_int_div (loop_length));
  const auto start = intro_length + loop_length * index;
  return Pass{
    .start = start, .end = start + loop_length, .source_start = intro_length
  };
}

} // namespace zrythm::dsp
