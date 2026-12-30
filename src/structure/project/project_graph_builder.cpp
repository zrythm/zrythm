// SPDX-FileCopyrightText: © 2019-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <set>

#include "utils/format_qt.h"

#include "dsp/fader.h"
#include "dsp/graph.h"
#include "dsp/metronome.h"
#include "dsp/port.h"
#include "dsp/port_observer.h"
#include "structure/project/project.h"
#include "structure/project/project_graph_builder.h"
#include "structure/tracks/channel_subgraph_builder.h"
#include "utils/registry_utils.h"
#include "utils/variant_helpers.h"

namespace zrythm::structure::project
{

// Extracted to a separate function because MSVC ICEs if used in lambda
static void
process_track_connections (
  structure::tracks::Track * tr,
  dsp::graph::Graph         &graph,
  ProjectGraphBuilder       &self,
  const Project             &project,
  dsp::graph::GraphNode *    initial_processor_node,
  dsp::MidiPanicProcessor   &midi_panic_processor,
  dsp::Fader *               monitor_fader)
{
  /* connect the track processor */
  auto *       track_processor = tr->get_track_processor ();
  auto * const track_processor_node =
    graph.find_node_for_processable (*track_processor);
  assert (track_processor_node);
  dsp::ProcessorGraphBuilder::add_connections (graph, *track_processor);

  // connect initial processor to track processor inputs (or track
  // processor itself if no inputs)
  if (track_processor->get_attached_input_ports ().empty ())
    {
      graph.connect (*initial_processor_node, *track_processor_node);
    }
  else
    {
      for (
        const auto &tp_in_port :
        track_processor->get_attached_input_ports ()
          | std::views::transform (&utils::TypedUuidReference<dsp::Port>::get))
        {
          // MIDI input port goes via MIDI panic
          if (
            tp_in_port->get_symbol ().view ()
            == tracks::TrackProcessor::midi_in_symbol)
            {
              graph.connect (
                *graph.find_node_for_processable (
                  *midi_panic_processor.get_attached_output_ports ()
                     .front ()
                     .get_object_as<dsp::MidiPort> ()),
                *graph.find_node_for_processable (*tp_in_port));
            }
          // other ports go directly via initial processor
          else
            {
              graph.connect (
                *initial_processor_node,
                *graph.find_node_for_processable (*tp_in_port));
            }
        }
    }

  /* connect the track's modulator rack, if it has one: the track processor
   * feeds each member's audio and MIDI inputs, so rack members receive the
   * track's input signals. CV inputs are left for user modulation
   * connections; feeding them from the track processor would create edges
   * that port processing filters out anyway. */
  if (auto * rack = tr->modulators ())
    {
      for (const auto &pl_ref : rack->get_plugins ())
        {
          auto * pl = pl_ref.get ();
          dsp::ProcessorGraphBuilder::add_connections (graph, *pl);
          for (const auto &pl_port_ref : pl->get_attached_input_ports ())
            {
              if (pl_port_ref->type () == dsp::PortType::CV)
                continue;
              auto port_node = graph.find_node_for_processable (*pl_port_ref);
              assert (port_node != nullptr);
              graph.connect (*track_processor_node, *port_node);
            }
        }
    }
}

// The node of the observed port, or null when the port has no node in the
// graph. The port is resolved through the registry: the pointer the
// observer holds to it is stale once the port is deleted
static dsp::graph::GraphNode *
find_observed_port_node (
  const dsp::graph::Graph &graph,
  const dsp::PortObserver &observer)
{
  const auto * port = utils::try_get_typed<dsp::Port> (
    observer.registry (), observer.observed_port_uuid ());
  if (port == nullptr)
    {
      return nullptr;
    }
  return graph.find_node_for_processable (*port);
}

void
ProjectGraphBuilder::build_graph_impl (dsp::graph::Graph &graph)
{
  z_debug ("building graph...");

  /* ========================
   * first add all the nodes
   * ======================== */

  const auto &project = project_;
  const auto &engine = project_->audio_engine_;
  auto *      tracklist = project_->tracklist ();
  auto *      midi_panic_processor = engine->midi_panic_processor ();
  auto *      observation_manager = project->portObservationManager ();

  const auto connect_ports =
    [&] (
      const dsp::FinalPortSubclass auto &src,
      const dsp::FinalPortSubclass auto &dest) {
      tracks::ChannelSubgraphBuilder::add_connection_for_ports (
        graph, src, dest);
    };

  // add metronome processor
  dsp::ProcessorGraphBuilder::add_nodes (graph, *metronome_);

  /* add the monitor fader */
  dsp::ProcessorGraphBuilder::add_nodes (graph, *monitor_fader_);

  /* add the initial processor */
  auto * initial_processor_node = graph.add_initial_processor ();

  // add midi panic processor
  dsp::ProcessorGraphBuilder::add_nodes (graph, *midi_panic_processor);

  /* add the audio input processor */
  if (auto * aip = engine->audio_input_processor ())
    {
      dsp::ProcessorGraphBuilder::add_nodes (graph, *aip);
    }

  /* add the MIDI input processors */
  for (const auto &mip : engine->midi_input_processors () | std::views::values)
    {
      dsp::ProcessorGraphBuilder::add_nodes (graph, *mip);
    }

  /* add the global modulator rack */
  for (const auto &pl_ref : project->modulators ()->get_plugins ())
    {
      dsp::ProcessorGraphBuilder::add_nodes (graph, *pl_ref);
    }

  /* add each track */
  for (const auto &cur_tr : tracklist->collection ()->tracks ())
    {
      auto * tr = cur_tr.get ();

      if (auto * tp = tr->get_track_processor ())
        {
          /* add the track processor */
          dsp::ProcessorGraphBuilder::add_nodes (graph, *tp);
        }

      /* add the track's modulator rack, if it has one */
      if (auto * rack = tr->modulators ())
        {
          for (const auto &pl_ref : rack->get_plugins ())
            {
              dsp::ProcessorGraphBuilder::add_nodes (graph, *pl_ref);
            }
        }

      if (auto * channel = tr->channel ())
        {
          structure::tracks::ChannelSubgraphBuilder::add_nodes (graph, *channel);
        }
    }

  /* add port observers: an observer gets a node only together with the
   * node of its port, since it reads the port on every cycle */
  if (observation_manager != nullptr)
    {
      for (auto * observer : observation_manager->observers ())
        {
          if (find_observed_port_node (graph, *observer) != nullptr)
            {
              dsp::ProcessorGraphBuilder::add_nodes (graph, *observer);
            }
        }
    }

  /* ========================
   * now connect them
   * ======================== */

  // connect metronome processor
  {
    dsp::ProcessorGraphBuilder::add_connections (graph, *metronome_);
    auto  &monitor_in = monitor_fader_->get_stereo_in_port ();
    auto * monitor_in_node = graph.find_node_for_processable (monitor_in);
    auto * metronome_out = metronome_->get_output_audio_port_non_rt ();
    auto * metronome_out_node = graph.find_node_for_processable (*metronome_out);
    graph.connect (*metronome_out_node, *monitor_in_node);
  }

  // connect midi panic processor
  {
    dsp::ProcessorGraphBuilder::add_connections (graph, *midi_panic_processor);
    auto * midi_panic_processor_node =
      graph.find_node_for_processable (*midi_panic_processor);
    graph.connect (*initial_processor_node, *midi_panic_processor_node);
  }

  /* connect the monitor fader */
  dsp::ProcessorGraphBuilder::add_connections (graph, *monitor_fader_);

  /* the monitor fader scans the channel faders of the tracks with an audio
   * output for Listen state */
  for (const auto &cur_tr : tracklist->collection ()->tracks ())
    {
      auto * channel = cur_tr->channel ();
      if (channel != nullptr && channel->is_audio ())
        {
          z_return_if_fail (
            graph.add_listen_candidate (*monitor_fader_, *channel->fader ()));
        }
    }

  /* connect the audio input processor */
  if (auto * aip = engine->audio_input_processor ())
    {
      dsp::ProcessorGraphBuilder::add_connections (graph, *aip);
      auto * aip_node = graph.find_node_for_processable (*aip);
      z_return_if_fail (aip_node);
      graph.connect (*initial_processor_node, *aip_node);
    }

  /* connect the MIDI input processors */
  for (const auto &mip : engine->midi_input_processors () | std::views::values)
    {
      dsp::ProcessorGraphBuilder::add_connections (graph, *mip);
      auto  &mip_out_port = mip->get_output_port ();
      auto * mip_out_node = graph.find_node_for_processable (mip_out_port);
      z_return_if_fail (mip_out_node);
      graph.connect (*initial_processor_node, *mip_out_node);
    }

  /* connect the global modulator rack: every MIDI input processor feeds the
   * members' MIDI inputs, so hardware controllers reach global modulators
   * directly */
  for (const auto &pl_ref : project->modulators ()->get_plugins ())
    {
      auto * pl = pl_ref.get ();
      dsp::ProcessorGraphBuilder::add_connections (graph, *pl);
      for (const auto &in_port_ref : pl->get_attached_input_ports ())
        {
          auto * midi_in = qobject_cast<dsp::MidiPort *> (in_port_ref.get ());
          if (midi_in == nullptr)
            continue;
          auto * midi_in_node = graph.find_node_for_processable (*midi_in);
          assert (midi_in_node != nullptr);
          for (
            const auto &mip :
            engine->midi_input_processors () | std::views::values)
            {
              auto * output_node =
                graph.find_node_for_processable (mip->get_output_port ());
              assert (output_node != nullptr);
              graph.connect (*output_node, *midi_in_node);
            }
        }
    }

  /* connect tracks */
  const auto * master_track = tracklist->singletonTracks ()->masterTrack ();
  for (const auto &cur_tr : tracklist->collection ()->tracks ())
    {
      auto * tr = cur_tr.get ();

      // only processable tracks are part of the graph (essentially every
      // track besides MarkerTrack)
      if (tr->get_track_processor () != nullptr)
        {
          process_track_connections (
            tr, graph, *this, *project, initial_processor_node,
            *midi_panic_processor, monitor_fader_);

          // connect audio input processor to this track, if configured
          const auto &sel_provider = project->audio_input_selection_provider ();
          if (
            tr->input_signal_type () == dsp::PortType::Audio && sel_provider
            && (engine->audio_input_processor () != nullptr))
            {
              if (auto * sel = sel_provider (tr->get_uuid ()))
                {
                  if (!sel->deviceName ().isEmpty ())
                    {
                      if (sel->deviceName () == engine->device_name ())
                        {
                          auto * src_port =
                            engine->audio_input_processor ()->find_output_port (
                              sel->firstChannel (), sel->stereo ());
                          if (src_port != nullptr)
                            {
                              auto * src_node =
                                graph.find_node_for_processable (*src_port);
                              auto * dst_node = graph.find_node_for_processable (
                                tr->get_track_processor ()
                                  ->get_stereo_in_port ());
                              if ((src_node != nullptr) && (dst_node != nullptr))
                                {
                                  graph.connect (*src_node, *dst_node);
                                }
                              else
                                {
                                  z_warning (
                                    "Failed to find graph node for audio input connection (src={}, dst={})",
                                    src_node != nullptr, dst_node != nullptr);
                                }
                            }
                          else
                            {
                              z_warning (
                                "AudioInputProcessor has no output port for channel {} (stereo: {})",
                                sel->firstChannel (), sel->stereo ());
                            }
                        }
                      else
                        {
                          z_debug (
                            "Audio input selection device '{}' does not match current device '{}' for track {}",
                            sel->deviceName (), engine->device_name (),
                            tr->get_uuid ());
                        }
                    }
                }
            }

          // connect MIDI input processor to this track, if configured
          const auto &midi_sel_provider =
            project->midi_input_selection_provider ();
          if (
            tr->input_signal_type () == dsp::PortType::Midi && midi_sel_provider)
            {
              if (auto * sel = midi_sel_provider (tr->get_uuid ()))
                {
                  if (!sel->deviceIdentifier ().isEmpty ())
                    {
                      const auto sel_id = utils::Utf8String::from_qstring (
                        sel->deviceIdentifier ());
                      auto it = engine->midi_input_processors ().find (sel_id);
                      if (it != engine->midi_input_processors ().end ())
                        {
                          auto &src_port = it->second->get_output_port ();
                          auto &dst_port =
                            tr->get_track_processor ()->get_hw_midi_in_port ();
                          auto * src_node =
                            graph.find_node_for_processable (src_port);
                          auto * dst_node =
                            graph.find_node_for_processable (dst_port);
                          if ((src_node != nullptr) && (dst_node != nullptr))
                            {
                              graph.connect (*src_node, *dst_node);
                            }
                        }
                      else
                        {
                          z_debug (
                            "MIDI input processor not found for device '{}' (track {})",
                            sel_id, tr->get_uuid ());
                        }
                    }
                }
            }

          // connect the channel
          if (auto * ch = tr->channel ())
            {
              structure::tracks::ChannelSubgraphBuilder::add_connections (
                graph, *ch,
                tr->get_track_processor ()->get_attached_output_ports ().front ());

              // connect to target track
              auto route_target =
                tracklist->get_track_route_target (tr->get_uuid ());
              if (route_target.has_value ())
                {
                  auto * output_track = route_target.value ().get ();
                  if (output_track->input_signal_type () == dsp::PortType::Audio)
                    {
                      connect_ports (
                        ch->fader ()->get_stereo_out_port (),
                        output_track->get_track_processor ()
                          ->get_stereo_in_port ());
                    }
                  else if (
                    output_track->input_signal_type () == dsp::PortType::Midi)
                    {
                      connect_ports (
                        ch->fader ()->get_midi_out_port (),
                        output_track->get_track_processor ()
                          ->get_midi_in_port ());
                    }
                }

              // Connect master track output to monitor fader input
              if (qobject_cast<structure::tracks::MasterTrack *> (tr) != nullptr)
                {
                  auto &monitor_fader_in = monitor_fader_->get_stereo_in_port ();
                  connect_ports (
                    ch->fader ()->get_stereo_out_port (), monitor_fader_in);
                }
              // Connect all track outputs to master processor:
              // 1. track faders are checked for
              // solo/mute/listen status regardless of whether they are
              // actually part of the final pruned graph
              // 2. outputs are used in meters
              else
                {
                  auto * ch_out_port = graph.find_node_for_processable (*(
                    ch->fader ()->is_audio ()
                      ? static_cast<dsp::graph::IProcessable *> (
                          ch->audioOutPort ())
                      : static_cast<dsp::graph::IProcessable *> (
                          ch->getMidiOut ())));
                  assert (ch_out_port != nullptr);
                  auto * master_track_processor =
                    graph.find_node_for_processable (
                      *master_track->get_track_processor ());
                  assert (master_track_processor != nullptr);
                  graph.connect (*ch_out_port, *master_track_processor);
                }
            }
        }
    }

  // add additional custom connections from the PortConnectionsManager
  {
    const auto &mgr = *project->port_connections_manager_;

    // connections that were skipped with a warning (one-time per connection
    // per session; graph building is main-thread-only)
    static std::set<std::pair<dsp::PortUuid, dsp::PortUuid>> skip_warnings_given;

    const auto warn_once_skipped =
      [] (const PortConnection &conn, std::string_view reason) {
        if (skip_warnings_given.emplace (conn.src_id_, conn.dest_id_).second)
          {
            z_warning (
              "Skipping connection {} -> {}: {}", conn.src_id_, conn.dest_id_,
              reason);
          }
      };

    for (const auto &conn : mgr.connections ())
      {
        auto * src_port_base = utils::try_get_typed<dsp::Port> (
          project->get_registry (), conn->src_id_);
        auto * dest_port_base = utils::try_get_typed<dsp::Port> (
          project->get_registry (), conn->dest_id_);
        if (src_port_base == nullptr || dest_port_base == nullptr)
          {
            warn_once_skipped (*conn, "referenced port does not exist"sv);
            continue;
          }
        // connections to/from detached ports are dormant: the ports (and
        // this connection) revive when the ports are re-attached
        if (src_port_base->detached () || dest_port_base->detached ())
          {
            warn_once_skipped (
              *conn,
              fmt::format (
                "endpoint port '{}' is detached (the connection is dormant)",
                src_port_base->detached ()
                  ? src_port_base->get_full_designation ().view ()
                  : dest_port_base->get_full_designation ().view ()));
            continue;
          }
        // an edge goes from an output port to an input port
        if (!src_port_base->is_output () || !dest_port_base->is_input ())
          {
            warn_once_skipped (
              *conn,
              fmt::format (
                "the source port '{}' is not an output port or the "
                "destination port '{}' is not an input port",
                src_port_base->get_full_designation ().view (),
                dest_port_base->get_full_designation ().view ()));
            continue;
          }
        auto src_port_var =
          convert_to_variant_qobj<dsp::PortPtrVariant> (src_port_base);
        auto dest_port_var =
          convert_to_variant_qobj<dsp::PortPtrVariant> (dest_port_base);
        std::visit (
          [&] (auto &&src_port, auto &&dest_port) {
            using SourcePortT = utils::base_type<decltype (src_port)>;
            using DestPortT = utils::base_type<decltype (dest_port)>;
            if constexpr (std::is_same_v<SourcePortT, DestPortT>)
              {
                auto * src_node = graph.find_node_for_processable (*src_port);
                auto * dest_node = graph.find_node_for_processable (*dest_port);
                if (src_node == nullptr || dest_node == nullptr)
                  {
                    warn_once_skipped (
                      *conn,
                      "endpoint port has no node in the processing graph"sv);
                    return;
                  }
                graph.connect (
                  *src_node, *dest_node,
                  dsp::graph::ConnectionConfig{
                    .multiplier_ = conn->multiplier_,
                    .enabled_ = conn->enabled_,
                    .bipolar_ = conn->bipolar_,
                    .routing_ = conn->audio_bus_channel_routing_ });
              }
            else
              {
                warn_once_skipped (*conn, "the ports have different types"sv);
              }
          },
          src_port_var, dest_port_var);
      }
  }

  // connect port observers to their observed ports
  if (observation_manager != nullptr)
    {
      for (auto * observer : observation_manager->observers ())
        {
          auto * port_node = find_observed_port_node (graph, *observer);
          if (port_node != nullptr)
            {
              auto * observer_node = graph.find_node_for_processable (*observer);
              assert (observer_node != nullptr);
              graph.connect (*port_node, *observer_node);
            }
        }
    }
}

std::optional<utils::RefusalReason>
ProjectGraphBuilder::port_wiring_refusal_reason (
  Project         &project,
  const dsp::Port &src,
  const dsp::Port &dest)
{
  z_debug ("validating for {} to {}", src.get_label (), dest.get_label ());

  ProjectGraphBuilder builder (
    project, project.metronome (), project.monitor_fader ());
  dsp::graph::Graph graph;
  builder.build_graph (graph);

  /* connect the src/dest if not NULL */
  /* this code is only for creating graphs to test if the connection between
   * src->dest is valid */
  const bool success = std::visit (
    [&] (auto &&srcp, auto &&destp) {
      auto * node = graph.find_node_for_processable (*srcp);
      z_return_val_if_fail (node, false);
      auto * node2 = graph.find_node_for_processable (*destp);
      z_return_val_if_fail (node2, false);
      graph.connect (*node, *node2);
      return true;
    },
    convert_to_variant_qobj<dsp::PortPtrVariant> (&src),
    convert_to_variant_qobj<dsp::PortPtrVariant> (&dest));
  if (!success)
    {
      z_info ("failed to connect {} to {}", src.get_label (), dest.get_label ());
      return utils::RefusalReason{
        utils::RefusalKind::InvalidState,
        utils::Utf8String::from_utf8_encoded_string (
          fmt::format (
            "'{}' or '{}' is not part of the processing graph",
            src.get_label (), dest.get_label ()))
      };
    }

  const bool valid = graph.is_valid ();

  z_debug ("valid {}", valid);

  if (!valid)
    {
      return utils::RefusalReason{
        utils::RefusalKind::CyclicRoute,
        utils::Utf8String::from_utf8_encoded_string (
          fmt::format (
            "connecting '{}' to '{}' would close a signal loop",
            src.get_label (), dest.get_label ()))
      };
    }
  return std::nullopt;
}
}
