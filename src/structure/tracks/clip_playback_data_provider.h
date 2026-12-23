// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <atomic>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "dsp/graph_node.h"
#include "dsp/midi_event.h"
#include "dsp/midi_event_buffer.h"
#include "dsp/tempo_map.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/midi_clip.h"
#include "structure/tracks/track_fwd.h"
#include "utils/units.h"

#include <farbot/RealtimeObject.hpp>
#include <juce_audio_basics/juce_audio_basics.h>

namespace zrythm::structure::tracks
{

/**
 * @brief Event provider for clip launcher-based MIDI and audio events.
 */
class ClipPlaybackDataProvider final
{
  struct MidiCache
  {
    MidiCache (
      std::vector<dsp::SampleBasedMidiEvent> &&midi_events,
      structure::tracks::ClipQuantizeOption    quantize_opt,
      units::precise_tick_t                    end_position)
        : midi_events_ (std::move (midi_events)), quantize_opt_ (quantize_opt),
          end_position_ (end_position)
    {
    }
    std::vector<dsp::SampleBasedMidiEvent> midi_events_;
    structure::tracks::ClipQuantizeOption  quantize_opt_;

    /**
     * @brief End position to loop at.
     */
    units::precise_tick_t end_position_;
  };

  struct AudioCache
  {
    AudioCache (
      juce::AudioSampleBuffer               audio_buffer,
      structure::tracks::ClipQuantizeOption quantize_opt,
      units::precise_tick_t                 end_position)
        : audio_buffer_ (std::move (audio_buffer)),
          quantize_opt_ (quantize_opt), end_position_ (end_position)
    {
    }

    juce::AudioSampleBuffer               audio_buffer_;
    structure::tracks::ClipQuantizeOption quantize_opt_;

    /**
     * @brief End position to loop at.
     */
    units::precise_tick_t end_position_;
  };

public:
  ClipPlaybackDataProvider () = default;

  /**
   * @brief Generate the MIDI event sequence to be used during realtime
   * processing.
   *
   * To be called as needed from the UI thread when a new cache is requested.
   *
   * @param midi_clip The clip, whose tempo map turns the ticks of its
   * events into samples.
   * @param quantize_option When playback starts.
   */
  void generate_midi_events (
    const arrangement::MidiClip          &midi_clip,
    structure::tracks::ClipQuantizeOption quantize_option);

  /**
   * @brief Generate the audio buffer to be used during realtime processing.
   *
   * To be called as needed from the UI thread when a new cache is requested.
   *
   * @param audio_clip The clip to render.
   * @param quantize_option When playback starts.
   */
  void generate_audio_events (
    const arrangement::AudioClip         &audio_clip,
    structure::tracks::ClipQuantizeOption quantize_option);

  /**
   * @brief Requests that playback is stopped at the next quantization point.
   *
   * @param quantize_option
   */
  void
  queue_stop_playback (structure::tracks::ClipQuantizeOption quantize_option);

  /**
   * @brief Fills @p output_buffer with the MIDI events of the cycle.
   *
   * @param time_nfo The block of the cycle.
   * @param tempo_map The tempo map version of the cycle.
   * @param output_buffer The buffer to fill.
   */
  void process_midi_events (
    const dsp::graph::ProcessBlockInfo &time_nfo,
    const dsp::TempoMap                &tempo_map,
    dsp::MidiEventBuffer &output_buffer) noexcept [[clang::nonblocking]];

  /**
   * @brief Process audio events for clip launcher playback.
   *
   * @param time_nfo The block of the cycle.
   * @param tempo_map The tempo map version of the cycle.
   * @param left_buffer The left channel buffer to fill.
   * @param right_buffer The right channel buffer to fill.
   */
  void process_audio_events (
    const dsp::graph::ProcessBlockInfo &time_nfo,
    const dsp::TempoMap                &tempo_map,
    std::span<float>                    left_buffer,
    std::span<float> right_buffer) noexcept [[clang::nonblocking]];

  /**
   * @brief Whether currently playing any part of the clip.
   */
  auto playing () const { return playing_.load (); }

  auto current_playback_position_in_clip () const
  {
    return internal_clip_buffer_position_.load ();
  }

private:
  /**
   * @brief Common logic for updating playback position based on timeline
   * changes.
   */
  void update_playback_position (
    const dsp::graph::ProcessBlockInfo &time_nfo,
    units::sample_t                     clip_loop_end_samples);

  /**
   * @brief Common logic for handling quantization and playback start.
   */
  std::pair<units::sample_t, units::sample_t> handle_quantization_and_start (
    const dsp::graph::ProcessBlockInfo   &time_nfo,
    const dsp::TempoMap                  &tempo_map,
    units::sample_t                       clip_loop_end_samples,
    structure::tracks::ClipQuantizeOption quantize_opt);

  /**
   * @brief Template method for processing chunks with looping.
   */
  template <typename ProcessFunc>
  void process_chunks_with_looping (
    units::sample_t internal_buffer_start_offset,
    units::sample_t samples_to_process,
    units::sample_t clip_loop_end_samples,
    units::sample_t output_buffer_timestamp_offset,
    ProcessFunc     process_chunk);

  /**
   * @brief Clears the active buffers that are used for realtime playback.
   *
   * This will result in playback getting stopped on the next processing cycle.
   */
  void clear_active_buffers ();

private:
  /** Active MIDI playback sequence for realtime access. */
  farbot::RealtimeObject<
    std::optional<MidiCache>,
    farbot::RealtimeObjectOptions::nonRealtimeMutatable>
    active_midi_playback_sequence_;

  /** Active audio playback buffer for realtime access. */
  farbot::RealtimeObject<
    std::optional<AudioCache>,
    farbot::RealtimeObjectOptions::nonRealtimeMutatable>
    active_audio_playback_buffer_;

  /**
   * @brief Whether currently playing.
   *
   * If false, we are currently queued or stopped.
   *
   * This is atomic because it may be accessed from the UI thread to update
   * the clip launcher visuals (e.g., to show play/pause state).
   */
  std::atomic<bool> playing_{ false };

  /**
   * @brief Last known playing status to detect transitions from playing to
   * stopped during processing.
   *
   * This is used to detect when we need to send all-notes-off when a clip stops
   * playing.
   */
  bool was_playing_{ false };

  /**
   * @brief Current internal buffer position (offset within the clip)
   *
   * This is atomic because it may be accessed from the UI thread to update
   * the clip launcher visuals (e.g., to show playback progress within the clip).
   */
  std::atomic<units::sample_t> internal_clip_buffer_position_{
    units::samples (0)
  };

  /**
   * @brief Last timeline position we've seen
   *
   * Accessed from both the RT audio thread and the non-RT thread
   * (via queue_stop_playback), so must be atomic.
   */
  std::atomic<units::sample_t> last_seen_timeline_position_{
    units::samples (0)
  };

  /**
   * @brief Timeline position where the clip was launched
   *
   * Accessed from both the RT audio thread and the non-RT thread
   * (via queue_stop_playback), so must be atomic.
   */
  std::atomic<units::sample_t> clip_launch_timeline_position_{
    units::samples (0)
  };

  static_assert (decltype (internal_clip_buffer_position_)::is_always_lock_free);
  static_assert (decltype (last_seen_timeline_position_)::is_always_lock_free);
  static_assert (decltype (clip_launch_timeline_position_)::is_always_lock_free);
};

}
