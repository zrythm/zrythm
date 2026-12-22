// SPDX-FileCopyrightText: © 2019-2021, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense
/*
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 * ---
 *
 * Copyright (C) 2017, 2019 Robin Gareus <robin@gareus.org>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * ---
 */

#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "dsp/audio_bus_channel_routing.h"
#include "dsp/itransport.h"
#include "dsp/port_fwd.h"
#include "dsp/tempo_map.h"
#include "utils/units.h"

#include <QObject>

namespace zrythm::utils
{
class Utf8String;
}

namespace zrythm::dsp
{
class Fader;
class ProcessorBase;
class ProcessorParameter;
}

namespace zrythm::dsp::graph
{
class ForkJoinExecutor;
class Graph;
class GraphNode;

/**
 * @brief Processing-relevant configuration of a connection between two ports.
 *
 * Carried by graph edges at build time and recorded in the wiring of the
 * destination node for processing. The default-constructed configuration is
 * the unity/derived configuration used for automatic wiring (edges without a
 * user connection).
 */
struct ConnectionConfig
{
  /** Gain applied to the source's contribution (0 to 1). */
  float multiplier_ = 1.f;

  /** Whether the source's contribution is applied at all. */
  bool enabled_ = true;

  /**
   * @brief Whether CV modulation from the source is applied in bipolar
   * fashion ([-1, 1] around the base value) rather than unipolar.
   */
  bool bipolar_ = false;

  /**
   * @brief How the source port's channels feed the destination port's
   * channels (audio only; derived from the two speaker arrangements unless
   * the connection has an explicit channel matrix).
   */
  AudioBusChannelRouting routing_{};

  friend bool
  operator== (const ConnectionConfig &, const ConnectionConfig &) = default;
};

/** A port that feeds a node, with the configuration of the edge. */
template <typename PortT> struct PortSource
{
  PortT *          port;
  ConnectionConfig config;
};

/**
 * @brief What the edges of a graph imply for one node.
 *
 * A node is its processable plus this record, so a processable can be in
 * two generations with a different record in each.
 *
 * The sources, ports and parameters are fixed when the graph is finalized.
 * The latencies are written by FinalizedGraph::update_latencies(), before
 * the generation is published. The reference count and the parameter
 * changes change in every processing cycle.
 */
class NodeWiring
{
public:
  NodeWiring () = default;
  /** A record is neither copied nor moved: copy_from() makes the record
   * of a copy of a graph. */
  NodeWiring (const NodeWiring &) = delete;
  NodeWiring &operator= (const NodeWiring &) = delete;
  NodeWiring (NodeWiring &&) = delete;
  NodeWiring &operator= (NodeWiring &&) = delete;

  /**
   * @brief An input port of the node's processor, with the wiring of the
   * node of that port.
   *
   * The sources of the port are in that wiring.
   */
  struct Input
  {
    dsp::PortPtrVariant port;
    const NodeWiring *  wiring;
  };

  /** A parameter of the node's processor. */
  struct Parameter
  {
    /**
     * @brief Null when the reference of the processor to the parameter does
     * not resolve. The entry then only keeps the position.
     */
    dsp::ProcessorParameter * parameter;
    /**
     * @brief The wiring of the node of the parameter's modulation input
     * port.
     *
     * Null when that port has no node in the graph, which is the case while
     * the port is detached.
     */
    const NodeWiring * modulation_input;
  };

  /** A parameter of the node's processor whose value changed in a cycle. */
  struct ParameterChange
  {
    /** The position of the parameter in parameters(). */
    size_t index{};
    /** The modulated value of the parameter in that cycle. */
    float                     modulated_value{};
    dsp::ProcessorParameter * param{};
  };

  /**
   * @brief The ports that feed this node.
   *
   * Only an input port has sources.
   */
  template <typename PortT>
  std::span<const PortSource<PortT>>
  sources () const noexcept [[clang::nonblocking]];

  /** The input ports of this node. Only a processor has input ports. */
  std::span<const Input> inputs () const noexcept [[clang::nonblocking]]
  {
    return inputs_;
  }

  /** The output ports of this node. Only a processor has output ports. */
  std::span<const dsp::PortPtrVariant>
  outputs () const noexcept [[clang::nonblocking]]
  {
    return outputs_;
  }

  /** The parameters of this node. Only a processor has parameters. */
  std::span<const Parameter> parameters () const noexcept [[clang::nonblocking]]
  {
    return parameters_;
  }

  /**
   * @brief The parameters of this node whose values changed in the current
   * processing cycle.
   *
   * The processor of the node fills the list while process_block() runs
   * and clears it before process_block() returns.
   */
  std::span<const ParameterChange>
  parameter_changes () const noexcept [[clang::nonblocking]]
  {
    return parameter_changes_;
  }

  /**
   * @brief The faders the processor of this node scans for Listen state.
   *
   * Empty unless the builder of the graph listed candidates for this node
   * (see @ref Graph::add_listen_candidate()).
   */
  std::span<const dsp::Fader * const>
  listen_candidates () const noexcept [[clang::nonblocking]]
  {
    return listen_candidates_;
  }

  /**
   * @brief The sources of the input port @p port.
   *
   * Empty when @p port does not feed this node.
   */
  template <typename PortT>
  std::span<const PortSource<PortT>>
  input_sources (const PortT &port) const noexcept [[clang::nonblocking]];

  /**
   * @name Building the record
   *
   * These run while the graph is finalized. The sources, ports and
   * parameters do not change after that.
   * @{
   */

  /** Adds a port that feeds this node. */
  template <typename PortT>
  void add_source (PortT * port, ConnectionConfig config);

  /** Adds an input port of this node. */
  void add_input (dsp::PortPtrVariant port, const NodeWiring * wiring)
  {
    inputs_.push_back ({ port, wiring });
  }

  /** Adds an output port of this node. */
  void add_output (dsp::PortPtrVariant port) { outputs_.push_back (port); }

  /**
   * @brief Adds a parameter of this node.
   *
   * @param parameter The parameter, or null when the reference of the
   * processor to it does not resolve.
   * @param modulation_input The wiring of the node of the parameter's
   * modulation input port, or null if that port has no node in the graph.
   */
  void add_parameter (
    dsp::ProcessorParameter * parameter,
    const NodeWiring *        modulation_input)
  {
    parameters_.push_back ({ parameter, modulation_input });
  }

  /** Adds a fader the processor of this node scans for Listen state. */
  void add_listen_candidate (const dsp::Fader * fader)
  {
    listen_candidates_.push_back (fader);
  }

  /**
   * @brief Reserves the parameter changes for @p count parameters.
   *
   * A change of each of these parameters in one cycle then does not
   * allocate.
   */
  void reserve_parameter_changes (size_t count)
  {
    parameter_changes_.reserve (count);
  }

  /**
   * @brief Makes this record a copy of @p other, for a copy of a graph.
   *
   * The ports and the parameters stay the ones of the processables. A
   * record of the graph of @p other becomes the record that @p record_of
   * gives for it: the wiring of an input port and the modulation input of
   * a parameter then point into the copy. The latencies and the listen
   * candidates are copied as they are. The reference count is left alone:
   * it counts the incoming edges,
   * which GraphNode::connect_to() adds to the copied node. The parameter
   * changes are not copied: the list of the copy is empty and reserved for
   * the same number of parameters.
   *
   * @param other The record to copy.
   * @param record_of Gives the record of the copy for a record of the
   * graph of @p other, and null for null.
   */
  void copy_from (const NodeWiring &other, const auto &record_of)
  {
    audio_sources_ = other.audio_sources_;
    cv_sources_ = other.cv_sources_;
    midi_sources_ = other.midi_sources_;
    outputs_ = other.outputs_;
    playback_latency_ = other.playback_latency_;
    capture_latency_ = other.capture_latency_;
    route_playback_latency_ = other.route_playback_latency_;

    inputs_.clear ();
    inputs_.reserve (other.inputs_.size ());
    for (const auto &input : other.inputs_)
      {
        inputs_.push_back ({ input.port, record_of (input.wiring) });
      }
    parameters_.clear ();
    parameters_.reserve (other.parameters_.size ());
    for (const auto &parameter : other.parameters_)
      {
        parameters_.push_back (
          { parameter.parameter, record_of (parameter.modulation_input) });
      }
    listen_candidates_ = other.listen_candidates_;
    parameter_changes_.clear ();
    parameter_changes_.reserve (parameters_.size ());
  }

  /** @} */

  /**
   * @brief Incoming node count.
   *
   * Mutable: the scheduler counts it down and resets it in every cycle
   * through a const reference.
   */
  mutable std::atomic<int> refcount_{ 0 };

  /** Initial incoming node count. */
  int init_refcount_{};

  /**
   * @brief The playback latency of the node, in samples.
   *
   * @see Page 116 of "The Ardour DAW - Latency Compensation and
   * Anywhere-to-Anywhere Signal Routing Systems".
   */
  units::sample_u32_t playback_latency_{};

  // TODO
  /**
   * @brief The capture latency of the node, in samples.
   *
   * @see Page 116 of "The Ardour DAW - Latency Compensation and
   * Anywhere-to-Anywhere Signal Routing Systems".
   */
  units::sample_u32_t capture_latency_{};

  /** The route's playback latency so far. */
  units::sample_u32_t route_playback_latency_{};

private:
  friend class ::zrythm::dsp::ProcessorBase;

  /**
   * @name Processing
   *
   * Audio thread only.
   * @{
   */

  /** Adds a parameter change of the current cycle. */
  void add_parameter_change (const ParameterChange &change) const noexcept
    [[clang::nonblocking]]
  {
    parameter_changes_.push_back (change);
  }

  /** Clears the parameter changes of the current cycle. */
  void clear_parameter_changes () const noexcept [[clang::nonblocking]]
  {
    parameter_changes_.clear ();
  }

  /** @} */

  std::vector<PortSource<dsp::AudioPort>> audio_sources_;
  std::vector<PortSource<dsp::CVPort>>    cv_sources_;
  std::vector<PortSource<dsp::MidiPort>>  midi_sources_;
  std::vector<Input>                      inputs_;
  std::vector<dsp::PortPtrVariant>        outputs_;
  std::vector<Parameter>                  parameters_;

  std::vector<const dsp::Fader *> listen_candidates_;

  /**
   * @brief The parameter changes of the current processing cycle.
   *
   * Mutable: the processor of the node fills it through a const reference
   * on the audio thread. Its capacity is reserved when the record is built
   * or copied.
   */
  mutable std::vector<ParameterChange> parameter_changes_;
};

template <typename PortT>
void
NodeWiring::add_source (PortT * port, ConnectionConfig config)
{
  static_assert (dsp::FinalPortSubclass<PortT>);
  if constexpr (std::is_same_v<PortT, dsp::AudioPort>)
    {
      audio_sources_.push_back ({ port, config });
    }
  else if constexpr (std::is_same_v<PortT, dsp::CVPort>)
    {
      cv_sources_.push_back ({ port, config });
    }
  else
    {
      midi_sources_.push_back ({ port, config });
    }
}

template <typename PortT>
std::span<const PortSource<PortT>>
NodeWiring::sources () const noexcept [[clang::nonblocking]]
{
  static_assert (dsp::FinalPortSubclass<PortT>);
  if constexpr (std::is_same_v<PortT, dsp::AudioPort>)
    {
      return audio_sources_;
    }
  else if constexpr (std::is_same_v<PortT, dsp::CVPort>)
    {
      return cv_sources_;
    }
  else
    {
      return midi_sources_;
    }
}

template <typename PortT>
std::span<const PortSource<PortT>>
NodeWiring::input_sources (const PortT &port) const noexcept
  [[clang::nonblocking]]
{
  const auto it = std::ranges::find_if (inputs_, [&port] (const Input &input) {
    const auto * input_port = std::get_if<PortT *> (&input.port);
    return input_port != nullptr && *input_port == std::addressof (port);
  });
  return it != inputs_.end () && it->wiring != nullptr
           ? it->wiring->template sources<PortT> ()
           : std::span<const PortSource<PortT>>{};
}

/**
 * Common struct to pass around during processing to avoid repeating the data in
 * function arguments.
 */
struct ProcessBlockInfo
{
public:
  void print () const;

  static constexpr ProcessBlockInfo from_position_and_nframes (
    units::sample_u64_t transport_position,
    units::sample_u32_t nframes)
  {
    return {
      .transport_position_ = transport_position,
      .buffer_offset_ = units::samples (0),
      .nframes_ = nframes
    };
  }

  [[gnu::hot]] constexpr units::sample_u64_t end_position () const noexcept
  {
    return transport_position_ + nframes_;
  }

public:
  /** Transport (timeline) position at the start of this chunk (already taking
   * into account the offset). */
  units::sample_u64_t transport_position_;

  /** Offset in the current processing cycle's audio buffer, between 0 and the
   * number of frames in AudioEngine.block_length. */
  units::sample_u32_t buffer_offset_;

  /**
   * Number of frames to process in this call, starting from the offset.
   */
  units::sample_u32_t nframes_;

  /**
   * @brief Fork-join executor for intra-node parallel processing, or nullptr
   * if unavailable.
   *
   * Set by the GraphScheduler at the start of each cycle. Processables may
   * use it to run parallel sub-tasks that must complete before their process
   * call returns (e.g. per-voice rendering); it is only meaningful during
   * the process call.
   */
  ForkJoinExecutor * fork_join_executor_ = nullptr;
};

/**
 * @brief Interface for objects that can be processed in the DSP graph.
 *
 * The IProcessable interface defines the basic functionality required for
 * objects that can be processed as part of the DSP graph. It provides methods
 * to get the node name, the single playback latency, and to process the block
 * of audio/MIDI data.
 *
 * Implementations of this interface are expected to be used as nodes in the
 * DSP graph, where they will be processed during the audio/MIDI processing
 * cycle.
 */
class IProcessable
{
public:
  virtual ~IProcessable () { release_resources (); }

  /**
   * Returns a human friendly name of the node.
   */
  virtual utils::Utf8String get_node_name () const = 0;

  /**
   * @brief Returns the latency of only the given processable, without adding
   * the previous/next latencies (zero latency by default).
   */
  [[gnu::hot]] virtual units::sample_u32_t get_single_playback_latency () const
  {
    return units::samples (0);
  }

  /**
   * @brief Called to allocate resources required for processing.
   *
   * @param sample_rate
   * @param max_block_length
   */
  void prepare_for_processing (
    units::sample_rate_t sample_rate,
    units::sample_u32_t  max_block_length);

protected:
  virtual void prepare_for_processing_impl (
    units::sample_rate_t sample_rate,
    units::sample_u32_t  max_block_length)
  {
  }

public:
  /**
   * @brief Completes the wiring of the node of this processable.
   *
   * Called for the node of this processable when the graph is finalized,
   * after the sources of the node were added. A processable writes only
   * its wiring record here.
   *
   * @param wiring The wiring of the node of this processable.
   * @param graph The graph being finalized.
   */
  virtual void complete_wiring (NodeWiring &wiring, const Graph &graph) { }

  /**
   * @brief Processes one block.
   *
   * @param wiring The wiring of the node this processable runs in.
   */
  [[gnu::hot]] virtual void process_block (
    const NodeWiring            &wiring,
    dsp::graph::ProcessBlockInfo time_nfo,
    const dsp::ITransport       &transport,
    const dsp::TempoMap         &tempo_map) noexcept [[clang::nonblocking]] { };

  /**
   * @brief Called to release resources allocated by @ref
   * prepare_for_processing().
   *
   * This may be called multiple times.
   */
  virtual void release_resources () { }
};

class InitialProcessor final : public QObject, public IProcessable
{
  Q_OBJECT

public:
  utils::Utf8String get_node_name () const override;
};

/**
 * @brief How far ahead of the playhead the chunk that starts at
 * @p buffer_offset of the buffer plays on a route of latency
 * @p route_latency.
 *
 * A route plays as many frames ahead of the playhead as its latency and
 * the offset of its chunk exceed the latency preroll frames left at the
 * start of the buffer. The value is negative while the route waits for
 * the routes with more latency to preroll the difference.
 *
 * @param latency_preroll_frames_at_buffer_start The latency preroll
 * frames left before the first chunk of the buffer. The first frames of
 * the buffer are latency preroll, up to that number.
 */
[[nodiscard]] inline units::sample_t
frames_ahead_of_playhead (
  units::sample_u32_t route_latency,
  units::sample_u64_t latency_preroll_frames_at_buffer_start,
  units::sample_u32_t buffer_offset) noexcept
{
  const auto frames =
    static_cast<std::int64_t> (route_latency.in (units::samples))
    + static_cast<std::int64_t> (buffer_offset.in (units::samples))
    - static_cast<std::int64_t> (
      latency_preroll_frames_at_buffer_start.in (units::samples));
  return units::samples (frames);
}

/**
 * @brief Represents a node in a DSP graph.
 *
 * GraphNode is a fundamental building block of the DSP graph, responsible for
 * processing audio/MIDI data. It encapsulates the necessary functions and
 * properties to handle the processing, latency compensation, and connection
 * management within the graph.
 *
 * A node is its processable plus its wiring record.
 *
 * The class provides the following key features:
 * - Configurable processing function and name getter
 * - Playback latency management and compensation
 * - Edges to other nodes, established through Graph
 * - Skipping of processing for muting/disabling the node
 *
 * GraphNode is designed to be used as part of the larger DSP graph system,
 * providing the necessary functionality to handle the individual nodes and
 * their interactions.
 */
class GraphNode
{
public:
  using NodeId = int;

  GraphNode (NodeId id, IProcessable &processable);
  GraphNode (const GraphNode &) = delete;
  GraphNode &operator= (const GraphNode &) = delete;
  GraphNode (GraphNode &&) = delete;
  GraphNode &operator= (GraphNode &&) = delete;
  ~GraphNode () noexcept = default;

  /** For general debugging. */
  std::string print_node_to_str () const;

  // For debugging purposes.
  NodeId get_id () const { return node_id_; }

  /**
   * @brief The wiring record of this node: its sources, ports, parameters,
   * listen candidates, latencies, reference count and parameter changes.
   *
   * The record is read-only here. It is built when the graph is finalized.
   * Only the latencies, the reference count and the parameter changes
   * change after that.
   */
  const NodeWiring &wiring () const noexcept { return wiring_; }

  /**
   * Processes the GraphNode.
   *
   * A node does not process while its chunk plays behind the playhead
   * (see @ref frames_ahead_of_playhead()): its route plays once the
   * routes with more latency prerolled the difference.
   *
   * @param latency_preroll_frames_at_buffer_start The latency preroll
   * frames left before the first chunk of the buffer of @p time_nfo (see
   * @ref frames_ahead_of_playhead()).
   */
  [[gnu::hot]] void process (
    dsp::graph::ProcessBlockInfo time_nfo,
    units::sample_u64_t          latency_preroll_frames_at_buffer_start,
    const dsp::ITransport       &transport,
    const dsp::TempoMap         &tempo_map) const;

  units::sample_u32_t get_single_playback_latency () const
  {
    return processable_.get_single_playback_latency ();
  }

  /**
   * Sets the playback latency of the given node recursively.
   *
   * Used only when (re)creating the graph.
   *
   * @param dest_latency The total destination latency so far.
   */
  void set_route_playback_latency (units::sample_u32_t dest_latency);

  /**
   * @brief Returns the configuration carried by the edge from @p parent, or
   * std::nullopt if the edge carries none.
   *
   * Main-thread only.
   */
  std::optional<ConnectionConfig>
  connection_for_dependency (const GraphNode &parent) const;

  /**
   * Sets whether processing should be skipped for this node.
   *
   * When set to true, the node's processing function will be bypassed,
   * effectively muting/disabling the node while keeping it in the graph.
   *
   * @param skip True to skip processing, false to process normally
   */
  void set_skip_processing (bool skip) { bypass_ = skip; }

  IProcessable       &get_processable () { return processable_; }
  const IProcessable &get_processable () const { return processable_; }

  /**
   * @brief Read-only access to child nodes (outgoing connections).
   */
  auto &feeds () const { return childnodes_; }

  /**
   * @brief Read-only access to parent nodes (incoming connections).
   */
  auto &depends () const { return parentnodes_; }

private:
  friend class Graph;
  friend class FinalizedGraph;

  /**
   * @brief Connects this node to @p target (this node feeds target).
   *
   * If the edge already exists it is not duplicated; a passed configuration
   * still replaces any configuration previously stored for the edge.
   *
   * @param config Configuration carried by the edge; std::nullopt means the
   * edge carries no configuration and consumers apply their defaults.
   */
  void connect_to (
    GraphNode                      &target,
    std::optional<ConnectionConfig> config = std::nullopt);

  /**
   * Removes the outgoing edge to @p feed. The configuration carried by the
   * edge lives on the target node and is cleared by its remove_depend() —
   * teardown must invoke both.
   */
  bool remove_feed (const GraphNode &feed);
  bool remove_depend (const GraphNode &depend);

  void add_feeds (GraphNode &dest);
  void add_depends (GraphNode &src);

  /** Stores or replaces the configuration for the edge from @p parent. */
  void store_config_for_dependency (GraphNode &parent, ConnectionConfig config);

  /** A fader that the wiring record of this node lists as scanned for
   * Listen state, with the node of the fader. */
  struct ListenCandidate
  {
    const dsp::Fader * fader;
    GraphNode *        node;
  };

  /** Adds a listen candidate. A fader that is listed already stays
   * listed once. */
  void add_listen_candidate (const dsp::Fader * fader, GraphNode &node);

  /**
   * @brief Fills the wiring record from the incoming edges and from the
   * objects the processable owns.
   *
   * @pre Every node of the graph exists, because the processable looks up
   * the nodes of the ports it owns.
   */
  void build_wiring (const Graph &graph);

  /**
   * @brief Sets the transport position of a chunk while the transport
   * rolls.
   *
   * The chunk starts @p frames_ahead of the playhead (see @ref
   * frames_ahead_of_playhead()). A loop end inside that distance moves
   * the position back by the length of the loop.
   *
   * @param time_nfo Time info to adjust: its transport position is set.
   * @param frames_ahead How far ahead of the playhead the chunk plays.
   * Not negative.
   */
  [[gnu::hot]] static void compensate_latency (
    dsp::graph::ProcessBlockInfo &time_nfo,
    units::sample_t               frames_ahead,
    const dsp::ITransport        &transport,
    const dsp::TempoMap          &tempo_map);

  /**
   * Processes audio in chunks when loop points are encountered.
   *
   * Splits processing into multiple chunks when the playhead crosses the
   * transport loop points, ensuring seamless audio playback during looping.
   * Updates time info to handle loop point transitions correctly.
   *
   * @param time_nfo Time info containing frame counts and offsets
   */
  [[gnu::hot]] void process_chunks_after_splitting_at_loop_points (
    dsp::graph::ProcessBlockInfo &time_nfo,
    const dsp::ITransport        &transport,
    const dsp::TempoMap          &tempo_map) const;

public:
  /* For debugging. These are set when the owning graph is finalized. */
  bool terminal_{ false };
  bool initial_{ false };

private:
  NodeWiring wiring_;

  NodeId node_id_ = 0;

  /**
   * @brief Incoming nodes.
   *
   * Used when creating the graph so we can traverse it backwards to set the
   * latencies.
   */
  std::vector<std::reference_wrapper<GraphNode>> parentnodes_;

  /**
   * @brief Connection configurations carried by edges from dependency nodes.
   *
   * Sparse: only edges created with a configuration have an entry. Written
   * at graph-build time on the main thread and read when the graph is
   * finalized; never accessed during processing.
   */
  std::vector<std::pair<GraphNode *, ConnectionConfig>> dependency_configs_;

  /**
   * @brief The faders that the wiring record of this node lists as scanned
   * for Listen state.
   *
   * Written at graph-build time on the main thread and copied into the
   * wiring record when the graph is finalized. Erasing the node of a
   * candidate drops the candidate.
   */
  std::vector<ListenCandidate> listen_candidates_;

  /**
   * @brief Outgoing nodes.
   *
   * Downstream nodes to activate when this node has completed processing.
   */
  std::vector<std::reference_wrapper<GraphNode>> childnodes_;

  IProcessable &processable_;

  /**
   * @brief Flag to skip processing.
   */
  bool bypass_ = false;
};

/**
 * @brief A finalized collection of graph nodes together with its derived
 * node sets.
 *
 * Produced by Graph::finalize(). The topology is immutable: nodes and
 * edges cannot be added or removed, so trigger_nodes() and
 * terminal_nodes() always match the topology they were computed from.
 */
class FinalizedGraph
{
  friend class Graph;

public:
  FinalizedGraph () = default;
  FinalizedGraph (const FinalizedGraph &) = delete;
  FinalizedGraph &operator= (const FinalizedGraph &) = delete;
  FinalizedGraph (FinalizedGraph &&) = default;
  FinalizedGraph &operator= (FinalizedGraph &&) = default;

  /**
   * @brief Returns the max playback latency of the trigger nodes.
   *
   * @note Requires calling update_latencies() first.
   */
  units::sample_u32_t get_max_route_playback_latency () const;

  /**
   * @brief Updates the latencies of all nodes.
   */
  void update_latencies ();

  /**
   * @brief A copy of the graph for the same processables.
   *
   * Every node, edge, edge configuration and wiring record is copied,
   * and the copy has its own initial processor. A record of this graph
   * that a copied record refers to, the wiring of an input port or the
   * modulation input of a parameter, becomes the record of the copied
   * node. The latencies are copied as they are. The reference count of
   * a copied node counts the incoming edges of the copy. No processable
   * is called: the copy neither builds nor prepares anything.
   *
   * Cycles may run on this graph while it is copied.
   */
  [[nodiscard]] FinalizedGraph clone () const;

  /**
   * @brief The initial processor of the graph, or null when the graph has
   * none.
   */
  const IProcessable * initial_processor () const
  {
    return initial_processor_.get ();
  }

  /**
   * @brief All nodes in the collection.
   */
  const std::vector<std::unique_ptr<GraphNode>> &nodes () const
  {
    return graph_nodes_;
  }

  /**
   * @brief Nodes without incoming edges.
   *
   * Trigger nodes run concurrently at the start of each cycle to kick off
   * processing.
   */
  const std::vector<std::reference_wrapper<GraphNode>> &trigger_nodes () const
  {
    return trigger_nodes_;
  }

  /**
   * @brief Nodes without outgoing edges.
   */
  const std::vector<std::reference_wrapper<GraphNode>> &terminal_nodes () const
  {
    return terminal_nodes_;
  }

private:
  /**
   * @brief The initial processor, if the graph was built with one.
   *
   * It is the processable of a node, so it must outlive the nodes; it is
   * declared first so it is destroyed last.
   */
  std::unique_ptr<InitialProcessor> initial_processor_;

  /** Recomputes the trigger/terminal sets from the current node edges. */
  void set_initial_and_terminal_nodes ();

  std::vector<std::unique_ptr<GraphNode>>        graph_nodes_;
  std::vector<std::reference_wrapper<GraphNode>> trigger_nodes_;
  std::vector<std::reference_wrapper<GraphNode>> terminal_nodes_;
};

} // namespace zrythm::dsp::graph
