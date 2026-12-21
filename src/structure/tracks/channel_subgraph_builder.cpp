// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstddef>
#include <iterator>
#include <ranges>
#include <vector>

#include "dsp/audio_port.h"
#include "dsp/cv_port.h"
#include "dsp/graph.h"
#include "dsp/graph_node.h"
#include "dsp/midi_port.h"
#include "dsp/port.h"
#include "dsp/processor_base.h"
#include "structure/tracks/channel_subgraph_builder.h"
#include "utils/logger.h"
#include "utils/traits.h"
#include "utils/views.h"

namespace zrythm::structure::tracks
{

namespace
{
/** Only main-bus audio ports take part in automatic chain wiring; sidechain
 * buses are connected explicitly by the user. */
const auto is_main_bus_audio_port = [] (const dsp::AudioPort * port) {
  return port->purpose () == dsp::AudioPort::Purpose::Main;
};

/**
 * @brief Connects the outputs of one stage of a channel to the inputs of the
 * next stage.
 *
 * Main-bus audio outputs go to main-bus audio inputs: a single output goes to
 * every input, several outputs go to the first input when that is the only
 * one, and otherwise outputs and inputs connect in pairs. The first MIDI
 * output goes to every MIDI input. CV ports connect in pairs. When no ports
 * connect, @p dest gets an edge from @p source that only orders the two
 * stages.
 *
 * @param graph The graph that receives the connections and the ordering edge.
 * @param source_outputs The output ports that feed @p dest.
 * @param source The start of the ordering edge.
 * @param dest The stage whose inputs receive the outputs.
 */
void
connect_stage (
  dsp::graph::Graph                          &graph,
  utils::RangeOf<dsp::PortUuidReference> auto source_outputs,
  const dsp::graph::IProcessable             &source,
  dsp::ProcessorBase                         &dest)
{
  using utils::views::qobject_cast_and_filter;
  const auto port_pointers_of =
    [] (utils::RangeOf<dsp::PortUuidReference> auto &&port_refs) {
      return port_refs | std::views::transform (&dsp::PortUuidReference::get)
             | std::ranges::to<std::vector> ();
    };
  const auto midi_ports_of = [] (const auto &ports) {
    return ports | qobject_cast_and_filter<dsp::MidiPort>
           | std::ranges::to<std::vector> ();
  };
  const auto main_audio_ports_of = [] (const auto &ports) {
    return ports | qobject_cast_and_filter<dsp::AudioPort>
           | std::views::filter (is_main_bus_audio_port)
           | std::ranges::to<std::vector> ();
  };
  const auto cv_ports_of = [] (const auto &ports) {
    return ports | qobject_cast_and_filter<dsp::CVPort>
           | std::ranges::to<std::vector> ();
  };

  const auto source_ports = port_pointers_of (source_outputs);
  const auto source_midi_outs = midi_ports_of (source_ports);
  const auto source_audio_outs = main_audio_ports_of (source_ports);
  const auto source_cv_outs = cv_ports_of (source_ports);
  const auto dest_ports = port_pointers_of (dest.get_attached_input_ports ());
  const auto dest_midi_ins = midi_ports_of (dest_ports);
  const auto dest_audio_ins = main_audio_ports_of (dest_ports);
  const auto dest_cv_ins = cv_ports_of (dest_ports);

  std::size_t num_connections = 0;
  const auto  connect =
    [&num_connections, &graph] (const auto &from, const auto &to) {
      ChannelSubgraphBuilder::add_connection_for_ports (graph, from, to);
      ++num_connections;
    };

  const auto num_source_audio = source_audio_outs.size ();
  const auto num_dest_audio = dest_audio_ins.size ();
  if (num_source_audio > 0 && num_dest_audio > 0)
    {
      if (num_source_audio == 1)
        {
          for (const auto * in : dest_audio_ins)
            {
              connect (*source_audio_outs.front (), *in);
            }
        }
      else if (num_dest_audio == 1)
        {
          connect (*source_audio_outs.front (), *dest_audio_ins.front ());
        }
      else
        {
          for (
            const auto &[out, in] :
            std::views::zip (source_audio_outs, dest_audio_ins))
            {
              connect (*out, *in);
            }
        }
    }

  if (!source_midi_outs.empty ())
    {
      for (const auto * in : dest_midi_ins)
        {
          connect (*source_midi_outs.front (), *in);
        }
    }

  for (const auto &[out, in] : std::views::zip (source_cv_outs, dest_cv_ins))
    {
      connect (*out, *in);
    }

  if (num_connections == 0)
    {
      graph.connect (
        *graph.find_node_for_processable (source),
        *graph.find_node_for_processable (dest));
    }
}
} // namespace

void
ChannelSubgraphBuilder::add_nodes (dsp::graph::Graph &graph, Channel &ch)
{
  // the stages of the channel: its plugins and its fader
  for (auto * stage : ch.get_stages ())
    {
      dsp::ProcessorGraphBuilder::add_nodes (graph, *stage);
    }

  // sends
  for (const auto &send_ref : ch.sends ()->get_sends ())
    {
      dsp::ProcessorGraphBuilder::add_nodes (graph, *send_ref);
    }
}

void
ChannelSubgraphBuilder::add_connections (
  dsp::graph::Graph     &graph,
  Channel               &ch,
  dsp::PortUuidReference track_processor_output)
{
  if (
    graph.find_node_for_processable (*track_processor_output.get ()) == nullptr)
    {
      throw std::invalid_argument (
        "Track processor outputs must be added to the graph before calling this");
    }

  const auto connect_ports =
    [&] (
      const dsp::FinalPortSubclass auto &src,
      const dsp::FinalPortSubclass auto &dest) {
      add_connection_for_ports (graph, src, dest);
    };

  // The connections inside each stage
  const auto stages = ch.get_stages ();
  for (auto * stage : stages)
    {
      dsp::ProcessorGraphBuilder::add_connections (graph, *stage);
    }

  // The track processor output feeds the first stage, and each stage feeds
  // the next one
  connect_stage (
    graph, std::views::single (track_processor_output),
    *track_processor_output.get (), *stages.front ());
  if (stages.size () > 1)
    {
      for (
        const auto i : std::views::iota (std::size_t{ 0 }, stages.size () - 1))
        {
          connect_stage (
            graph, stages[i]->get_attached_output_ports (), *stages[i],
            *stages[i + 1]);
        }
    }

  // A pre-fader send reads what feeds the fader: the stage before it, or
  // the track processor output when the fader is the first stage
  const auto * pre_fader_source =
    stages.size () > 1 ? *std::ranges::prev (stages.end (), 2) : nullptr;
  const auto connect_pre_fader_send = [&] (dsp::ProcessorBase &send) {
    if (pre_fader_source != nullptr)
      {
        connect_stage (
          graph, pre_fader_source->get_attached_output_ports (),
          *pre_fader_source, send);
      }
    else
      {
        connect_stage (
          graph, std::views::single (track_processor_output),
          *track_processor_output.get (), send);
      }
  };

  // connect sends
  auto * fader = ch.fader ();
  for (const auto &send_ref : ch.sends ()->get_sends ())
    {
      auto * send = send_ref.get ();
      dsp::ProcessorGraphBuilder::add_connections (graph, *send);

      // connect the tap point output to the send input
      if (send->is_prefader ())
        {
          connect_pre_fader_send (*send);
        }
      else if (send->is_midi ())
        {
          connect_ports (fader->get_midi_out_port (), send->get_midi_in_port ());
        }
      else if (send->is_audio ())
        {
          connect_ports (
            fader->get_stereo_out_port (), send->get_stereo_in_port ());
        }

      // connect send output to destination port (if set)
      if (send->is_midi ())
        {
          if (auto dest = send->destination_port ())
            {
              if (auto * dest_port = dest->get_object_as<dsp::MidiPort> ())
                {
                  connect_ports (send->get_midi_out_port (), *dest_port);
                }
              else
                {
                  z_warning (
                    "Send destination port not found; skipping connection");
                }
            }
        }
      else if (send->is_audio ())
        {
          if (auto dest = send->destination_port ())
            {
              if (auto * dest_port = dest->get_object_as<dsp::AudioPort> ())
                {
                  connect_ports (send->get_stereo_out_port (), *dest_port);
                }
              else
                {
                  z_warning (
                    "Send destination port not found; skipping connection");
                }
            }
        }
    }
}
}
