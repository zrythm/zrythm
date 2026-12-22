// SPDX-FileCopyrightText: © 2019-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <unordered_map>

#include "dsp/fader.h"
#include "dsp/graph.h"
#include "utils/logger.h"

namespace zrythm::dsp::graph
{

bool
Graph::is_valid () const
{
  // Topological sort using Kahn's algorithm (non-destructive).
  // The queue is seeded from a fresh scan of the current refcounts, so the
  // result holds for the topology as built so far.
  std::unordered_map<GraphNode *, int> remaining;
  remaining.reserve (nodes_.size ());
  std::vector<std::reference_wrapper<GraphNode>> queue;
  queue.reserve (nodes_.size ());
  for (const auto &node : nodes_)
    {
      remaining.emplace (node.get (), node->wiring ().init_refcount_);
      if (node->wiring ().init_refcount_ == 0)
        {
          queue.push_back (*node);
        }
    }

  while (!queue.empty ())
    {
      auto current = queue.back ();
      queue.pop_back ();

      for (const auto &child : current.get ().feeds ())
        {
          if (auto it = remaining.find (&child.get ()); it != remaining.end ())
            {
              --it->second;
              if (it->second == 0)
                {
                  queue.push_back (child);
                }
            }
        }
    }

  return std::ranges::all_of (remaining, [] (const auto &entry) {
    return entry.second == 0;
  });
}

GraphNode *
Graph::add_node_for_processable (IProcessable &processable)
{
  if (
    auto * node_ptr = find_node_for_processable (processable);
    node_ptr != nullptr)
    {
      // don't allow duplicates
      return node_ptr;
    }
  return add_node (std::make_unique<GraphNode> (nodes_.size (), processable));
}

GraphNode *
Graph::add_node (std::unique_ptr<GraphNode> node)
{
  assert (node != nullptr);
  nodes_.emplace_back (std::move (node));
  auto * added = nodes_.back ().get ();
  processable_to_node_.emplace (&added->get_processable (), added);
  return added;
}

GraphNode *
Graph::add_initial_processor ()
{
  initial_processor_ = std::make_unique<InitialProcessor> ();
  return add_node_for_processable (*initial_processor_);
}

void
Graph::connect (
  GraphNode                      &from,
  GraphNode                      &to,
  std::optional<ConnectionConfig> config)
{
  from.connect_to (to, std::move (config));
}

bool
Graph::disconnect (GraphNode &from, GraphNode &to)
{
  const auto feed_removed = from.remove_feed (to);
  const auto depend_removed [[maybe_unused]] = to.remove_depend (from);
  assert (feed_removed == depend_removed);
  return feed_removed;
}

GraphNode *
Graph::find_node_for_processable (const IProcessable &processable) const
{
  auto it = processable_to_node_.find (std::addressof (processable));
  if (it != processable_to_node_.end ())
    {
      return it->second;
    }
  return nullptr;
}

bool
Graph::add_listen_candidate (IProcessable &node, const dsp::Fader &candidate)
{
  auto * graph_node = find_node_for_processable (node);
  auto * candidate_node = find_node_for_processable (candidate);
  if (graph_node == nullptr || candidate_node == nullptr)
    {
      return false;
    }
  graph_node->add_listen_candidate (&candidate, *candidate_node);
  return true;
}

void
Graph::rebuild_processable_index ()
{
  processable_to_node_.clear ();
  processable_to_node_.reserve (nodes_.size ());
  for (const auto &node : nodes_)
    {
      processable_to_node_.emplace (&node->get_processable (), node.get ());
    }
}

FinalizedGraph
Graph::finalize () &&
{
  assert (is_valid ());
  for (const auto &node : nodes_)
    {
      node->build_wiring (*this);
    }
  FinalizedGraph collection;
  collection.graph_nodes_ = std::move (nodes_);
  collection.initial_processor_ = std::move (initial_processor_);
  processable_to_node_.clear ();
  collection.set_initial_and_terminal_nodes ();
  return collection;
}

} // namespace zrythm::dsp::graph
