// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/audio_input_processor.h"
#include "dsp/audio_port.h"
#include "utils/float_ranges.h"
#include "utils/registry_utils.h"

namespace zrythm::dsp
{

AudioInputProcessor::AudioInputProcessor (
  InputDataProvider       provider,
  units::channel_count_t  hw_input_channel_count,
  utils::IObjectRegistry &registry,
  QObject *               parent)
    : ProcessorBase (
        registry,
        utils::Utf8String::from_utf8_encoded_string ("Audio Input Processor"),
        parent),
      provider_ (std::move (provider))
{
  const auto hw_chans = hw_input_channel_count.in<int> (units::channels);
  for (int i = 0; i + 1 < hw_chans; i += 2)
    {
      auto port_ref = utils::create_object<AudioPort> (
        registry,
        utils::Utf8String::from_utf8_encoded_string (
          fmt::format ("Input {}-{}", i + 1, i + 2)),
        PortFlow::Output, SpeakerArrangement::stereo ());
      add_output_port (port_ref);
      port_mappings_.push_back (
        { port_ref.get_object_as<AudioPort> (), i, units::channels (2) });
    }

  for (int i = 0; i < hw_chans; ++i)
    {
      auto port_ref = utils::create_object<AudioPort> (
        registry,
        utils::Utf8String::from_utf8_encoded_string (
          fmt::format ("Input {}", i + 1)),
        PortFlow::Output, SpeakerArrangement::mono ());
      add_output_port (port_ref);
      port_mappings_.push_back (
        { port_ref.get_object_as<AudioPort> (), i, units::channels (1) });
    }
}

void
AudioInputProcessor::custom_process_block (
  const dsp::graph::NodeWiring &wiring,
  dsp::graph::ProcessBlockInfo  time_nfo,
  const dsp::ITransport        &transport,
  const dsp::TempoMap          &tempo_map) noexcept
{
  auto channels = provider_ ();

  if (channels.empty ())
    return;

  const auto nframes = time_nfo.nframes_.in<size_t> (units::samples);
  const auto offset = time_nfo.buffer_offset_.in<int> (units::samples);
  const auto num_channels = static_cast<int> (channels.size ());

  for (const auto &mapping : port_mappings_)
    {
      auto *     buf = mapping.port->buffers ().get ();
      const auto ch_count = mapping.src_channel_count.in<int> (units::channels);
      for (int ch = 0; ch < ch_count; ++ch)
        {
          const int src_ch = mapping.src_channel_start + ch;
          if (src_ch < num_channels && channels[src_ch] != nullptr)
            {
              utils::float_ranges::copy (
                { buf->getWritePointer (ch, offset), nframes },
                { channels[src_ch] + offset, nframes });
            }
        }
    }
}

dsp::AudioPort *
AudioInputProcessor::find_output_port (int first_channel_index, bool stereo)
  const noexcept
{
  const auto target_count = units::channels (stereo ? 2 : 1);
  auto it = std::ranges::find_if (port_mappings_, [=] (const PortMapping &m) {
    return m.src_channel_start == first_channel_index
           && m.src_channel_count == target_count;
  });
  return it != port_mappings_.end () ? it->port : nullptr;
}

}
