// SPDX-FileCopyrightText: © 2019-2021, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <ranges>

#include "dsp/fader.h"
#include "dsp/metronome.h"
#include "engine/control_room.h"
#include "utils/float_ranges.h"
#include "utils/registry_utils.h"

namespace zrythm::engine
{
namespace
{
float
parameter_amplitude (const dsp::ProcessorParameter &parameter)
{
  return parameter.range ().convertFrom0To1 (parameter.baseValue ());
}
} // namespace

ControlRoom::ControlRoom (
  utils::IObjectRegistry &registry,
  juce::AudioSampleBuffer metronome_emphasis_sample,
  juce::AudioSampleBuffer metronome_normal_sample,
  RealtimeFadersProvider  rt_faders_provider,
  QObject *               parent)
    : QObject (parent), registry_ (registry),
      mute_volume_id_ (
        utils::create_object<dsp::ProcessorParameter> (
          registry_,
          registry_,
          dsp::ProcessorParameter::UniqueId{ utils::Utf8String (u8"mute_volume") },
          dsp::ParameterRange{
            dsp::ParameterRange::Type::GainAmplitude, 0.f, 0.5f, 0.f, 0.f },
          utils::Utf8String (u8"Mute"))),
      listen_volume_id_ (
        utils::create_object<dsp::ProcessorParameter> (
          registry_,
          registry_,
          dsp::ProcessorParameter::UniqueId{
            utils::Utf8String (u8"listen_volume") },
          dsp::ParameterRange{
            dsp::ParameterRange::Type::GainAmplitude, 0.5f, 2.0f, 0.f, 1.f },
          utils::Utf8String (u8"Listen"))),
      dim_volume_id_ (
        utils::create_object<dsp::ProcessorParameter> (
          registry_,
          registry_,
          dsp::ProcessorParameter::UniqueId{ utils::Utf8String (u8"dim_volume") },
          dsp::ParameterRange{
            dsp::ParameterRange::Type::GainAmplitude, 0.0f, 0.5f, 0.f, 0.1f },
          utils::Utf8String (u8"Dim"))),
      monitor_fader_ (
        utils::make_qobject_unique<dsp::Fader> (
          registry_,
          dsp::PortType::Audio,
          true,
          false,
          [] () -> utils::Utf8String { return u8"Control Room"; },
          [] (bool fader_solo_status) { return false; })),
      rt_faders_provider_ (std::move (rt_faders_provider))
{
  mute_volume_ = mute_volume_id_.get ();
  listen_volume_ = listen_volume_id_.get ();
  dim_volume_ = dim_volume_id_.get ();

  // Create metronome in constructor body after registries are initialized
  metronome_ = utils::make_qobject_unique<dsp::Metronome> (
    registry_, std::move (metronome_emphasis_sample),
    std::move (metronome_normal_sample), true, 1.0f, this);

  monitor_fader_->set_mute_gain_callback ([this] () {
    return parameter_amplitude (*mute_volume_);
  });
  monitor_fader_->set_preprocess_audio_callback (
    [this] (
      std::pair<std::span<float>, std::span<float>> stereo_bufs,
      const dsp::graph::ProcessBlockInfo           &time_nfo) {
      const float dim_amp = parameter_amplitude (*dim_volume_);

      /* if have listened faders */
      const auto rt_faders = rt_faders_provider_ ();
      const auto is_listened = [] (const auto * fader) {
        return fader->currently_listened_rt ();
      };
      const auto have_listened = std::ranges::any_of (rt_faders, is_listened);
      if (have_listened)
        {
          /* dim signal */
          const auto sub_offset = time_nfo.buffer_offset_.in (units::samples);
          const auto sub_nframes = time_nfo.nframes_.in (units::samples);
          utils::float_ranges::mul_k2 (
            stereo_bufs.first.subspan (sub_offset, sub_nframes), dim_amp);
          utils::float_ranges::mul_k2 (
            stereo_bufs.second.subspan (sub_offset, sub_nframes), dim_amp);

          /* add listened signal */
          const float listen_amp = parameter_amplitude (*listen_volume_);
          for (const auto * f : rt_faders | std::views::filter (is_listened))
            {
              utils::float_ranges::mix_product (
                stereo_bufs.first.subspan (sub_offset, sub_nframes),
                { f->get_stereo_out_port ().buffers ()->getReadPointer (
                    0, time_nfo.buffer_offset_.in<int> (units::samples)),
                  sub_nframes },
                listen_amp);
              utils::float_ranges::mix_product (
                stereo_bufs.second.subspan (sub_offset, sub_nframes),
                { f->get_stereo_out_port ().buffers ()->getReadPointer (
                    1, time_nfo.buffer_offset_.in<int> (units::samples)),
                  sub_nframes },
                listen_amp);
            }
        } /* endif have listened faders */

      /* apply dim if enabled */
      if (dim_output_)
        {
          const auto sub_offset = time_nfo.buffer_offset_.in (units::samples);
          const auto sub_nframes = time_nfo.nframes_.in (units::samples);
          utils::float_ranges::mul_k2 (
            stereo_bufs.first.subspan (sub_offset, sub_nframes), dim_amp);
          utils::float_ranges::mul_k2 (
            stereo_bufs.second.subspan (sub_offset, sub_nframes), dim_amp);
        }
    });
}
}
