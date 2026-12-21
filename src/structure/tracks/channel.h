// SPDX-FileCopyrightText: © 2018-2022, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "dsp/fader.h"
#include "plugins/plugin_group.h"
#include "structure/tracks/channel_send_group.h"
#include "utils/icloneable.h"
#include "utils/object_registry.h"
#include "utils/typed_uuid_reference.h"

namespace zrythm::structure::tracks
{

/**
 * @brief Represents a channel strip on the mixer.
 *
 * The Channel class encapsulates the functionality of a channel strip,
 * including its plugins, fader, sends, and other properties.
 *
 * Channels are owned by Track's and handle the second part of the signal
 * chain when processing a track, where the signal is fed to each Channel
 * subcomponent. (TrackProcessor handles the first part where any track inputs
 * and arranger events are processed).
 *
 * @see ChannelTrack, ProcessableTrack and TrackProcessor.
 */
class Channel : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  Q_PROPERTY (zrythm::dsp::Fader * fader READ fader CONSTANT)
  Q_PROPERTY (zrythm::dsp::AudioPort * audioOutPort READ audioOutPort CONSTANT)
  Q_PROPERTY (zrythm::dsp::MidiPort * midiOut READ getMidiOut CONSTANT)
  Q_PROPERTY (zrythm::plugins::PluginGroup * inserts READ inserts CONSTANT)
  Q_PROPERTY (zrythm::plugins::PluginGroup * midiFx READ midiFx CONSTANT)
  Q_PROPERTY (
    zrythm::plugins::PluginGroup * instruments READ instruments CONSTANT)
  Q_PROPERTY (
    zrythm::structure::tracks::ChannelSendGroup * sends READ sends CONSTANT)
  QML_UNCREATABLE ("")

public:
  using PortType = zrythm::dsp::PortType;
  using Plugin = plugins::Plugin;
  using PluginDescriptor = zrythm::plugins::PluginDescriptor;
  using PluginPtrVariant = plugins::PluginPtrVariant;
  using PluginUuid = Plugin::Uuid;

public:
  /**
   * @param registry The registry of the plugins and sends of the channel
   * and of the ports and parameters of its fader.
   * @param processor_registry The registry that owns the fader of the
   * channel and the faders of its plugin groups. The ports and parameters
   * of those faders are in @p registry.
   * @param name Name of the channel's track. The node name of the channel's
   * fader is this name followed by " Fader", or "Fader" when the name is
   * empty.
   * @param hard_limit_fader_output Whether the fader hard-limits its output.
   */
  explicit Channel (
    utils::IObjectRegistry &registry,
    utils::ObjectRegistry  &processor_registry,
    dsp::PortType           input_signal_type,
    dsp::PortType           output_signal_type,
    utils::Utf8String       name,
    bool                    hard_limit_fader_output,
    QObject *               parent = nullptr);

  // ============================================================================
  // QML Interface
  // ============================================================================

  dsp::Fader * fader () const { return fader_.get (); }

  /**
   * @brief Sets the name of the channel's track.
   *
   * The node name of the channel's fader becomes the new name followed by
   * " Fader", or "Fader" when the name is empty. Main thread only.
   */
  void set_name (const utils::Utf8String &name);

  /** The channel's audio output, or null for a MIDI channel. */
  dsp::AudioPort * audioOutPort () const
  {
    return is_audio () ? &fader_->get_stereo_out_port () : nullptr;
  }
  /** The channel's MIDI output, or null for an audio channel. */
  dsp::MidiPort * getMidiOut () const
  {
    return is_midi () ? &fader_->get_midi_out_port () : nullptr;
  }

  plugins::PluginGroup * midiFx () const { return midi_fx_.get (); }
  plugins::PluginGroup * inserts () const { return inserts_.get (); }
  plugins::PluginGroup * instruments () const { return instruments_.get (); }

  /** The channel's sends, in list order. */
  ChannelSendGroup * sends () const { return sends_.get (); }

  // ============================================================================

  bool is_midi () const { return signal_type_ == PortType::Midi; }
  bool is_audio () const { return signal_type_ == PortType::Audio; }

  /** Whether the channel receives MIDI input (MIDI and instrument tracks). */
  bool has_midi_input () const { return input_signal_type_ == PortType::Midi; }

  /**
   * @brief Returns all existing plugins in the channel.
   */
  std::vector<plugins::PluginUuidReference> get_plugins () const;

  /**
   * @brief Returns the plugin groups holding the channel's plugins, in
   * signal-flow order (MIDI FX, instruments, inserts).
   */
  std::vector<plugins::PluginGroup *> plugin_groups () const;

  /**
   * @brief The processors of the channel's signal chain, in signal-flow
   * order.
   *
   * The three plugin groups are always listed in the order MIDI FX,
   * instruments, inserts. The fader ends the list.
   */
  std::vector<dsp::ProcessorBase *> get_stages () const;

  /**
   * @brief Removes the given plugin.
   *
   * @note If moving the plugin, remember to also move automation tracks for
   * this plugin. This method is not concerned with that.
   */
  plugins::PluginUuidReference remove_plugin (plugins::Plugin::Uuid id);

  friend void init_from (
    Channel               &obj,
    const Channel         &other,
    utils::ObjectCloneType clone_type);

  dsp::Fader &get_fader () const { return *fader_; }

private:
  static constexpr auto kMidiFxKey = "midiFx"sv;
  static constexpr auto kInstrumentsKey = "instruments"sv;
  static constexpr auto kInsertsKey = "inserts"sv;
  static constexpr auto kSendsKey = "sends"sv;
  static constexpr auto kFaderKey = "fader"sv;

  friend void to_json (nlohmann::json &j, const Channel &c);
  friend void from_json (const nlohmann::json &j, Channel &c);

  utils::IObjectRegistry &registry () const { return registry_; }

private:
  utils::IObjectRegistry &registry_;
  utils::ObjectRegistry  &processor_registry_;

  /** Name of the channel's track. Main thread only. */
  utils::Utf8String name_;

  /** Input signal type (MIDI on MIDI and instrument tracks). */
  dsp::PortType input_signal_type_;

  /** Output signal type (audio on instrument, audio and master tracks). */
  dsp::PortType signal_type_;

  bool hard_limit_fader_output_;

  /**
   * The MIDI effect strip on instrument/MIDI tracks.
   *
   * This is processed before the instrument/inserts.
   */
  utils::QObjectUniquePtr<plugins::PluginGroup> midi_fx_;

  /** The instrument plugin, if instrument track. */
  utils::QObjectUniquePtr<plugins::PluginGroup> instruments_;

  /** The channel insert strip. */
  utils::QObjectUniquePtr<plugins::PluginGroup> inserts_;

  /** The channel's sends. */
  utils::QObjectUniquePtr<ChannelSendGroup> sends_;

  /** The channel fader, registered in @ref processor_registry_, which
   * owns it. */
  utils::TypedUuidReference<dsp::Fader> fader_;
};

}; // namespace zrythm::structure::tracks
