// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <optional>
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

/** A gain ramp over a range of timeline samples. */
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
};

/** The stereo output buffers of a processing cycle. */
struct StereoOutput
{
  std::span<float> left;
  std::span<float> right;
};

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
