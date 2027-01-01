// SPDX-FileCopyrightText: © 2026-2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

#include "dsp/curve.h"
#include "dsp/graph_node.h"
#include "dsp/midi_event.h"
#include "dsp/midi_event_buffer.h"
#include "dsp/rendered_clip.h"
#include "dsp/tempo_map.h"
#include "dsp/tick_types.h"
#include "utils/units.h"

#include <au/math.hh>

namespace zrythm::dsp
{

/** Where a processing cycle lies on the timeline and in its output buffers. */
struct ReadBlock
{
  /** Timeline sample at the start of the cycle. */
  units::sample_t start;
  /** Timeline sample after the last sample of the cycle. */
  units::sample_t end;
  /** Index in the output buffers that holds the sample at @ref start. */
  units::sample_u32_t buffer_offset;

  /** Returns the block of @p time_nfo. */
  [[nodiscard]] static ReadBlock
  from (const graph::ProcessBlockInfo &time_nfo) noexcept;

  /**
   * @brief Returns the index in the output buffers of the timeline sample
   * @p at.
   *
   * A sample outside the block gets the index of the nearest sample of the
   * block.
   */
  [[nodiscard]] units::sample_u32_t
  get_timestamp_at (units::sample_t at) const noexcept [[clang::nonblocking]];
};

/** A range of timeline samples to read. */
struct ReadRange
{
  /** First sample of the range. */
  units::sample_t from;
  /** End of the range, exclusive. */
  units::sample_t to;
  /** Timeline sample where the clip ends. Nothing plays at or after it, so
   * the last pass is cut there. Without a value the clip plays up to
   * @ref to. */
  std::optional<units::sample_t> end;
};

/**
 * @brief Adds the MIDI events of @p clip in @p range to @p out.
 *
 * @p clip starts at timeline tick @p start_tick. Each event lands at the
 * sample of its tick under @p tempo_map, in the buffer of @p block. Events
 * at or after @ref ReadRange::end are left out. Notes that are on at that
 * end keep sounding; the caller releases them.
 *
 * @return Whether a note-on was added, so notes may still sound.
 *
 * @pre @p range lies inside @p block.
 */
[[nodiscard]] bool
read_midi_range (
  const RenderedMidiClip &clip,
  TimelineTick            start_tick,
  const TempoMap         &tempo_map,
  ReadRange               range,
  ReadBlock               block,
  MidiEventBuffer        &out) noexcept [[clang::nonblocking]];

/**
 * @brief Returns the note-offs of the notes that sound at @p clip_offset
 * ticks after the clip start.
 *
 * The notes follow from the events of @p clip in playback order up to
 * @p clip_offset. Each returned event has its time set to @p clip_offset.
 */
[[nodiscard]] std::vector<TickBasedMidiEvent>
get_note_offs_at (const RenderedMidiClip &clip, TimelineTick clip_offset);

/** A gain ramp over a range of samples. */
struct AudioFade
{
  /** First sample of the ramp and the first sample after it. */
  units::sample_t start;
  units::sample_t end;
  /** Curve of the gain over the ramp. */
  CurveOptions curve;
  /** Whether the gain goes from 1 to 0 over the ramp and stays 0 from
   * @ref end on. Otherwise it goes from 0 to 1 and is 0 before
   * @ref start. Samples on the other side of the ramp keep gain 1. */
  bool start_higher{};

  friend bool operator== (const AudioFade &, const AudioFade &) = default;
};

/**
 * @brief Returns the gain of @p fade at the sample @p at.
 *
 * @p at lies in the same sample coordinates as @ref AudioFade::start and
 * @ref AudioFade::end.
 */
[[nodiscard]] inline float
get_fade_gain (const AudioFade &fade, units::sample_t at) noexcept
{
  if (at <= fade.start)
    return fade.start_higher ? 1.f : 0.f;
  if (at >= fade.end)
    return fade.start_higher ? 0.f : 1.f;
  // The position inside the ramp, from 0 at its first sample to 1 at its
  // last sample.
  const auto ramp_length = max (
    units::sample_t{ units::samples (1) },
    (fade.end - fade.start) - units::samples (1));
  const auto position = au::as_raw_number (
    static_cast<units::precise_sample_t> (at - fade.start) / ramp_length);
  return static_cast<float> (fade.curve.get_normalized_y (
    std::clamp (position, 0.0, 1.0), fade.start_higher));
}

/**
 * @brief Returns whether every fade of @p fades has gain 1 over
 * [@p from, @p to).
 *
 * Outside its ramp, a fade-in has gain 0 before its start and gain 1 from
 * its end on. A fade-out has gain 1 up to its start and gain 0 from its end
 * on.
 */
[[nodiscard]] inline bool
is_gain_one (
  std::span<const AudioFade> fades,
  units::sample_t            from,
  units::sample_t            to) noexcept
{
  return std::ranges::all_of (fades, [from, to] (const AudioFade &fade) {
    if (to <= fade.start)
      {
        return fade.start_higher;
      }
    if (from >= fade.end)
      {
        return !fade.start_higher;
      }
    return false;
  });
}

/** The stereo output buffers of a processing cycle. */
struct StereoOutput
{
  std::span<float> left;
  std::span<float> right;
};

/**
 * @brief Adds a stereo run of samples to @p out, with the gains of @p fades
 * applied.
 *
 * The first sample of the run is the timeline sample @p at. The samples land
 * in @p out at the index of @p block that holds @p at. Samples that lie past
 * the end of @p out are left out. The gains of the fades that cover a sample
 * multiply.
 *
 * @pre @p left.size() == @p right.size()
 * @pre @p at lies inside @p block
 */
void
add_audio_run (
  std::span<const float>     left,
  std::span<const float>     right,
  units::sample_t            at,
  ReadBlock                  block,
  std::span<const AudioFade> fades,
  StereoOutput               out) noexcept [[clang::nonblocking]];

/**
 * @brief Adds the audio of @p clip in @p range to @p out, with the gains of
 * @p fades applied.
 *
 * @p clip starts at timeline sample @p start_sample. Samples at or after
 * @ref ReadRange::end are left out. The gains of the fades that cover a
 * sample multiply.
 *
 * @pre @p clip has two channels.
 * @pre @p range lies inside @p block.
 */
void
read_audio_range (
  const RenderedAudioClip   &clip,
  units::sample_t            start_sample,
  ReadRange                  range,
  ReadBlock                  block,
  std::span<const AudioFade> fades,
  StereoOutput               out) noexcept [[clang::nonblocking]];

} // namespace zrythm::dsp
