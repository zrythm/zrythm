// SPDX-FileCopyrightText: © 2018-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <ranges>
#include <utility>
#include <vector>

#include "structure/tracks/channel.h"
#include "utils/logger.h"
#include "utils/serialization.h"
#include "utils/views.h"

namespace zrythm::structure::tracks
{

ChannelMidiPassthroughProcessor::ChannelMidiPassthroughProcessor (
  utils::IObjectRegistry &registry,
  QObject *               parent)
    : dsp::MidiPassthroughProcessor (registry, 1, parent)
{
  set_name (u8"MIDI Passthrough");
}

ChannelAudioPassthroughProcessor::ChannelAudioPassthroughProcessor (
  utils::IObjectRegistry &registry,
  QObject *               parent)
    : dsp::StereoPassthroughProcessor (registry, parent)
{
  set_name (u8"Audio PreFader");
}

Channel::Channel (
  utils::IObjectRegistry &registry,
  dsp::PortType           input_signal_type,
  dsp::PortType           output_signal_type,
  utils::Utf8String       name,
  bool                    hard_limit_fader_output,
  QObject *               parent)
    : QObject (parent), registry_ (registry),
      local_registry_ (utils::make_qobject_unique<utils::ObjectRegistry> (this)),
      name_ (std::move (name)), input_signal_type_ (input_signal_type),
      signal_type_ (output_signal_type),
      hard_limit_fader_output_ (hard_limit_fader_output),
      midi_fx_ (
        utils::make_qobject_unique<plugins::PluginGroup> (
          registry,
          plugins::PluginGroup::DeviceGroupType::MIDI,
          plugins::PluginGroup::ProcessingTypeHint::Serial,
          this)),
      instruments_ (
        utils::make_qobject_unique<plugins::PluginGroup> (
          registry,
          plugins::PluginGroup::DeviceGroupType::Instrument,
          plugins::PluginGroup::ProcessingTypeHint::Serial,
          this)),
      inserts_ (
        utils::make_qobject_unique<plugins::PluginGroup> (
          registry,
          plugins::PluginGroup::DeviceGroupType::Audio,
          plugins::PluginGroup::ProcessingTypeHint::Serial,
          this)),
      sends_ (
        utils::make_qobject_unique<
          ChannelSendGroup> (registry, signal_type_, this)),
      fader_ (
        utils::make_qobject_unique<dsp::Fader> (
          registry,
          signal_type_,
          name_,
          dsp::Fader::Options{
            .hard_limit_output = hard_limit_fader_output_,
            .make_params_automatable = true },
          this))
{

  // The passthrough processors follow the output signal type. Instrument
  // channels additionally get a MIDI event tap between their MIDI FX and
  // instrument, so the post-MIDI-FX stream can be observed without treating
  // that point as a fader stage.
  if (signal_type_ == PortType::Midi)
    {
      midi_prefader_ = utils::make_qobject_unique<
        ChannelMidiPassthroughProcessor> (*local_registry_, this);
      midi_prefader_->set_name (u8"MIDI Pre-Fader");
      midi_postfader_ = utils::make_qobject_unique<
        ChannelMidiPassthroughProcessor> (*local_registry_, this);
      midi_postfader_->set_name (u8"MIDI Post-Fader");
    }
  else if (signal_type_ == PortType::Audio)
    {
      audio_prefader_ = utils::make_qobject_unique<
        ChannelAudioPassthroughProcessor> (*local_registry_, this);
      audio_prefader_->set_name (u8"Audio Pre-Fader");
      audio_postfader_ = utils::make_qobject_unique<
        ChannelAudioPassthroughProcessor> (*local_registry_, this);
      audio_postfader_->set_name (u8"Audio Post-Fader");

      if (input_signal_type_ == PortType::Midi)
        {
          midi_event_tap_ = utils::make_qobject_unique<
            ChannelMidiPassthroughProcessor> (*local_registry_, this);
          midi_event_tap_->set_name (u8"MIDI Event Tap");
        }
    }
}

void
init_from (Channel &obj, const Channel &other, utils::ObjectCloneType clone_type)
{
  if (clone_type == utils::ObjectCloneType::Snapshot)
    {
      // TODO
      // obj.midi_fx_ = other.midi_fx_;
      // obj.inserts_ = other.inserts_;
      // obj.instrument_ = other.instrument_;
      // TODO
      // utils::clone_unique_ptr_container (obj.sends_, other.sends_);
      // obj.fader_ = utils::clone_qobject (*other.fader_, &obj, clone_type);
      // obj.prefader_ = utils::clone_qobject (*other.prefader_, &obj,
      // clone_type);
    }
  else if (clone_type == utils::ObjectCloneType::NewIdentity)
    {
// TODO
#if 0
      const auto clone_from_registry = [] (auto &vec, const auto &other_vec) {
        for (const auto &[index, other_el] : utils::views::enumerate (other_vec))
          {
            if (other_el)
              {
                vec[index] = (other_el->clone_new_identity ());
              }
          }
        };

        clone_from_registry (obj.midi_fx_, other.midi_fx_);
        clone_from_registry (obj.inserts_, other.inserts_);
        if (other.instrument_.has_value ())
        {
          obj.instrument_ = other.instrument_->clone_new_identity ();
        }

        // Rest TODO
        throw std::runtime_error ("not implemented");
#endif
    }
}

void
Channel::set_name (const utils::Utf8String &name)
{
  name_ = name;
  fader_->set_owner_name (name);
}

plugins::PluginUuidReference
Channel::remove_plugin (plugins::Plugin::Uuid id)
{
  std::optional<plugins::PluginUuidReference> ret;

  const auto check_plugin_list = [id, &ret] (auto &container) {
    const auto plugins = container->get_plugins ();
    auto it = std::ranges::find (plugins, id, &plugins::PluginUuidReference::id);
    if (it != plugins.end ())
      {
        ret = container->remove_plugin (it->id ());
      }
  };
  check_plugin_list (midi_fx_);
  check_plugin_list (instruments_);
  check_plugin_list (inserts_);
  assert (ret.has_value ());

  z_debug ("Removing {} from {}", ret.value ().get ()->get_name (), name_);

  return ret.value ();
}

std::vector<plugins::PluginUuidReference>
Channel::get_plugins () const
{
  std::vector<plugins::PluginUuidReference> plugins;
  plugins.append_range (midi_fx_->get_plugins ());
  plugins.append_range (instruments_->get_plugins ());
  plugins.append_range (inserts_->get_plugins ());
  return plugins;
}

std::vector<plugins::PluginGroup *>
Channel::plugin_groups () const
{
  return { midi_fx_.get (), instruments_.get (), inserts_.get () };
}

std::vector<dsp::ProcessorBase *>
Channel::get_builtin_processors () const
{
  std::vector<dsp::ProcessorBase *> processors;
  if (has_midi_event_tap ())
    processors.push_back (&get_midi_event_tap ());
  if (has_midi_pre_fader ())
    processors.push_back (&get_midi_pre_fader ());
  if (is_audio ())
    {
      processors.push_back (&get_audio_pre_fader ());
      processors.push_back (&get_audio_post_fader ());
    }
  if (is_midi ())
    processors.push_back (&get_midi_post_fader ());
  processors.push_back (fader ());
  return processors;
}

std::vector<dsp::ProcessorBase *>
Channel::get_stages () const
{
  const auto plugins_of = [] (const plugins::PluginGroup &group) {
    return group.get_plugins ()
           | std::views::transform (&plugins::PluginUuidReference::get)
           | std::ranges::to<std::vector<dsp::ProcessorBase *>> ();
  };

  std::vector<dsp::ProcessorBase *> stages;
  stages.append_range (plugins_of (*midi_fx_));
  if (has_midi_event_tap ())
    {
      stages.push_back (&get_midi_event_tap ());
    }
  stages.append_range (plugins_of (*instruments_));
  stages.append_range (plugins_of (*inserts_));
  if (has_midi_pre_fader ())
    {
      stages.push_back (&get_midi_pre_fader ());
    }
  if (is_audio ())
    {
      stages.push_back (&get_audio_pre_fader ());
    }
  stages.push_back (fader ());
  if (is_audio ())
    {
      stages.push_back (&get_audio_post_fader ());
    }
  else
    {
      stages.push_back (&get_midi_post_fader ());
    }
  return stages;
}

void
to_json (nlohmann::json &j, const Channel &c)
{
  j[Channel::kMidiFxKey] = *c.midi_fx_;
  j[Channel::kInsertsKey] = *c.inserts_;
  j[Channel::kSendsKey] = *c.sends_;
  j[Channel::kInstrumentsKey] = *c.instruments_;
  j[Channel::kFaderKey] = c.fader_;
}

void
from_json (const nlohmann::json &j, Channel &c)
{
  j.at (Channel::kMidiFxKey).get_to (*c.midi_fx_);
  j.at (Channel::kInstrumentsKey).get_to (*c.instruments_);
  j.at (Channel::kInsertsKey).get_to (*c.inserts_);
  j.at (Channel::kSendsKey).get_to (*c.sends_);
  // TODO:  fader
  // c.prefader_ = utils::make_qobject_unique<Fader> (&c);
  // j.at (Channel::kPrefaderKey).get_to (*c.prefader_);
  // c.fader_ = utils::make_qobject_unique<Fader> (&c);
  j.at (Channel::kFaderKey).get_to (*c.fader_);
}

}
