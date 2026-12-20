// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cassert>

#include "dsp/graph.h"
#include "structure/tracks/channel.h"

namespace zrythm::structure::tracks
{
/**
 * @brief A helper class to add nodes and standard connections for a channel to
 * a DSP graph.
 */
class ChannelSubgraphBuilder
{
public:
  static void add_nodes (dsp::graph::Graph &graph, Channel &ch);

  /**
   * @brief Adds connections for the nodes already in the graph.
   *
   * This requires add_nodes() to be called beforehand.
   *
   * @note @p track_processor_output must be added to the graph before calling
   * this.
   *
   * @param graph
   * @param ch
   * @param track_processor_output The track processor output that feeds the
   * first stage of the channel (see Channel::get_stages()).
   */
  static void add_connections (
    dsp::graph::Graph     &graph,
    Channel               &ch,
    dsp::PortUuidReference track_processor_output);

  /**
   * @brief Adds a connection to the graph for the given ports.
   *
   * @note Assumes the ports are already added to the graph.
   *
   * @param graph
   * @param src_ref
   * @param dest_ref
   */
  template <dsp::FinalPortSubclass T>
  static void add_connection_for_ports (
    dsp::graph::Graph &graph,
    const T           &src_port,
    const T           &dest_port)
  {
    auto * src = graph.find_node_for_processable (src_port);
    auto * dest = graph.find_node_for_processable (dest_port);
    assert (src);
    assert (dest);
    assert (src != dest && "Cannot connect a port to itself");
    assert (src_port.is_output () && "Source port must be an output port");
    assert (dest_port.is_input () && "Destination port must be an input port");
    graph.connect (*src, *dest);
  }
};
} // namespace zrythm::structure::tracks
