// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>

#include "dsp/graph.h"
#include "dsp/graph_node.h"
#include "dsp/processor_base.h"

namespace zrythm::test_helpers
{

/** An edge of a test graph. */
struct Edge
{
  dsp::graph::IProcessable &source;
  dsp::graph::IProcessable &destination;
  /**
   * @brief The configuration the edge carries.
   *
   * None means the edge carries no configuration. The default member
   * initializer lets an initializer list that omits this field compile
   * without a missing-field warning.
   */
  std::optional<dsp::graph::ConnectionConfig> config = std::nullopt;
};

/** A customization of a test graph that changes nothing. */
struct NoCustomization
{
  void operator() (dsp::graph::Graph &) const { }
};

/**
 * @brief Finalizes a graph with a node for @p processor, its attached ports
 * and its attached modulation inputs, connected as in the processing graph,
 * and with @p extra_edges on top.
 *
 * @p customize receives the graph before it is finalized.
 *
 * A processable reads its sources, ports and parameters from the wiring of
 * its node, so a test that calls process_block() without a scheduler keeps
 * the returned graph alive for as long as it uses the wiring.
 */
template <typename Customize = NoCustomization>
inline dsp::graph::FinalizedGraph
make_processor_graph (
  dsp::ProcessorBase   &processor,
  std::span<const Edge> extra_edges = {},
  Customize             customize = {})
{
  dsp::graph::Graph graph;
  dsp::ProcessorGraphBuilder::add_nodes (graph, processor);
  dsp::ProcessorGraphBuilder::add_connections (graph, processor);
  for (const auto &edge : extra_edges)
    {
      auto * source_node = graph.add_node_for_processable (edge.source);
      auto * destination_node =
        graph.add_node_for_processable (edge.destination);
      graph.connect (*source_node, *destination_node, edge.config);
    }
  customize (graph);
  return std::move (graph).finalize ();
}

/**
 * @brief Finalizes a graph as make_processor_graph() does for @p processor,
 * with an edge from each of @p sources to @p destination on top.
 *
 * @p destination is usually an input port of @p processor that a test feeds
 * from ports of its own.
 */
template <typename... Sources>
  requires (std::derived_from<Sources, dsp::graph::IProcessable> && ...)
dsp::graph::FinalizedGraph
make_processor_graph_with_sources (
  dsp::ProcessorBase       &processor,
  dsp::graph::IProcessable &destination,
  Sources &... sources)
{
  return make_processor_graph (
    processor,
    std::array<Edge, sizeof...(Sources)>{
      Edge{ .source = sources, .destination = destination }
      ...
  });
}

/**
 * @brief Finalizes a graph where @p source feeds @p destination through an
 * edge carrying @p config.
 */
inline dsp::graph::FinalizedGraph
make_graph_with_edge (
  dsp::graph::IProcessable                   &source,
  dsp::graph::IProcessable                   &destination,
  std::optional<dsp::graph::ConnectionConfig> config = std::nullopt)
{
  dsp::graph::Graph graph;
  auto *            source_node = graph.add_node_for_processable (source);
  auto * destination_node = graph.add_node_for_processable (destination);
  graph.connect (*source_node, *destination_node, config);
  return std::move (graph).finalize ();
}

namespace detail
{
inline dsp::graph::GraphNode &
find_node (
  const dsp::graph::FinalizedGraph &graph,
  const dsp::graph::IProcessable   &processable)
{
  const auto it =
    std::ranges::find_if (graph.nodes (), [&processable] (const auto &node) {
      return std::addressof (node->get_processable ())
             == std::addressof (processable);
    });
  if (it == graph.nodes ().end ())
    {
      throw std::runtime_error ("The graph has no node for the processable");
    }
  return **it;
}
}

/**
 * @brief The node of @p processable in @p graph.
 *
 * @throw std::runtime_error If @p graph has no node for @p processable.
 */
inline const dsp::graph::GraphNode &
node_of (
  const dsp::graph::FinalizedGraph &graph,
  const dsp::graph::IProcessable   &processable)
{
  return detail::find_node (graph, processable);
}

/**
 * @brief The node of @p processable in @p graph, to change it.
 *
 * @throw std::runtime_error If @p graph has no node for @p processable.
 */
inline dsp::graph::GraphNode &
node_of (
  dsp::graph::FinalizedGraph     &graph,
  const dsp::graph::IProcessable &processable)
{
  return detail::find_node (graph, processable);
}

/**
 * @brief The wiring of the node of @p processable in @p graph.
 *
 * The reference points into @p graph, which must outlive every use of it.
 *
 * @throw std::runtime_error If @p graph has no node for @p processable.
 */
inline const dsp::graph::NodeWiring &
wiring_of (
  const dsp::graph::FinalizedGraph &graph,
  const dsp::graph::IProcessable   &processable)
{
  return node_of (graph, processable).wiring ();
}

/** A reference into a temporary graph would dangle. */
const dsp::graph::GraphNode &
node_of (const dsp::graph::FinalizedGraph &&, const dsp::graph::IProcessable &) =
  delete;
const dsp::graph::NodeWiring &
wiring_of (
  const dsp::graph::FinalizedGraph &&,
  const dsp::graph::IProcessable &) = delete;

} // namespace zrythm::test_helpers
