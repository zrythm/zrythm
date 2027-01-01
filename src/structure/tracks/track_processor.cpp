// SPDX-FileCopyrightText: © 2019-2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>

#include "dsp/chord_audition_state.h"
#include "dsp/chord_pad_table.h"
#include "dsp/midi_event.h"
#include "dsp/port.h"
#include "structure/arrangement/audio_render_worker.h"
#include "structure/arrangement/midi_note.h"
#include "structure/arrangement/timeline_data_provider.h"
#include "structure/tracks/clip_playback_data_provider.h"
#include "structure/tracks/track_processor.h"
#include "utils/float_ranges.h"
#include "utils/qt.h"
#include "utils/registry_utils.h"
#include "utils/views.h"

#include <boost/container/static_vector.hpp>
#include <farbot/RealtimeObject.hpp>
#include <fmt/format.h>

namespace zrythm::structure::tracks
{

static constexpr auto mono_param_id = "track_processor_mono_toggle"sv;
static constexpr auto input_gain_param_id = "track_processor_input_gain"sv;
static constexpr auto output_gain_param_id = "track_processor_output_gain"sv;
static constexpr auto monitor_audio_param_id = "track_processor_monitor_audio"sv;
static constexpr auto recording_param_id = "track_processor_record"sv;
static constexpr auto hw_midi_in_symbol = "track_processor_hw_midi_in"sv;
static constexpr auto piano_roll_symbol = "track_processor_piano_roll"sv;

struct TrackProcessor::Impl
{
  RecordingCallbackRT handle_recording_cb_;

  /** MIDI channel (1-16) that the events at the MIDI input are changed to. */
  std::atomic<std::uint8_t> midi_input_channel_{ 1 };

  /** Whether the events at the MIDI input keep their channel. */
  std::atomic<bool> midi_input_passthrough_{ false };

  /** Scratch buffer for the channel change of the events at the MIDI input. */
  dsp::MidiEventBuffer midi_input_scratch_;

  /** The chord pads that the note events at the MIDI input trigger. */
  farbot::RealtimeObject<
    dsp::ChordPadTable,
    farbot::RealtimeObjectOptions::nonRealtimeMutatable>
    chord_pads_;

  /** The chords that are added to the MIDI output. */
  dsp::ChordAuditionState chord_audition_state_;

  /** Mono toggle, if audio. */
  std::optional<dsp::ProcessorParameter::Uuid> mono_id_;

  /** Input gain, if audio. */
  std::optional<dsp::ProcessorParameter::Uuid> input_gain_id_;

  /**
   * Output gain, if audio.
   *
   * This is applied after clips are processed to @ref stereo_out_.
   */
  std::optional<dsp::ProcessorParameter::Uuid> output_gain_id_;

  /**
   * Monitor mode for audio tracks: Off, On, or Auto.
   *
   * In Auto mode, input monitoring is active only when the track is armed
   * for recording. This is only created for audio tracks.
   */
  std::optional<dsp::ProcessorParameter::Uuid> monitor_audio_id_;

  std::optional<dsp::ProcessorParameter::Uuid> recording_id_;

  // Processing caches
  struct ProcessingCaches
  {
    std::vector<dsp::AudioPort *> audio_ins_rt_;
    std::vector<dsp::AudioPort *> audio_outs_rt_;
    dsp::MidiPort *               midi_in_rt_{};
    dsp::MidiPort *               midi_out_rt_{};
    dsp::MidiPort *               piano_roll_rt_{};
    dsp::MidiPort *               hw_midi_in_rt_{};
    dsp::ProcessorParameter *     mono_param_{};
    dsp::ProcessorParameter *     input_gain_{};
    dsp::ProcessorParameter *     output_gain_{};
    dsp::ProcessorParameter *     monitor_audio_{};
    dsp::ProcessorParameter *     recording_param_{};
  };

  std::unique_ptr<ProcessingCaches> processing_caches_;

  /**
   * @brief MIDI data provider from the timeline.
   */
  utils::QObjectUniquePtr<arrangement::MidiTimelineDataProvider>
    timeline_midi_data_provider_;

  /**
   * @brief Audio data provider from the timeline.
   */
  utils::QObjectUniquePtr<arrangement::AudioTimelineDataProvider>
    timeline_audio_data_provider_;

  std::unique_ptr<ClipPlaybackDataProvider> clip_playback_data_provider_;

  // TODO: piano roll, recording data providers

  farbot::RealtimeObject<
    std::optional<MidiEventProviderProcessFunc>,
    farbot::RealtimeObjectOptions::nonRealtimeMutatable>
    custom_midi_event_provider_;

  std::atomic<ActiveMidiEventProviders> active_midi_event_providers_;
  std::atomic<ActiveAudioProviders>     active_audio_providers_;

  /**
   * @brief Hardware MIDI input channel filter (0 = omni, 1-16 = specific).
   *
   * Written from the main thread via @ref set_hw_midi_channel,
   * read from the audio thread during processing to filter incoming
   * hardware MIDI events.
   */
  farbot::RealtimeObject<int, farbot::RealtimeObjectOptions::nonRealtimeMutatable>
    hw_midi_channel_{ 0 };

  /**
   * @brief Temporary buffer for preparing MIDI events before passing to the
   * recording callback.
   *
   * Events are copied from the HW MIDI input port buffer, shifted to be relative
   * to the recording range start, and filtered to exclude events outside the
   * range. Reused each cycle to avoid allocation in the audio thread.
   */
  dsp::MidiEventBuffer recording_events_buf_;

  static_assert (decltype (active_midi_event_providers_)::is_always_lock_free);
  static_assert (decltype (midi_input_channel_)::is_always_lock_free);
  static_assert (decltype (midi_input_passthrough_)::is_always_lock_free);

  /**
   * @brief Changes the channel of the channel-voice events in @p events to
   * the MIDI input channel, unless the input passes through unchanged.
   *
   * Each event keeps its time and its length.
   */
  void rewrite_midi_input_channel (dsp::MidiEventBuffer &events) noexcept
    [[clang::nonblocking]];

  /**
   * @brief Adds the auditioned chords to @p out_events, then the notes of
   * the chord pads that the note events of @p in_events trigger.
   */
  void process_chord_pads (
    dsp::MidiEventBuffer               &out_events,
    const dsp::MidiEventBuffer         &in_events,
    const dsp::graph::ProcessBlockInfo &time_nfo) noexcept
    [[clang::nonblocking]];

  /**
   * @brief Splits the cycle and handles recording for each slot.
   *
   * @param midi_recording_buf Temporary buffer used to prepare MIDI events
   *   for the recording callback. Reused each cycle to avoid allocation.
   */
  static void handle_recording (
    const dsp::graph::ProcessBlockInfo        &time_nfo,
    const dsp::ITransport                     &transport,
    const ProcessingCaches                    &processing_caches,
    dsp::MidiEventBuffer                      &midi_recording_buf,
    const TrackProcessor::RecordingCallbackRT &recording_cb) noexcept;
};

TrackProcessor::~TrackProcessor () = default;

TrackProcessor::TrackProcessor (
  dsp::PortType                                   signal_type,
  Capabilities                                    capabilities,
  utils::IObjectRegistry                         &object_registry,
  RecordingCallbackRT                             recording_cb,
  std::shared_ptr<arrangement::AudioRenderWorker> audio_render_worker,
  QObject *                                       parent)
    : dsp::ProcessorBase (object_registry, u8"Track Processor", parent),
      is_midi_ (signal_type == dsp::PortType::Midi),
      is_audio_ (signal_type == dsp::PortType::Audio),
      capabilities_ (capabilities), impl_ (std::make_unique<Impl> ())
{
  impl_->handle_recording_cb_ = std::move (recording_cb);
  if (ENUM_BITSET_TEST (capabilities_, Capabilities::MidiInputChannel))
    {
      impl_->midi_input_scratch_.reserve (
        dsp::MidiEventBuffer::kMaxReserveBytes);
    }

  impl_->clip_playback_data_provider_ =
    std::make_unique<ClipPlaybackDataProvider> (signal_type);

  if (is_midi ())
    {
      impl_->timeline_midi_data_provider_ =
        utils::make_qobject_unique<arrangement::MidiTimelineDataProvider> (this);
      set_midi_providers_active (ActiveMidiEventProviders::Timeline, true);

      {
        add_input_port (
          utils::create_object<dsp::MidiPort> (
            registry (), u8"TP MIDI in", dsp::PortFlow::Input));
        auto * midi_in = &get_midi_in_port ();
        midi_in->set_full_designation_provider (this);
        midi_in->set_symbol (
          utils::Utf8String::from_utf8_encoded_string (midi_in_symbol));

        add_output_port (
          utils::create_object<dsp::MidiPort> (
            registry (), u8"TP MIDI out", dsp::PortFlow::Output));
        auto * midi_out = &get_midi_out_port ();
        midi_out->set_full_designation_provider (this);
        midi_out->set_symbol (u8"track_processor_midi_out");
      }

      /* set up piano roll port */
      if (ENUM_BITSET_TEST (capabilities_, Capabilities::PianoRoll))
        {
          auto piano_roll_ref = utils::create_object<dsp::MidiPort> (
            registry (), u8"TP Piano Roll", dsp::PortFlow::Input);
          add_input_port (piano_roll_ref);
          auto * piano_roll = piano_roll_ref.get_object_as<dsp::MidiPort> ();
          piano_roll->set_full_designation_provider (this);
          piano_roll->set_symbol (u8"track_processor_piano_roll");
        }

      /* hardware MIDI input port - receives events from MidiInputProcessor
       * in the DSP graph. Channel filtering is applied during processing
       * based on the hw_midi_channel_ setting. */
      {
        const auto hw_in = utils::create_object<dsp::MidiPort> (
          registry (), u8"TP HW MIDI in", dsp::PortFlow::Input);
        add_input_port (hw_in);
        auto * hw_in_port = hw_in.get ();
        hw_in_port->set_full_designation_provider (this);
        hw_in_port->set_symbol (
          utils::Utf8String::from_utf8_encoded_string (hw_midi_in_symbol));
      }
    }
  else if (is_audio ())
    {
      impl_->timeline_audio_data_provider_ =
        utils::make_qobject_unique<arrangement::AudioTimelineDataProvider> (
          std::move (audio_render_worker), this);
      const auto init_stereo_out_ports = [&] (bool in) {
        auto port_ref = utils::create_object<dsp::AudioPort> (
          registry (), in ? u8"TP Stereo in" : u8"TP Stereo out",
          in ? dsp::PortFlow::Input : dsp::PortFlow::Output,
          dsp::SpeakerArrangement::stereo ());
        auto * port = port_ref.get_object_as<dsp::AudioPort> ();
        port->set_symbol (
          utils::Utf8String (u8"track_processor_stereo_")
          + (in ? u8"in" : u8"out"));

        if (in)
          {
            add_input_port (port_ref);
          }
        else
          {
            add_output_port (port_ref);
          }
        // custom designation: add_*_port installs the generic provider, so
        // this must come after the add
        port->set_full_designation_provider (this);
      };
      init_stereo_out_ports (true);
      init_stereo_out_ports (false);

      // Initialize audio providers with timeline active by default
      set_audio_providers_active (ActiveAudioProviders::Timeline, true);
    }

  if (ENUM_BITSET_TEST (capabilities_, Capabilities::AudioTrack))
    {
      add_parameter (
        utils::create_object<dsp::ProcessorParameter> (
          registry (), registry (),
          dsp::ProcessorParameter::UniqueId (
            utils::Utf8String::from_utf8_encoded_string (mono_param_id)),
          dsp::ParameterRange::make_toggle (false), u8"TP Mono Toggle"));
      impl_->mono_id_ = get_parameters ().back ().id ();

      add_parameter (
        utils::create_object<dsp::ProcessorParameter> (
          registry (), registry (),
          dsp::ProcessorParameter::UniqueId (
            utils::Utf8String::from_utf8_encoded_string (input_gain_param_id)),
          dsp::ParameterRange (
            dsp::ParameterRange::Type::GainAmplitude, 0.f, 4.f, 0.f, 1.f),
          u8"TP Input Gain"));
      impl_->input_gain_id_ = get_parameters ().back ().id ();

      add_parameter (
        utils::create_object<dsp::ProcessorParameter> (
          registry (), registry (),
          dsp::ProcessorParameter::UniqueId (
            utils::Utf8String::from_utf8_encoded_string (output_gain_param_id)),
          dsp::ParameterRange (
            dsp::ParameterRange::Type::GainAmplitude, 0.f, 4.f, 0.f, 1.f),
          u8"TP Output Gain"));
      impl_->output_gain_id_ = get_parameters ().back ().id ();

      add_parameter (
        utils::create_object<dsp::ProcessorParameter> (
          registry (), registry (),
          dsp::ProcessorParameter::UniqueId (
            utils::Utf8String::from_utf8_encoded_string (monitor_audio_param_id)),
          dsp::ParameterRange::make_enumeration ({ u8"Off", u8"On", u8"Auto" }, 2),
          u8"Monitor mode"));
      impl_->monitor_audio_id_ = get_parameters ().back ().id ();
    }

  if (ENUM_BITSET_TEST (capabilities_, Capabilities::Recording))
    {
      add_parameter (
        utils::create_object<dsp::ProcessorParameter> (
          registry (), registry (),
          dsp::ProcessorParameter::UniqueId (
            utils::Utf8String::from_utf8_encoded_string (recording_param_id)),
          dsp::ParameterRange::make_toggle (false), u8"Track record"));
      impl_->recording_id_ = get_parameters ().back ().id ();
      get_parameters ().back ().get ()->set_automatable (false);
    }

  // generate caches
  set_param_id_caches ();
}

utils::Utf8String
TrackProcessor::get_full_designation_for_port (const dsp::Port &port) const
{
  return utils::Utf8String::from_utf8_encoded_string (
    fmt::format ("{}/{}", track_name_, port.get_label ()));
}

bool
TrackProcessor::is_recording_armed () const
{
  if (!impl_->recording_id_.has_value ())
    return false;
  const auto &param = get_recording_param ();
  return param.range ().isToggled (param.baseValue ());
}

bool
TrackProcessor::is_recording_armed_rt () const noexcept
{
  if (impl_->processing_caches_ == nullptr || !impl_->recording_id_.has_value ())
    return false;
  const auto &param = *impl_->processing_caches_->recording_param_;
  return param.range ().isToggled (param.currentValue ());
}

void
TrackProcessor::set_recording_armed (bool armed)
{
  get_recording_param ().setBaseValue (armed ? 1.f : 0.f);
}

void
init_from (
  TrackProcessor        &obj,
  const TrackProcessor  &other,
  utils::ObjectCloneType clone_type)
{
// TODO
#if 0
  init_from (
    static_cast<dsp::ProcessorBase &> (obj),
    static_cast<const dsp::ProcessorBase &> (other), clone_type);
#endif
}

void
TrackProcessor::set_midi_providers_active (
  ActiveMidiEventProviders event_providers,
  bool                     active)
{
  auto current = impl_->active_midi_event_providers_.load ();
  if (active)
    {
      current = current | event_providers;
    }
  else
    {
      current = current & ~event_providers;
    }
  // Use a local string to avoid the stack-use-after-return issue
  z_debug (
    "Currently active MIDI event providers for {}: {}", get_node_name (),
    magic_enum::enum_flags_name (current));

  // The clip of the clip launcher stops together with its provider.
  if (
    !active
    && ENUM_BITSET_TEST (event_providers, ActiveMidiEventProviders::ClipLauncher))
    {
      impl_->clip_playback_data_provider_->queue_stop_playback (
        ClipQuantizeOption::Immediate);
    }

  impl_->active_midi_event_providers_.store (current);
}

void
TrackProcessor::set_audio_providers_active (
  ActiveAudioProviders audio_providers,
  bool                 active)
{
  auto current = impl_->active_audio_providers_.load ();
  if (active)
    {
      current = current | audio_providers;
    }
  else
    {
      current = current & ~audio_providers;
    }
  // Use a local string to avoid the stack-use-after-return issue
  z_debug (
    "Currently active audio providers for {}: {}", get_node_name (),
    magic_enum::enum_flags_name (current));

  // The clip of the clip launcher stops together with its provider.
  if (
    !active
    && ENUM_BITSET_TEST (audio_providers, ActiveAudioProviders::ClipLauncher))
    {
      impl_->clip_playback_data_provider_->queue_stop_playback (
        ClipQuantizeOption::Immediate);
    }

  impl_->active_audio_providers_.store (current);
}

void
TrackProcessor::set_custom_midi_event_provider (
  MidiEventProviderProcessFunc process_func)
{
  decltype (impl_->custom_midi_event_provider_)::ScopedAccess<
    farbot::ThreadType::nonRealtime>
    custom_event_provider{ impl_->custom_midi_event_provider_ };
  *custom_event_provider = process_func;
}

void
TrackProcessor::set_hw_midi_channel (int channel)
{
  decltype (impl_->hw_midi_channel_)::ScopedAccess<
    farbot::ThreadType::nonRealtime>
    access{ impl_->hw_midi_channel_ };
  *access = channel;
}

void
TrackProcessor::set_track_name (const utils::Utf8String &name)
{
  track_name_ = name;
  set_name (
    utils::Utf8String::from_utf8_encoded_string (
      fmt::format ("{} Processor", name)));
}

void
TrackProcessor::set_enabled (bool enabled)
{
  enabled_.store (enabled, std::memory_order_relaxed);
}

void
TrackProcessor::set_midi_input_channel (std::uint8_t channel)
{
  assert (channel >= 1 && channel <= 16);
  impl_->midi_input_channel_.store (channel, std::memory_order_relaxed);
}

void
TrackProcessor::set_midi_input_passthrough (bool passthrough)
{
  impl_->midi_input_passthrough_.store (passthrough, std::memory_order_relaxed);
}

void
TrackProcessor::set_chord_pads (const dsp::ChordPadTable &table)
{
  assert (ENUM_BITSET_TEST (capabilities_, Capabilities::ChordPads));
  decltype (impl_->chord_pads_)::ScopedAccess<farbot::ThreadType::nonRealtime>
    access{ impl_->chord_pads_ };
  *access = table;
}

dsp::ChordAuditionState &
TrackProcessor::chord_audition_state ()
{
  assert (ENUM_BITSET_TEST (capabilities_, Capabilities::ChordPads));
  return impl_->chord_audition_state_;
}

// ============================================================================
// Getters
// ============================================================================

dsp::ProcessorParameter &
TrackProcessor::get_mono_param () const
{
  return utils::get_typed<dsp::ProcessorParameter> (
    registry (), *impl_->mono_id_);
}

dsp::ProcessorParameter &
TrackProcessor::get_input_gain_param () const
{
  return utils::get_typed<dsp::ProcessorParameter> (
    registry (), *impl_->input_gain_id_);
}

dsp::ProcessorParameter &
TrackProcessor::get_output_gain_param () const
{
  return utils::get_typed<dsp::ProcessorParameter> (
    registry (), *impl_->output_gain_id_);
}

dsp::ProcessorParameter &
TrackProcessor::get_monitor_audio_param () const
{
  return utils::get_typed<dsp::ProcessorParameter> (
    registry (), *impl_->monitor_audio_id_);
}

dsp::ProcessorParameter &
TrackProcessor::get_recording_param () const
{
  assert (ENUM_BITSET_TEST (capabilities_, Capabilities::Recording));
  return utils::get_typed<dsp::ProcessorParameter> (
    registry (), *impl_->recording_id_);
}

arrangement::AudioTimelineDataProvider &
TrackProcessor::timeline_audio_data_provider ()
{
  return *impl_->timeline_audio_data_provider_;
}

arrangement::MidiTimelineDataProvider &
TrackProcessor::timeline_midi_data_provider ()
{
  return *impl_->timeline_midi_data_provider_;
}

ClipPlaybackDataProvider &
TrackProcessor::clip_playback_data_provider ()
{
  return *impl_->clip_playback_data_provider_;
}

// ============================================================================
// handle_recording (Impl static method)
// ============================================================================

void
TrackProcessor::Impl::handle_recording (
  const dsp::graph::ProcessBlockInfo        &time_nfo,
  const dsp::ITransport                     &transport,
  const ProcessingCaches                    &processing_caches,
  dsp::MidiEventBuffer                      &midi_recording_buf,
  const TrackProcessor::RecordingCallbackRT &recording_cb) noexcept
{
  const auto start = time_nfo.transport_position_;
  const auto end = time_nfo.end_position ();

  // The graph (process_chunks_after_splitting_at_loop_points) already
  // splits at loop boundaries, so each process_block call covers a
  // single non-loop-crossing clip. We only handle punch splitting
  // here.

  // split point + nframes pairs
  boost::container::static_vector<std::pair<units::sample_t, units::sample_t>, 3>
    ranges;
  ranges.emplace_back (start, time_nfo.nframes_);

  const auto punch =
    transport.punch_enabled ()
      ? std::optional<std::pair<units::sample_t, units::sample_t>> (
          transport.punch_range_positions ())
      : std::nullopt;

  // Handle punch points
  if (punch.has_value ())
    {
      const bool punch_in_hit = punch->first >= start && punch->first < end;
      if (punch_in_hit)
        {
          // punch in
          ranges.emplace_back (punch->first, end - punch->first);

          // adjust frames of previous split
          ranges[0].second -= ranges[1].second;
        }
      const bool punch_out_hit = punch->second >= start && punch->second < end;
      if (punch_out_hit)
        {
          if (punch_in_hit)
            {
              // add punch out
              ranges.emplace_back (punch->second, end - punch->second);

              // adjust frames of previous split
              ranges[1].second -= ranges[2].second;
            }
          else
            {
              // add punch out
              ranges.emplace_back (punch->second, end - punch->second);

              // adjust frames of previous split
              ranges[0].second -= ranges[1].second;
            }
        }
    }

  // Process recording ranges
  for (const auto &[index, range] : utils::views::enumerate (ranges))
    {
      // skip if same as previous point
      if (index != 0 && range.first == ranges[index - 1].first)
        continue;

      // skip pause ranges (nothing to record)
      if (range.second == units::samples (0))
        continue;

      // skip ranges outside the punch window when punch is enabled
      if (punch.has_value ())
        {
          const auto range_end = range.first + range.second;
          const bool overlaps_punch =
            range.first < punch->second && range_end > punch->first;
          if (!overlaps_punch)
            continue;
        }

      const auto is_midi = processing_caches.hw_midi_in_rt_ != nullptr;
      const auto is_audio = !processing_caches.audio_ins_rt_.empty ();
      if (is_midi)
        {
          midi_recording_buf.clear ();
          const auto time_shift = range.first - start;
          for (const auto &ev : processing_caches.hw_midi_in_rt_->buffer_)
            {
              const auto adjusted_time = ev.time () - time_shift;
              if (
                adjusted_time >= units::samples (0)
                && adjusted_time < range.second)
                {
                  if (
                    midi_recording_buf.size ()
                    < static_cast<size_t> (dsp::MAX_MIDI_EVENTS))
                    {
                      midi_recording_buf.push_back (adjusted_time, ev.data ());
                    }
                }
            }
          recording_cb (
            range.first, transport, &midi_recording_buf, std::nullopt,
            range.second);
        }
      else if (is_audio)
        {
          const auto &out_buf =
            processing_caches.audio_ins_rt_.front ()->buffers ();
          assert (range.first >= start);
          const auto offset =
            time_nfo.buffer_offset_.in<size_t> (units::samples)
            + (range.first - start).in<size_t> (units::samples);
          const auto recording_nframes =
            range.second.in<size_t> (units::samples);
          assert (
            offset + recording_nframes
            <= static_cast<size_t> (out_buf->getNumSamples ()));
          auto * l = out_buf->getWritePointer (0) + offset;
          auto * r =
            (processing_caches.mono_param_->range ().isToggled (
              processing_caches.mono_param_->currentValue ()))
              ? l
              : out_buf->getWritePointer (1) + offset;
          recording_cb (
            range.first, transport, nullptr,
            std::make_pair (
              std::span (l, recording_nframes), std::span (r, recording_nframes)),
            range.second);
        }
    }
}

// ============================================================================
// Private methods
// ============================================================================

void
TrackProcessor::set_param_id_caches ()
{
  for (const auto &param_ref : get_parameters ())
    {
      const auto * param = param_ref.get ();

      const auto &id_str = type_safe::get (param->get_unique_id ()).view ();

      if (id_str == mono_param_id)
        {
          impl_->mono_id_ = param_ref.id ();
        }
      else if (id_str == input_gain_param_id)
        {
          impl_->input_gain_id_ = param_ref.id ();
        }
      else if (id_str == output_gain_param_id)
        {
          impl_->output_gain_id_ = param_ref.id ();
        }
      else if (id_str == monitor_audio_param_id)
        {
          impl_->monitor_audio_id_ = param_ref.id ();
        }
      else if (id_str == recording_param_id)
        {
          impl_->recording_id_ = param_ref.id ();
        }
    }
}

void
TrackProcessor::fill_midi_events (
  const dsp::graph::ProcessBlockInfo &time_nfo,
  const dsp::ITransport              &transport,
  const dsp::TempoMap                &tempo_map,
  dsp::MidiEventBuffer               &midi_events)
{
  const auto active_providers = impl_->active_midi_event_providers_.load ();

  if (ENUM_BITSET_TEST (active_providers, ActiveMidiEventProviders::Timeline))
    {
      impl_->timeline_midi_data_provider_->process_midi_events (
        time_nfo, tempo_map, transport.play_state (), midi_events);
    }
  // A clip that stops after its provider was switched off still needs
  // processing.
  if (
    ENUM_BITSET_TEST (active_providers, ActiveMidiEventProviders::ClipLauncher)
    || !impl_->clip_playback_data_provider_->is_idle ())
    {
      impl_->clip_playback_data_provider_->process_midi_events (
        time_nfo, tempo_map, transport.play_state (), midi_events);
    }
  if (ENUM_BITSET_TEST (active_providers, ActiveMidiEventProviders::Custom))
    {
      decltype (impl_->custom_midi_event_provider_)::ScopedAccess<
        farbot::ThreadType::realtime>
        custom_event_provider{ impl_->custom_midi_event_provider_ };
      if (custom_event_provider->has_value ())
        {
          std::invoke (custom_event_provider->value (), time_nfo, midi_events);
        }
    }
}

void
TrackProcessor::fill_audio_events (
  const dsp::graph::ProcessBlockInfo &time_nfo,
  const dsp::ITransport              &transport,
  const dsp::TempoMap                &tempo_map,
  StereoPortPair                      stereo_ports)
{
  const auto active_providers = impl_->active_audio_providers_.load ();

  if (ENUM_BITSET_TEST (active_providers, ActiveAudioProviders::Timeline))
    {
      impl_->timeline_audio_data_provider_->process_audio_events (
        time_nfo, transport.play_state (), stereo_ports.first,
        stereo_ports.second);
    }
  // A clip that stops after its provider was switched off still needs
  // processing.
  if (
    ENUM_BITSET_TEST (active_providers, ActiveAudioProviders::ClipLauncher)
    || !impl_->clip_playback_data_provider_->is_idle ())
    {
      impl_->clip_playback_data_provider_->process_audio_events (
        time_nfo, tempo_map, transport.play_state (), stereo_ports.first,
        stereo_ports.second);
    }
}

// ============================================================================
// Impl
// ============================================================================

void
TrackProcessor::Impl::rewrite_midi_input_channel (
  dsp::MidiEventBuffer &events) noexcept
{
  if (midi_input_passthrough_.load (std::memory_order_relaxed))
    {
      return;
    }

  // A channel-voice message has a status byte and up to 2 data bytes
  constexpr auto max_channel_voice_message_size = 3uz;
  const auto     channel = static_cast<midi_byte_t> (
    midi_input_channel_.load (std::memory_order_relaxed) - 1);
  midi_input_scratch_.clear ();
  for (const auto &ev : events)
    {
      auto                                                    d = ev.data ();
      std::array<midi_byte_t, max_channel_voice_message_size> raw{};
      if (
        !d.empty () && d[0] < utils::midi::MIDI_SYSTEM_MESSAGE
        && d.size () <= raw.size ())
        {
          // The channel is the low nibble of the status byte
          std::ranges::copy (d, raw.begin ());
          raw[0] = static_cast<midi_byte_t> (
            (raw[0] & utils::midi::MIDI_STATUS_MASK) | channel);
          d = std::span (raw).first (d.size ());
        }
      midi_input_scratch_.push_back (ev.time (), d);
    }
  events.swap (midi_input_scratch_);
}

void
TrackProcessor::Impl::process_chord_pads (
  dsp::MidiEventBuffer               &out_events,
  const dsp::MidiEventBuffer         &in_events,
  const dsp::graph::ProcessBlockInfo &time_nfo) noexcept
{
  chord_audition_state_.process (out_events, time_nfo);

  const decltype (chord_pads_)::ScopedAccess<farbot::ThreadType::realtime> pads{
    chord_pads_
  };
  dsp::expand_chord_pad_notes (
    out_events, in_events, *pads, arrangement::MidiNote::DEFAULT_VELOCITY,
    std::pair{
      time_nfo.buffer_offset_, time_nfo.buffer_offset_ + time_nfo.nframes_ });
}

// ============================================================================
// IProcessable Interface
// ============================================================================

void
TrackProcessor::custom_process_block (
  const dsp::graph::NodeWiring &wiring,
  dsp::graph::ProcessBlockInfo  time_nfo,
  const dsp::ITransport        &transport,
  const dsp::TempoMap          &tempo_map) noexcept
{
  // Output ports are already cleared by ProcessorBase::process_block.

  if (!enabled_.load (std::memory_order_relaxed))
    {
      return;
    }

  // Audio clips
  if (is_audio ())
    {
      const auto &out_buf =
        impl_->processing_caches_->audio_outs_rt_.front ()->buffers ();
      assert (out_buf->getNumChannels () >= 2);
      fill_audio_events (
        time_nfo, transport, tempo_map,
        std::make_pair (
          std::span (out_buf->getWritePointer (0), out_buf->getNumSamples ()),
          std::span (out_buf->getWritePointer (1), out_buf->getNumSamples ())));
    }
  // MIDI clips
  else if (ENUM_BITSET_TEST (capabilities_, Capabilities::PianoRoll))
    {
      fill_midi_events (
        time_nfo, transport, tempo_map,
        impl_->processing_caches_->piano_roll_rt_->buffer_);
    }

  // dequeue piano roll contents into MIDI output port
  if (ENUM_BITSET_TEST (capabilities_, Capabilities::PianoRoll))
    {
      auto &pr = *impl_->processing_caches_->piano_roll_rt_;

      /* append the midi events from piano roll to MIDI out */
      dsp::midi_event::append_in_range (
        impl_->processing_caches_->midi_out_rt_->buffer_, pr.buffer_,
        std::pair{
          time_nfo.buffer_offset_, time_nfo.buffer_offset_ + time_nfo.nframes_ });
    }

  /* add inputs to outputs */
  if (is_audio ())
    {
      const auto &stereo_in = impl_->processing_caches_->audio_ins_rt_[0];
      const auto &stereo_out = impl_->processing_caches_->audio_outs_rt_[0];
      const auto  input_gain = [this] () {
        const auto &input_gain_param = *impl_->processing_caches_->input_gain_;
        return input_gain_param.range ().convertFrom0To1 (
          input_gain_param.currentValue ());
      };
      const auto mono = [this] () {
        const auto &mono_param = *impl_->processing_caches_->mono_param_;
        return mono_param.range ().isToggled (mono_param.currentValue ());
      };

      // Monitor audio from input ports to output if:
      // - this track type doesn't have a monitor param (e.g. MIDI tracks
      // always pass through), or
      // - monitor is explicitly On, or
      // - monitor is Auto and the track is currently armed for recording
      const bool should_monitor = [this] () -> bool {
        if (!impl_->monitor_audio_id_.has_value ())
          return true;
        const auto &param = *impl_->processing_caches_->monitor_audio_;
        const auto  mode = param.range ().template enum_value<MonitorMode> (
          param.currentValue ());
        return mode == MonitorMode::On
               || (mode == MonitorMode::Auto && is_recording_armed_rt ());
      }();

      if (should_monitor)
        {
          const auto &in_buf = stereo_in->buffers ();
          const auto &out_buf = stereo_out->buffers ();

          utils::float_ranges::mix_product (
            { out_buf->getWritePointer (
                0, time_nfo.buffer_offset_.in<int> (units::samples)),
              time_nfo.nframes_.in (units::samples) },
            { in_buf->getReadPointer (
                0, time_nfo.buffer_offset_.in<int> (units::samples)),
              time_nfo.nframes_.in (units::samples) },
            impl_->input_gain_id_ ? input_gain () : 1.f);

          const auto &src_right_buf =
            (impl_->mono_id_ && mono ())
              ? in_buf->getWritePointer (
                  0, time_nfo.buffer_offset_.in<int> (units::samples))
              : in_buf->getWritePointer (
                  1, time_nfo.buffer_offset_.in<int> (units::samples));
          utils::float_ranges::mix_product (
            { out_buf->getWritePointer (
                1, time_nfo.buffer_offset_.in<int> (units::samples)),
              time_nfo.nframes_.in<size_t> (units::samples) },
            { src_right_buf, time_nfo.nframes_.in<size_t> (units::samples) },
            impl_->input_gain_id_ ? input_gain () : 1.f);
        }
    }
  else if (is_midi ())
    {
      auto &midi_in = impl_->processing_caches_->midi_in_rt_->buffer_;
      auto &midi_out = impl_->processing_caches_->midi_out_rt_->buffer_;

      if (ENUM_BITSET_TEST (capabilities_, Capabilities::MidiInputChannel))
        {
          impl_->rewrite_midi_input_channel (midi_in);
        }

      if (ENUM_BITSET_TEST (capabilities_, Capabilities::ChordPads))
        {
          impl_->process_chord_pads (midi_out, midi_in, time_nfo);
        }
      else
        {
          // append data from MIDI input -> MIDI output
          dsp::midi_event::append_in_range (
            midi_out, midi_in,
            std::pair{
              time_nfo.buffer_offset_,
              time_nfo.buffer_offset_ + time_nfo.nframes_ });
        }

      /* filter hw_midi_in by channel, then append to midi_out for
       * playback and leave filtered events in hw_midi_in for recording */
      {
        int ch;
        {
          decltype (impl_->hw_midi_channel_)::ScopedAccess<
            farbot::ThreadType::realtime>
            channel_access{ impl_->hw_midi_channel_ };
          ch = *channel_access;
        }
        auto &hw_events = impl_->processing_caches_->hw_midi_in_rt_->buffer_;
        if (ch > 0 && ch <= 16)
          {
            const auto pass_ch = static_cast<midi_byte_t> (ch - 1);
            hw_events.remove_if ([pass_ch] (const dsp::MidiEventView &ev) {
              const auto d = ev.data ();
              const auto status = d[0];
              if (status >= utils::midi::MIDI_SYSTEM_MESSAGE)
                return false;
              return (status & utils::midi::MIDI_CHANNEL_MASK) != pass_ch;
            });
          }
        dsp::midi_event::append_in_range (
          impl_->processing_caches_->midi_out_rt_->buffer_, hw_events,
          std::pair{
            time_nfo.buffer_offset_,
            time_nfo.buffer_offset_ + time_nfo.nframes_ });
      }

      dsp::midi_event::sort_with_note_off_priority (
        impl_->processing_caches_->midi_out_rt_->buffer_);
    }

  if (
    !transport.has_recording_preroll_frames_remaining ()
    && transport.play_state () == dsp::ITransport::PlayState::Rolling
    && ENUM_BITSET_TEST (capabilities_, Capabilities::Recording)
    && is_recording_armed_rt ())
    {
      Impl::handle_recording (
        time_nfo, transport, *impl_->processing_caches_,
        impl_->recording_events_buf_, impl_->handle_recording_cb_);
    }

  /* apply output gain */
  if (impl_->output_gain_id_.has_value ())
    {
      const auto &output_gain_param = *impl_->processing_caches_->output_gain_;
      const auto  output_gain = output_gain_param.range ().convertFrom0To1 (
        output_gain_param.currentValue ());

      impl_->processing_caches_->audio_outs_rt_.front ()->buffers ()->applyGain (
        time_nfo.buffer_offset_.in<int> (units::samples),
        time_nfo.nframes_.in<int> (units::samples), output_gain);
    }
}

void
TrackProcessor::custom_prepare_for_processing (
  units::sample_rate_t sample_rate,
  units::sample_u32_t  max_block_length)
{
  impl_->processing_caches_ = std::make_unique<Impl::ProcessingCaches> ();
  impl_->clip_playback_data_provider_->set_max_block_length (max_block_length);

  if (is_audio ())
    {
      auto &stereo_in = get_stereo_in_port ();
      impl_->processing_caches_->audio_ins_rt_.push_back (&stereo_in);
      assert (stereo_in.num_channels () > 0);
      auto &stereo_out = get_stereo_out_port ();
      impl_->processing_caches_->audio_outs_rt_.push_back (&stereo_out);
      assert (stereo_out.num_channels () > 0);
    }
  else if (is_midi ())
    {
      impl_->processing_caches_->midi_in_rt_ = &get_midi_in_port ();
      impl_->processing_caches_->midi_out_rt_ = &get_midi_out_port ();
    }

  if (ENUM_BITSET_TEST (capabilities_, Capabilities::PianoRoll))
    {
      impl_->processing_caches_->piano_roll_rt_ = &get_piano_roll_port ();
    }

  if (is_midi ())
    {
      impl_->processing_caches_->hw_midi_in_rt_ = &get_hw_midi_in_port ();
    }

  if (impl_->mono_id_.has_value ())
    {
      impl_->processing_caches_->mono_param_ = &get_mono_param ();
    }
  if (impl_->input_gain_id_.has_value ())
    {
      impl_->processing_caches_->input_gain_ = &get_input_gain_param ();
    }
  if (impl_->output_gain_id_.has_value ())
    {
      impl_->processing_caches_->output_gain_ = &get_output_gain_param ();
    }
  if (impl_->monitor_audio_id_.has_value ())
    {
      impl_->processing_caches_->monitor_audio_ = &get_monitor_audio_param ();
    }
  if (impl_->recording_id_.has_value ())
    {
      impl_->processing_caches_->recording_param_ = &get_recording_param ();
    }

  if (is_midi ())
    {
      impl_->recording_events_buf_.reserve (
        dsp::MidiEventBuffer::kMaxReserveBytes);
    }
}

void
TrackProcessor::custom_release_resources ()
{
  impl_->processing_caches_.reset ();
}

// ============================================================================

void
to_json (nlohmann::json &j, const TrackProcessor &tp)
{
  to_json (j, static_cast<const dsp::ProcessorBase &> (tp));
}

dsp::MidiPort &
TrackProcessor::get_hw_midi_in_port () const
{
  assert (is_midi ());
  auto ports =
    get_all_input_ports () | std::views::transform ([] (const auto &ref) {
      return ref.template get_object_as<dsp::MidiPort> ();
    })
    | utils::views::filter_null;
  auto it = std::ranges::find_if (ports, [] (auto * p) {
    return p->get_symbol () == hw_midi_in_symbol;
  });
  assert (it != ports.end ());
  return **it;
}

dsp::MidiPort &
TrackProcessor::get_piano_roll_port () const
{
  assert (is_midi ());
  auto ports =
    get_all_input_ports () | std::views::transform ([] (const auto &ref) {
      return ref.template get_object_as<dsp::MidiPort> ();
    })
    | utils::views::filter_null;
  auto it = std::ranges::find_if (ports, [] (auto * p) {
    return p->get_symbol () == piano_roll_symbol;
  });
  assert (it != ports.end ());
  return **it;
}

void
from_json (const nlohmann::json &j, TrackProcessor &tp)
{
  from_json (j, static_cast<dsp::ProcessorBase &> (tp));

  tp.set_param_id_caches ();
}
}
