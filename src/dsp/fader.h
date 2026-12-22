// SPDX-FileCopyrightText: © 2019-2022, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <atomic>

#include "dsp/processor_base.h"
#include "utils/icloneable.h"

namespace zrythm::dsp
{
/**
 * A Fader is a processor that is used for volume controls and pan.
 */
class Fader : public dsp::ProcessorBase
{
  Q_OBJECT
  Q_PROPERTY (
    MidiFaderMode midiMode READ midiMode WRITE setMidiMode NOTIFY midiModeChanged)
  Q_PROPERTY (zrythm::dsp::ProcessorParameter * gain READ gain CONSTANT)
  Q_PROPERTY (zrythm::dsp::ProcessorParameter * balance READ balance CONSTANT)
  Q_PROPERTY (zrythm::dsp::ProcessorParameter * mute READ mute CONSTANT)
  Q_PROPERTY (zrythm::dsp::ProcessorParameter * solo READ solo CONSTANT)
  Q_PROPERTY (zrythm::dsp::ProcessorParameter * listen READ listen CONSTANT)
  Q_PROPERTY (
    zrythm::dsp::ProcessorParameter * monoToggle READ monoToggle CONSTANT)
  Q_PROPERTY (
    zrythm::dsp::ProcessorParameter * swapPhaseToggle READ swapPhaseToggle
      CONSTANT)
  Q_PROPERTY (zrythm::dsp::AudioPort * stereoOutPort READ stereoOutPort CONSTANT)
  QML_ELEMENT
  QML_UNCREATABLE ("")

  struct FaderProcessingCaches
  {
    dsp::ProcessorParameter *     amp_param_{};
    dsp::ProcessorParameter *     balance_param_{};
    dsp::ProcessorParameter *     mute_param_{};
    dsp::ProcessorParameter *     listen_param_{};
    dsp::ProcessorParameter *     mono_compat_enabled_param_{};
    dsp::ProcessorParameter *     swap_phase_param_{};
    std::vector<dsp::AudioPort *> audio_ins_rt_;
    std::vector<dsp::AudioPort *> audio_outs_rt_;
    dsp::MidiPort *               midi_in_rt_{};
    dsp::MidiPort *               midi_out_rt_{};
    dsp::MidiEventBuffer          midi_temp_buf_;
  };

public:
  enum class MidiFaderMode
  {
    /** Multiply velocity of all MIDI note ons. */
    MIDI_FADER_MODE_VEL_MULTIPLIER,

    /** Send CC volume event on change TODO. */
    MIDI_FADER_MODE_CC_VOLUME,
  };
  Q_ENUM (MidiFaderMode)

public:
  /**
   * @brief Callback to get the gain that should be used if the fader is
   * effectively muted.
   */
  using MuteGainCallback = std::function<float ()>;

  /**
   * @brief Callback that changes the output buffers of the fader before
   * gain, pan, etc. are applied.
   *
   * The callback receives the output buffers, the time info of the block,
   * and the faders in the wiring of the node that are scanned for Listen
   * state.
   */
  using PreProcessAudioCallback = std::function<void (
    std::pair<std::span<float>, std::span<float>> stereo_bufs,
    const dsp::graph::ProcessBlockInfo           &time_nfo,
    std::span<const dsp::Fader * const>           listen_candidates)>;

  /** Settings of a fader that do not change after its creation. */
  struct Options
  {
    /** Whether the output is hard-limited (only applies to audio faders). */
    bool hard_limit_output{};

    /** Whether (a subset of) the parameters are automatable. */
    bool make_params_automatable{};
  };

  /**
   * Creates a new fader.
   *
   * @param owner_name Name of the owner of the fader. The node name is the
   * owner name followed by " Fader", or "Fader" when the owner name is empty.
   */
  Fader (
    utils::IObjectRegistry  &registry,
    dsp::PortType            signal_type,
    const utils::Utf8String &owner_name,
    Options                  options,
    QObject *                parent = nullptr);

  // ============================================================================
  // QML Interface
  // ============================================================================

  MidiFaderMode midiMode () const { return midi_mode_.load (); }
  void          setMidiMode (MidiFaderMode mode)
  {
    if (midi_mode_.load () == mode)
      return;

    midi_mode_.store (mode);
    Q_EMIT midiModeChanged (mode);
  }
  Q_SIGNAL void midiModeChanged (MidiFaderMode mode);

  zrythm::dsp::ProcessorParameter * gain () const
  {
    if (amp_id_.has_value ())
      {
        return &get_amp_param ();
      }
    return nullptr;
  }
  zrythm::dsp::ProcessorParameter * balance () const
  {
    if (balance_id_.has_value ())
      {
        return &get_balance_param ();
      }
    return nullptr;
  }
  zrythm::dsp::ProcessorParameter * mute () const
  {
    if (mute_id_.has_value ())
      {
        return &get_mute_param ();
      }
    return nullptr;
  }
  zrythm::dsp::ProcessorParameter * solo () const
  {
    if (solo_id_.has_value ())
      {
        return &get_solo_param ();
      }
    return nullptr;
  }
  zrythm::dsp::ProcessorParameter * listen () const
  {
    if (listen_id_.has_value ())
      {
        return &get_listen_param ();
      }
    return nullptr;
  }
  zrythm::dsp::ProcessorParameter * monoToggle () const
  {
    if (mono_compat_enabled_id_.has_value ())
      {
        return &get_mono_compat_enabled_param ();
      }
    return nullptr;
  }
  zrythm::dsp::ProcessorParameter * swapPhaseToggle () const
  {
    if (swap_phase_id_.has_value ())
      {
        return &get_swap_phase_param ();
      }
    return nullptr;
  }

  // ============================================================================

  /**
   * Returns if the fader is muted.
   */
  bool currently_muted () const
  {
    const auto &mute_param = get_mute_param ();
    return mute_param.range ().isToggled (mute_param.currentValue ());
  }

  /**
   * Returns if the track is soloed.
   */
  [[gnu::hot]] bool currently_soloed () const
  {
    const auto &solo_param = get_solo_param ();
    return solo_param.range ().isToggled (solo_param.currentValue ());
  }

  /**
   * Returns whether the fader is listened.
   */
  bool currently_listened () const
  {
    const auto &listened_param = get_listen_param ();
    return listened_param.range ().isToggled (listened_param.currentValue ());
  }

  /**
   * Gets the fader amplitude (not db)
   */
  float get_current_amp () const
  {
    const auto &amp_param = get_amp_param ();
    return amp_param.range ().convertFrom0To1 (amp_param.currentValue ());
  }

  std::string db_string_getter () const;

  /**
   * @brief Sets the name of the owner of the fader.
   *
   * The node name becomes the owner name followed by " Fader", or "Fader"
   * when the owner name is empty. Main thread only.
   */
  void set_owner_name (const utils::Utf8String &owner_name);

  /**
   * @brief Sets whether the solo state of other faders mutes this fader.
   *
   * While it is set, the fader applies its mute gain. The change takes effect
   * in the next processing cycle.
   */
  void set_muted_by_others_solo (bool muted)
  {
    muted_by_others_solo_.store (muted, std::memory_order_relaxed);
  }

  /** Whether the solo state of other faders mutes this fader. */
  bool muted_by_others_solo () const noexcept
  {
    return muted_by_others_solo_.load (std::memory_order_relaxed);
  }

  void set_mute_gain_callback (MuteGainCallback cb)
  {
    mute_gain_cb_ = std::move (cb);
  }

  void set_preprocess_audio_callback (PreProcessAudioCallback cb)
  {
    preprocess_audio_cb_ = std::move (cb);
  }

  // ============================================================================
  // ProcessorBase Interface
  // ============================================================================

  void custom_prepare_for_processing (
    units::sample_rate_t sample_rate,
    units::sample_u32_t  max_block_length) override;

  void custom_release_resources () override;

  [[gnu::hot]] void custom_process_block (
    const graph::NodeWiring     &wiring,
    dsp::graph::ProcessBlockInfo time_nfo,
    const dsp::ITransport       &transport,
    const dsp::TempoMap         &tempo_map) noexcept override;

  // ============================================================================

  bool is_audio () const { return signal_type_ == dsp::PortType::Audio; }
  bool is_midi () const { return signal_type_ == dsp::PortType::Midi; }

  bool hard_limiting_enabled () const { return hard_limit_output_; }

  friend void
  init_from (Fader &obj, const Fader &other, utils::ObjectCloneType clone_type);

  dsp::ProcessorParameter &get_amp_param () const;
  dsp::ProcessorParameter &get_balance_param () const;
  dsp::ProcessorParameter &get_mute_param () const;
  dsp::ProcessorParameter &get_solo_param () const;
  dsp::ProcessorParameter &get_listen_param () const;
  dsp::ProcessorParameter &get_mono_compat_enabled_param () const;
  dsp::ProcessorParameter &get_swap_phase_param () const;
  dsp::AudioPort          &get_stereo_in_port () const
  {
    if (!is_audio ())
      {
        throw std::runtime_error ("Not an audio fader");
      }
    return *get_all_input_ports ().at (0).get_object_as<dsp::AudioPort> ();
  }
  dsp::AudioPort &get_stereo_out_port () const
  {
    if (!is_audio ())
      {
        throw std::runtime_error ("Not an audio fader");
      }
    return *get_all_output_ports ().at (0).get_object_as<dsp::AudioPort> ();
  }
  /** The stereo output port for audio faders, or nullptr for MIDI faders. */
  dsp::AudioPort * stereoOutPort () const
  {
    return is_audio () ? &get_stereo_out_port () : nullptr;
  }
  dsp::MidiPort &get_midi_in_port () const
  {
    return *get_all_input_ports ().front ().get_object_as<dsp::MidiPort> ();
  }
  dsp::MidiPort &get_midi_out_port () const
  {
    return *get_all_output_ports ().front ().get_object_as<dsp::MidiPort> ();
  }

  bool currently_listened_rt () const noexcept [[clang::nonblocking]]
  {
    const auto &listened_param = processing_caches_->listen_param_;
    return listened_param->range ().isToggled (listened_param->currentValue ());
  }

private:
  static constexpr auto kMidiModeKey = "midiMode"sv;
  friend void           to_json (nlohmann::json &j, const Fader &fader);
  friend void           from_json (const nlohmann::json &j, Fader &fader);

  /**
   * @brief Initializes various parameter caches used during processing.
   *
   * @note This is only needed after construction. Logic that needs to be called
   * on sample rate/buffer size changes must go in prepare_for_processing().
   */
  void init_param_caches ();

  /**
   * @brief Calculates the gain based on the current gain parameter value and
   * on whether the fader is muted.
   *
   * @param effectively_muted The value of effectively_muted_rt() at the start
   * of the processing cycle.
   */
  float calculate_target_gain_rt (bool effectively_muted) const;

  /**
   * @brief Whether the fader applies its mute gain: its own mute is on, or
   * the solo state of other faders mutes it.
   *
   * Audio thread only.
   */
  bool effectively_muted_rt () const noexcept [[clang::nonblocking]]
  {
    const auto * mute_param = processing_caches_->mute_param_;
    return mute_param->range ().isToggled (mute_param->currentValue ())
           || muted_by_others_solo_.load (std::memory_order_relaxed);
  }

private:
  dsp::PortType signal_type_;

  bool hard_limit_output_{};

  /**
   * Value of @ref amp during last processing.
   *
   * Used when processing MIDI faders.
   *
   * TODO
   */
  float last_cc_volume_ = 0.f;

  /**
   * A control port that controls the volume in amplitude (0.0 ~ 1.5)
   */
  std::optional<dsp::ProcessorParameter::Uuid> amp_id_;

  /** A control Port that controls the balance (0.0 ~ 1.0) 0.5 is center. */
  std::optional<dsp::ProcessorParameter::Uuid> balance_id_;

  /**
   * Control port for muting the (channel) fader.
   */
  std::optional<dsp::ProcessorParameter::Uuid> mute_id_;

  /** Soloed or not. */
  std::optional<dsp::ProcessorParameter::Uuid> solo_id_;

  /** Listened or not. */
  std::optional<dsp::ProcessorParameter::Uuid> listen_id_;

  /** Whether mono compatibility switch is enabled. */
  std::optional<dsp::ProcessorParameter::Uuid> mono_compat_enabled_id_;

  /** Swap phase toggle. */
  std::optional<dsp::ProcessorParameter::Uuid> swap_phase_id_;

  std::atomic<MidiFaderMode> midi_mode_{
    MidiFaderMode::MIDI_FADER_MODE_VEL_MULTIPLIER
  };

  /**
   * @brief Current gain to apply after taking into account the gain parameter
   * and mute/listen/dim status.
   *
   * This is used to prevent artifacts when the actual gain quickly changes
   * (such as when muting/unmuting the fader).
   */
  juce::SmoothedValue<float> current_gain_{ 0.f };

  /** Written by set_muted_by_others_solo(), read once per processing cycle. */
  std::atomic<bool> muted_by_others_solo_{ false };

  std::optional<PreProcessAudioCallback> preprocess_audio_cb_;

  MuteGainCallback mute_gain_cb_ = [] () { return 0.f; };

  // Processor caches
  std::unique_ptr<FaderProcessingCaches> processing_caches_;
};
}
