// SPDX-FileCopyrightText: © 2019-2021, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "dsp/graph_node.h"

namespace zrythm::dsp::graph
{

/**
 * @brief A DSP graph under construction.
 *
 * Nodes and edges are added during construction; is_valid() checks the
 * topology built so far for cycles. finalize() consumes the graph and
 * produces the immutable FinalizedGraph used for processing.
 */
class Graph final
{
public:
  /**
   * Creates a new node, adds it to the graph and returns it.
   *
   * @note This method does not allow duplicates. If a duplicate is attempted to
   * be added, this method will return the existing node without adding a new
   * node.
   */
  GraphNode * add_node_for_processable (IProcessable &node);

  /**
   * @brief Adds an externally constructed node and returns it.
   */
  GraphNode * add_node (std::unique_ptr<GraphNode> node);

  /**
   * @brief Creates, adds and returns the initial processor node.
   */
  GraphNode * add_initial_processor ();

  /**
   * @brief Connects @p from to @p to (@p from feeds @p to).
   *
   * If the edge already exists it is not duplicated; a passed
   * configuration still replaces any configuration previously stored for
   * the edge.
   *
   * @param config Configuration carried by the edge; std::nullopt means the
   * edge carries no configuration and consumers apply their defaults.
   */
  static void connect (
    GraphNode                      &from,
    GraphNode                      &to,
    std::optional<ConnectionConfig> config = std::nullopt);

  /**
   * @brief Removes the edge from @p from to @p to, if any.
   *
   * Severs both endpoints of the edge and drops the configuration it
   * carried.
   *
   * @return Whether an edge was removed.
   */
  static bool disconnect (GraphNode &from, GraphNode &to);

  /**
   * @brief Erases the nodes matching @p predicate.
   *
   * Edges between erased and remaining nodes (and the connection
   * configurations they carry) are severed first.
   *
   * @return Number of nodes erased.
   */
  size_t erase_nodes_if (auto &&predicate)
  {
    std::unordered_set<GraphNode *> to_erase;
    for (const auto &node : nodes_)
      {
        if (predicate (node))
          {
            to_erase.insert (node.get ());
          }
      }
    for (const auto * erased : to_erase)
      {
        for (const auto &feed : erased->feeds ())
          {
            feed.get ().remove_depend (*erased);
          }
        for (const auto &depend : erased->depends ())
          {
            depend.get ().remove_feed (*erased);
          }
      }
    // A fader whose node leaves the graph is no longer scanned by the
    // nodes that listed it
    for (const auto &node : nodes_)
      {
        if (to_erase.contains (node.get ()))
          {
            continue;
          }
        std::erase_if (
          node->listen_candidates_, [&to_erase] (const auto &candidate) {
            return to_erase.contains (candidate.node);
          });
      }
    const auto num_erased =
      std::erase_if (nodes_, [&to_erase] (const auto &node) {
        return to_erase.contains (node.get ());
      });
    if (num_erased > 0)
      {
        rebuild_processable_index ();
      }
    return num_erased;
  }

  /**
   * @brief Checks the topology built so far for cycles.
   *
   * Holds for the graph in its current state; no finalization required.
   *
   * @return Whether valid.
   */
  bool is_valid () const;

  /**
   * @brief Returns the first node added for @p processable, or null if there
   * is none.
   */
  GraphNode * find_node_for_processable (const IProcessable &processable) const;

  /**
   * @brief Makes @p candidate a fader that the node of @p node scans for
   * Listen state.
   *
   * The wiring record of the node of @p node lists @p candidate from the
   * finalization on. A fader whose node leaves the graph is dropped from
   * the lists of the other nodes. A fader that the node lists already stays
   * listed once.
   *
   * @return Whether @p node and @p candidate both have a node in this
   * graph.
   */
  bool add_listen_candidate (IProcessable &node, const dsp::Fader &candidate);

  /**
   * @brief All nodes added so far.
   */
  const std::vector<std::unique_ptr<GraphNode>> &nodes () const
  {
    return nodes_;
  }

  /**
   * @brief Builds the wiring record of every node, computes the derived
   * trigger/terminal node sets and returns the finalized collection.
   *
   * Only the wiring records are written here: complete_wiring() fills the
   * record of the node of its processable.
   *
   * The graph is consumed: it owns no nodes afterwards.
   */
  FinalizedGraph finalize () &&;

private:
  /** Rebuilds the processable-to-node index from the current nodes. */
  void rebuild_processable_index ();

  std::unique_ptr<InitialProcessor>       initial_processor_;
  std::vector<std::unique_ptr<GraphNode>> nodes_;

  /** First node added for each processable. */
  std::unordered_map<const IProcessable *, GraphNode *> processable_to_node_;
};

} // namespace zrythm::dsp::graph
