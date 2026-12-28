// SPDX-FileCopyrightText: © 2019-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

#include "dsp/port.h"
#include "dsp/processor_base.h"
#include "structure/arrangement/audio_render_worker.h"
#include "utils/enum_utils.h"
#include "utils/icloneable.h"

#include <magic_enum/magic_enum_bitwise.hpp>

namespace zrythm::structure::arrangement
{
class MidiTimelineDataProvider;
class AudioTimelineDataProvider;
}

namespace zrythm::dsp
{
class ChordAuditionState;
struct ChordPadTable;
}

namespace zrythm::structure::tracks
{
class ClipPlaybackDataProvider;

/**
 * A TrackProcessor is a standalone processor that is used as the first step
 * when processing a track in the DSP graph.
 *
 * @see Channel and ChannelTrack.
 */
class TrackProcessor final : public dsp::ProcessorBase
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("")
  Q_DISABLE_COPY_MOVE (TrackProcessor)

public:
  using StereoPortPair = std::pair<std::span<float>, std::span<float>>;
  using ConstStereoPortPair =
    std::pair<std::span<const float>, std::span<const float>>;
  static constexpr auto midi_in_symbol =
    std::string_view ("track_processor_midi_in");

  /**
   * @brief Callback to record the given audio or MIDI data.
   *
   * @param timeline_position The absolute timeline position of this data.
   * @param transport Transport state (for recording_enabled check).
   * @param midi_events MIDI events that should be recorded, if any.
   * @param stereo_ports Audio data that should be recorded, if any.
   */
  using RecordingCallbackRT = std::function<void (
    units::sample_t                    timeline_position,
    const dsp::ITransport             &transport,
    const dsp::MidiEventBuffer *       midi_events,
    std::optional<ConstStereoPortPair> stereo_ports,
    units::sample_u32_t                nframes)>;

  enum class Capabilities : uint8_t
  {
    PianoRoll = 1 << 0,
    AudioTrack = 1 << 1,
    Recording = 1 << 2,

    /**
     * @brief The channel of the events at the MIDI input is changed to the
     * track's MIDI channel, unless the input passes through unchanged.
     */
    MidiInputChannel = 1 << 3,

    /**
     * @brief The notes of the auditioned chords are added to the MIDI output,
     * and each note event at the MIDI input is replaced by the notes of the
     * chord pad it triggers. Other events at the MIDI input are dropped.
     */
    ChordPads = 1 << 4,
  };
  MAGIC_ENUM_DEFINE_FRIEND_BITWISE_OPERATORS (Capabilities);

  enum class MonitorMode : uint8_t
  {
    Off,
    On,
    Auto,
  };

  using MidiEventProviderProcessFunc = std::function<void (
    const dsp::graph::ProcessBlockInfo &time_nfo,
    dsp::MidiEventBuffer               &output_buffer)>;

  enum class ActiveMidiEventProviders : uint8_t
  {
    Timeline = 1 << 0,
    ClipLauncher = 1 << 1,
    PianoRoll = 1 << 2,
    Recording = 1 << 3,
    Custom = 1 << 4,
  };
  MAGIC_ENUM_DEFINE_FRIEND_BITWISE_OPERATORS (ActiveMidiEventProviders);

  enum class ActiveAudioProviders : uint8_t
  {
    Timeline = 1 << 0,
    ClipLauncher = 1 << 1,
    Recording = 1 << 2,
    Custom = 1 << 3,
  };
  MAGIC_ENUM_DEFINE_FRIEND_BITWISE_OPERATORS (ActiveAudioProviders);

  /**
   * Creates a new track processor.
   *
   * @param capabilities Flags describing what features this processor supports.
   * @param recording_cb Receives the audio or MIDI data to record while the
   * transport rolls and recording is armed.
   * @param audio_render_worker Finishes the renders of the timeline audio
   * clips that stretch audio. The default worker finishes them on the
   * thread that requests the cache.
   */
  TrackProcessor (
    dsp::PortType           signal_type,
    Capabilities            capabilities,
    utils::IObjectRegistry &registry,
    RecordingCallbackRT     recording_cb =
      [] (
        units::sample_t,
        const dsp::ITransport &,
        const dsp::MidiEventBuffer *,
        std::optional<ConstStereoPortPair>,
        units::sample_u32_t) { },
    std::shared_ptr<arrangement::AudioRenderWorker> audio_render_worker =
      arrangement::make_inline_audio_render_worker (),
    QObject * parent = nullptr);
  ~TrackProcessor () override;

  bool is_audio () const { return is_audio_; }

  constexpr bool is_midi () const { return is_midi_; }

  utils::Utf8String get_full_designation_for_port (const dsp::Port &port) const;

  // ============================================================================
  // ProcessorBase Interface
  // ============================================================================

  /**
   * Process the TrackProcessor.
   *
   * This function performs the following:
   * - produce output audio/MIDI into stereo out or midi out, based on any
   *   audio/MIDI clips, if has piano roll or is audio track
   * - produce additional output MIDI events based on any MIDI CC automation
   *   clips, if applicable
   * - change MIDI CC control port values based on any MIDI input, if recording
   *   --- at this point the output is ready ---
   * - handle recording (create events in clips and automation, including
   *   MIDI CC automation, based on the MIDI CC control ports)
   */
  void custom_process_block (
    const dsp::graph::NodeWiring &wiring,
    dsp::graph::ProcessBlockInfo  time_nfo,
    const dsp::ITransport        &transport,
    const dsp::TempoMap          &tempo_map) noexcept override;

  void custom_prepare_for_processing (
    units::sample_rate_t sample_rate,
    units::sample_u32_t  max_block_length) override;

  void custom_release_resources () override;

  // ============================================================================

  dsp::AudioPort &get_stereo_in_port () const
  {
    assert (is_audio ());
    return *get_all_input_ports ().front ().get_object_as<dsp::AudioPort> ();
  }
  dsp::AudioPort &get_stereo_out_port () const
  {
    assert (is_audio ());
    return *get_all_output_ports ().front ().get_object_as<dsp::AudioPort> ();
  }

  dsp::ProcessorParameter &get_mono_param () const;
  dsp::ProcessorParameter &get_input_gain_param () const;
  dsp::ProcessorParameter &get_output_gain_param () const;
  dsp::ProcessorParameter &get_monitor_audio_param () const;
  dsp::ProcessorParameter &get_recording_param () const;

  bool is_recording_armed () const;
  bool is_recording_armed_rt () const noexcept [[clang::nonblocking]];
  void set_recording_armed (bool armed);

  /**
   * MIDI in Port.
   *
   * This port is for receiving MIDI signals from an external MIDI source.
   *
   * This is also where piano roll, midi in and midi manual press will be
   * routed to and this will be the port used to pass midi to the plugins.
   */
  dsp::MidiPort &get_midi_in_port () const
  {
    assert (is_midi ());
    return *get_all_input_ports ().front ().get_object_as<dsp::MidiPort> ();
  }

  /**
   * MIDI out port, if MIDI.
   */
  dsp::MidiPort &get_midi_out_port () const
  {
    assert (is_midi ());
    return *get_all_output_ports ().front ().get_object_as<dsp::MidiPort> ();
  }

  /**
   * MIDI input for receiving MIDI signals from the piano roll (i.e.,
   * MIDI notes inside clips) or other sources.
   *
   * Events at this port reach the MIDI output as they are. The MIDI input
   * channel and the chord pads apply to the events of the other MIDI input.
   */
  dsp::MidiPort &get_piano_roll_port () const;

  /**
   * @brief Hardware MIDI input port.
   *
   * Receives MIDI events from MidiInputProcessor in the DSP graph.
   * Channel filtering is applied during processing based on the
   * hw_midi_channel_ setting.
   */
  dsp::MidiPort &get_hw_midi_in_port () const;

  arrangement::AudioTimelineDataProvider &timeline_audio_data_provider ();
  arrangement::MidiTimelineDataProvider  &timeline_midi_data_provider ();

  ClipPlaybackDataProvider &clip_playback_data_provider ();

  /**
   * @brief Sets the hardware MIDI input channel filter for this processor.
   *
   * Called from the main thread when the user changes the MIDI input channel
   * for this track. The value is stored in a realtime-safe container and
   * read during audio processing to filter incoming hardware MIDI events.
   *
   * 0 = omni (all channels pass), 1-16 = specific channel.
   *
   * @see MidiInputSelection::midiChannel()
   */
  void set_hw_midi_channel (int channel);

  /**
   * @brief Sets the name of the track this processor belongs to.
   *
   * The node name follows as "<name> Processor", and so does the full
   * designation of each port. Main thread only.
   */
  void set_track_name (const utils::Utf8String &name);

  /**
   * @brief Enables or disables processing.
   *
   * A disabled processor leaves its output ports empty. The change takes
   * effect in the next processing cycle.
   */
  void set_enabled (bool enabled);

  /** Whether the processor processes its ports. */
  bool enabled () const noexcept [[clang::nonblocking]]
  {
    return enabled_.load (std::memory_order_relaxed);
  }

  /**
   * @brief Sets the MIDI channel (1-16) that the events at the MIDI input are
   * changed to.
   *
   * It applies when the MidiInputChannel capability is set and the input does
   * not pass through unchanged.
   *
   * @see set_midi_input_passthrough()
   */
  void set_midi_input_channel (std::uint8_t channel);

  /**
   * @brief Sets whether the events at the MIDI input keep their channel.
   *
   * While it is set, the MIDI input channel has no effect.
   */
  void set_midi_input_passthrough (bool passthrough);

  /**
   * @brief Sets the chord pads that the note events at the MIDI input trigger.
   *
   * Requires the ChordPads capability. The change takes effect in the next
   * processing cycle.
   */
  void set_chord_pads (const dsp::ChordPadTable &table);

  /**
   * @brief The chords that are added to the MIDI output.
   *
   * Requires the ChordPads capability. start() and stop() run on the main
   * thread.
   */
  dsp::ChordAuditionState &chord_audition_state ();

  /**
   * @brief Used to enable or disable MIDI event providers.
   *
   * For example, when a clip is launched this should be called once to disable
   * the timeline and once more to enable the clip provider.
   *
   * @note Changes will take effect during the next processing cycle.
   */
  void set_midi_providers_active (
    ActiveMidiEventProviders event_providers,
    bool                     active);

  /**
   * @brief Used to enable or disable audio providers.
   *
   * For example, when a clip is launched this should be called once to disable
   * the timeline and once more to enable the clip provider.
   *
   * @note Changes will take effect during the next processing cycle.
   */
  void
  set_audio_providers_active (ActiveAudioProviders audio_providers, bool active);

  /**
   * @brief Replaces the "Custom" MIDI event provider.
   */
  void
  set_custom_midi_event_provider (MidiEventProviderProcessFunc process_func);

  /**
   * Wrapper for MIDI/instrument/chord tracks to fill in MidiEvents from the
   * timeline data.
   *
   * @note The engine splits the cycle so transport loop related logic is not
   * needed.
   *
   * @param time_nfo The block of the cycle.
   * @param transport The transport state of the cycle.
   * @param tempo_map The tempo map version of the cycle.
   * @param midi_events MidiEvents to fill.
   */
  void fill_midi_events (
    const dsp::graph::ProcessBlockInfo &time_nfo,
    const dsp::ITransport              &transport,
    const dsp::TempoMap                &tempo_map,
    dsp::MidiEventBuffer               &midi_events);

  /**
   * Wrapper for audio tracks to fill in the stereo channel buffers from the
   * timeline data.
   *
   * @note The engine splits the cycle so transport loop related logic is not
   * needed.
   *
   * @param time_nfo The block of the cycle.
   * @param transport The transport state of the cycle.
   * @param tempo_map The tempo map version of the cycle.
   * @param stereo_ports Left/right channel buffers to fill.
   */
  void fill_audio_events (
    const dsp::graph::ProcessBlockInfo &time_nfo,
    const dsp::ITransport              &transport,
    const dsp::TempoMap                &tempo_map,
    StereoPortPair                      stereo_ports);

private:
  friend void to_json (nlohmann::json &j, const TrackProcessor &tp);
  friend void from_json (const nlohmann::json &j, TrackProcessor &tp);

  friend void init_from (
    TrackProcessor        &obj,
    const TrackProcessor  &other,
    utils::ObjectCloneType clone_type);

  /**
   * @brief Set the cached IDs for various parameters for quick access.
   */
  void set_param_id_caches ();

private:
  const bool         is_midi_;
  const bool         is_audio_;
  const Capabilities capabilities_;

  /**
   * Name of the track, for the node name and the port designations.
   * Main thread only.
   */
  utils::Utf8String track_name_;

  /** Written by set_enabled(), read at the start of each processing cycle. */
  std::atomic<bool> enabled_{ true };

  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}

ENUM_ENABLE_BITSET (
  zrythm::structure::tracks::TrackProcessor::ActiveMidiEventProviders);
ENUM_ENABLE_BITSET (
  zrythm::structure::tracks::TrackProcessor::ActiveAudioProviders);
ENUM_ENABLE_BITSET (zrythm::structure::tracks::TrackProcessor::Capabilities);
