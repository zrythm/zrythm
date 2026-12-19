// SPDX-FileCopyrightText: © 2018-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/midi_port.h"
#include "utils/midi.h"

namespace zrythm::dsp
{
MidiPort::MidiPort (utils::Utf8String label, PortFlow flow)
    : Port (std::move (label), PortType::Midi, flow)
{
}

void
init_from (MidiPort &obj, const MidiPort &other, utils::ObjectCloneType clone_type)
{
  init_from (
    static_cast<Port &> (obj), static_cast<const Port &> (other), clone_type);
}

void
MidiPort::prepare_for_processing_impl (
  units::sample_rate_t sample_rate,
  units::sample_u32_t  max_block_length)
{
  buffer_.reserve (dsp::MidiEventBuffer::kMaxReserveBytes);
}

void
MidiPort::release_resources ()
{
}

void
MidiPort::clear_buffer (std::size_t offset, std::size_t nframes)
{
  buffer_.remove_if ([offset, nframes] (const MidiEventView &ev) {
    return ev.time () >= units::samples (offset)
           && ev.time () < units::samples (offset + nframes);
  });
}

void
MidiPort::process_block (
  const graph::NodeWiring     &wiring,
  dsp::graph::ProcessBlockInfo time_nfo,
  const dsp::ITransport       &transport,
  const dsp::TempoMap         &tempo_map) noexcept
{
  /* Input ports: clear and aggregate from sources. */
  if (flow () == PortFlow::Input)
    {
      buffer_.clear ();

      for (const auto &[src_port, config] : wiring.sources<MidiPort> ())
        {
          if (!config.enabled_)
            continue;

          dsp::midi_event::append_in_range (
            buffer_, src_port->buffer_,
            std::pair{
              time_nfo.buffer_offset_,
              time_nfo.buffer_offset_ + time_nfo.nframes_ });
        }
    }

  /* Sort by time (both input and output). */
  buffer_.sort ([] (const auto &a, const auto &b) {
    return a.time () < b.time ();
  });
}
} // namespace zrythm::dsp
