// SPDX-FileCopyrightText: © 2019-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <memory>

#include "dsp/port.h"
#include "dsp/processor_base.h"
#include "utils/enum_utils.h"
#include "utils/icloneable.h"

#include <magic_enum/magic_enum_bitwise.hpp>

namespace zrythm::structure::arrangement
{
class MidiTimelineDataProvider;
class AudioTimelineDataProvider;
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
   * @brief Function called during processing to fill events.
   *
   * For clips, a helper method is provided for filling events from a single
   * clip. Implementations of this are supposed to call that for all their
   * clips (including muted/disabled/etc.).
   */
  using FillEventsCallback = std::function<void (
    const dsp::ITransport              &transport,
    const dsp::graph::ProcessBlockInfo &time_nfo,
    dsp::MidiEventBuffer *              midi_events,
    std::optional<StereoPortPair>       stereo_ports)>;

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

  /**
   * @brief Custom logic to use when appending the MIDI input events to the
   * output events.
   *
   * If not explicitly set, this will simply copy the events over.
   *
   * Mainly used by ChordTrack to transform input MIDI notes into multiple
   * output notes that match the chord.
   */
  using AppendMidiInputsToOutputsFunc = std::function<void (
    dsp::MidiEventBuffer               &out_events,
    const dsp::MidiEventBuffer         &in_events,
    const dsp::graph::ProcessBlockInfo &time_nfo)>;

  /**
   * @brief Function to transform the given MIDI inputs.
   *
   * This is used to, for example, change the channel of all events.
   */
  using TransformMidiInputsFunc = std::function<void (dsp::MidiEventBuffer &)>;

  /**
   * @brief Function that returns if the track for this processor is enabled.
   *
   * Used to conditionally skip processing if disabled.
   */
  using EnabledProvider = std::function<bool ()>;

  using TrackNameProvider = std::function<utils::Utf8String ()>;

  enum class Capabilities : uint8_t
  {
    PianoRoll = 1 << 0,
    AudioTrack = 1 << 1,
    Recording = 1 << 2,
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
   * Creates a new track processor for the given track.
   *
   * @param capabilities Flags describing what features this processor supports.
   */
  TrackProcessor (
    const dsp::TempoMap                   &tempo_map,
    dsp::PortType                          signal_type,
    TrackNameProvider                      track_name_provider,
    EnabledProvider                        enabled_provider,
    Capabilities                           capabilities,
    utils::IObjectRegistry                &registry,
    std::optional<FillEventsCallback>      fill_events_cb = std::nullopt,
    std::optional<TransformMidiInputsFunc> transform_midi_inputs_func =
      std::nullopt,
    std::optional<AppendMidiInputsToOutputsFunc>
                        append_midi_inputs_to_outputs_func = std::nullopt,
    RecordingCallbackRT recording_cb =
      [] (
        units::sample_t,
        const dsp::ITransport &,
        const dsp::MidiEventBuffer *,
        std::optional<ConstStereoPortPair>,
        units::sample_u32_t) { },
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
    dsp::graph::ProcessBlockInfo time_nfo,
    const dsp::ITransport       &transport,
    const dsp::TempoMap         &tempo_map) noexcept override;

  void custom_prepare_for_processing (
    const dsp::graph::GraphNode * node,
    units::sample_rate_t          sample_rate,
    units::sample_u32_t           max_block_length) override;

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
   * This bypasses any MIDI transformations by @ref transform_midi_inputs_func_.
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
   * @param midi_events MidiEvents to fill.
   */
  void fill_midi_events (
    const dsp::graph::ProcessBlockInfo &time_nfo,
    const dsp::ITransport              &transport,
    dsp::MidiEventBuffer               &midi_events);

  /**
   * Wrapper for audio tracks to fill in the stereo channel buffers from the
   * timeline data.
   *
   * @note The engine splits the cycle so transport loop related logic is not
   * needed.
   *
   * @param stereo_ports Left/right channel buffers to fill.
   */
  void fill_audio_events (
    const dsp::graph::ProcessBlockInfo &time_nfo,
    const dsp::ITransport              &transport,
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

  const EnabledProvider   enabled_provider_;
  const TrackNameProvider track_name_provider_;

  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}

ENUM_ENABLE_BITSET (
  zrythm::structure::tracks::TrackProcessor::ActiveMidiEventProviders);
ENUM_ENABLE_BITSET (
  zrythm::structure::tracks::TrackProcessor::ActiveAudioProviders);
ENUM_ENABLE_BITSET (zrythm::structure::tracks::TrackProcessor::Capabilities);
