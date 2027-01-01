// SPDX-FileCopyrightText: © 2025-2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>

#include "dsp/graph_node.h"
#include "dsp/itransport.h"
#include "dsp/midi_event_buffer.h"
#include "dsp/port_fwd.h"
#include "dsp/realtime_stretch_engine.h"
#include "dsp/tempo_map.h"
#include "structure/tracks/clip_quantization.h"
#include "structure/tracks/track_fwd.h"
#include "utils/units.h"

namespace zrythm::structure::arrangement
{
class AudioClip;
class MidiClip;
}

namespace zrythm::structure::tracks
{

/**
 * @brief Plays the clips launched on one track, with quantized starts,
 * switches and stops.
 *
 * One clip plays at a time. A thread other than the realtime thread launches
 * clips and queues stops. The realtime thread takes those requests at their
 * quantization boundaries and renders the playing clip on each processing
 * cycle, while the transport rolls.
 *
 * The position inside the playing clip follows the timeline position: the
 * clip starts at its launch boundary and repeats its loop region from there.
 * At a timeline position before its launch boundary, the clip plays its loop
 * region.
 *
 * A clip is rendered when it launches. The first pass and one loop pass lie
 * where the tempo map puts them at that moment, and every later pass repeats
 * that loop pass at the length it was rendered with.
 *
 * An audio clip whose content warp is in Project mode, whose sources share
 * one positive source BPM and whose stretch algorithm is not Repitch
 * follows the live tempo map through a real-time stretch player. The launch
 * render plays while the tempo map agrees with it. From the first block
 * where they differ, the player bridges the lookahead of its stretch engine
 * while the render plays, then crossfades to the stretched stream aligned to
 * the live tempo grid. A timeline jump restarts the player. The events of a
 * musical-mode MIDI clip follow the live tempo map; the tick lengths of a
 * source-mode MIDI clip and the samples of the other audio clips keep
 * repeating the rendered loop pass.
 *
 * Each processing cycle is passed to process_midi_events() on a MIDI track
 * and to process_audio_events() on an audio track.
 */
class ClipPlaybackDataProvider final
{
public:
  /**
   * @brief Creates a provider for a track that carries @p signal_type.
   *
   * The provider plays MIDI clips on a MIDI track and audio clips on an audio
   * track, and refuses the other kind.
   */
  explicit ClipPlaybackDataProvider (dsp::PortType signal_type);
  ~ClipPlaybackDataProvider ();

  ClipPlaybackDataProvider (const ClipPlaybackDataProvider &) = delete;
  ClipPlaybackDataProvider &
  operator= (const ClipPlaybackDataProvider &) = delete;

  struct LaunchOptions
  {
    /** When the clip starts. */
    ClipQuantizeOption quantize = ClipQuantizeOption::NextBar;
    /**
     * @brief Timeline position that the start of the clip is aligned to.
     *
     * The clip starts at the position it has at its launch boundary when it
     * started at @p aligned_timeline_start. Without a value, the clip starts
     * from its beginning at the launch boundary.
     */
    std::optional<units::sample_t> aligned_timeline_start;
  };

  /**
   * @brief Queues @p clip to start playing.
   *
   * The clip that plays keeps playing until the launch boundary of @p clip.
   * A launch replaces a launch that waits for its boundary and cancels a stop
   * that waits for its boundary.
   *
   * The clip is refused with a warning when its length or its loop markers
   * are invalid, when the provider belongs to an audio track, or when every
   * slot of the request table holds a request.
   *
   * @return The launch id, or 0 when the clip was refused.
   */
  std::uint64_t launch_midi_clip (
    const arrangement::MidiClip &clip,
    const LaunchOptions         &options);

  /**
   * @brief Queues @p clip to start playing, with the behavior of
   * launch_midi_clip().
   *
   * The clip is refused with a warning when the provider belongs to a MIDI
   * track.
   *
   * @return The launch id, or 0 when the clip was refused.
   */
  std::uint64_t launch_audio_clip (
    const arrangement::AudioClip &clip,
    const LaunchOptions          &options);

  /** Creates the real-time stretch engine of a launched audio clip. */
  using StretchEngineFactory = std::function<std::unique_ptr<
    dsp::IRealtimeStretchEngine> (
    const dsp::StretchOptions &options,
    units::sample_rate_t       sample_rate,
    std::size_t                channels,
    std::size_t                max_frames_per_process)>;

  /**
   * @brief Sets the largest block length that launched audio clips process.
   *
   * The stretch player of a launched audio clip is created for blocks of at
   * most @p max_block_length frames. A clip that is already launched keeps
   * its block length. The default is 1024 frames.
   *
   * @pre @p max_block_length is positive.
   */
  void set_max_block_length (units::sample_u32_t max_block_length);

  /**
   * @brief Sets the factory that creates the stretch engines of launched
   * audio clips.
   *
   * The factory is called when an audio clip launches. The default factory
   * is dsp::create_realtime_stretch_engine().
   *
   * @pre @p factory is not empty.
   */
  void set_stretch_engine_factory (StretchEngineFactory factory);

  /**
   * @brief Queues the playing clip to stop at a boundary of @p quantize.
   *
   * The stop cancels a launch that waits for its boundary. Nothing is queued
   * when no clip plays or fades out and no launch waits. A stop replaces the
   * oldest waiting request when every slot of the request table is taken.
   * The stop applies at once while the transport does not roll.
   */
  void queue_stop_playback (ClipQuantizeOption quantize);

  /**
   * @brief Adds the MIDI events of the cycle to @p output_buffer.
   *
   * All notes are released with all-notes-off when the transport stops
   * rolling, when the timeline position does not continue from the previous
   * cycle, and when the playing clip stops or is replaced.
   *
   * @param time_nfo The block of the cycle.
   * @param tempo_map The tempo map version of the cycle.
   * @param play_state The play state of the cycle.
   * @param output_buffer The buffer to fill.
   */
  void process_midi_events (
    const dsp::graph::ProcessBlockInfo &time_nfo,
    const dsp::TempoMap                &tempo_map,
    dsp::ITransport::PlayState          play_state,
    dsp::MidiEventBuffer &output_buffer) noexcept [[clang::nonblocking]];

  /**
   * @brief Adds the audio of the cycle to the stereo output buffers.
   *
   * The cycle adds no audio while the transport does not roll. The clip's
   * audio starts with the built-in fade-in and the fade-in of its fade range
   * at the clip start. Its fade-outs do not apply: the clip repeats its loop
   * region and never ends. The audio also fades in over 2 milliseconds when
   * the clip starts inside its content and after the timeline position
   * changed. A stop or switch fades the audio out over the 2 milliseconds
   * before its boundary. The fade is shorter when the boundary lies less
   * than 2 milliseconds after the start of the cycle in which the request
   * arrived. A boundary at the start of a cycle, which every immediate
   * request has, fades the audio out over the 2 milliseconds after the
   * boundary, so a switch at that boundary overlaps the two clips for 2
   * milliseconds.
   *
   * @param time_nfo The block of the cycle.
   * @param tempo_map The tempo map version of the cycle.
   * @param play_state The play state of the cycle.
   * @param left_buffer The left channel buffer to fill.
   * @param right_buffer The right channel buffer to fill.
   */
  void process_audio_events (
    const dsp::graph::ProcessBlockInfo &time_nfo,
    const dsp::TempoMap                &tempo_map,
    dsp::ITransport::PlayState          play_state,
    std::span<float>                    left_buffer,
    std::span<float> right_buffer) noexcept [[clang::nonblocking]];

  /**
   * @brief Returns the launch id of the clip that the realtime thread has
   * started, or 0 when there is none.
   *
   * A launch that still waits for its boundary is not returned.
   */
  [[nodiscard]] std::uint64_t active_launch_id () const noexcept;

  /**
   * @brief Returns how far the playing clip is through its current pass, from
   * 0.0 at the start of the pass to 1.0 at its end.
   *
   * Returns 0.0 when no clip plays.
   */
  [[nodiscard]] double playback_progress () const noexcept;

  /**
   * @brief Returns whether the realtime thread has started a clip that still
   * plays.
   */
  [[nodiscard]] bool has_active_clip () const noexcept;

  /**
   * @brief Returns whether no clip plays or fades out and no request waits
   * for the realtime thread.
   */
  [[nodiscard]] bool is_idle () const noexcept [[clang::nonblocking]];

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}
