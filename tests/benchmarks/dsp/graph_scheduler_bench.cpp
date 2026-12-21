// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <random>
#include <ranges>
#include <thread>
#include <utility>
#include <vector>

#include "dsp/graph.h"
#include "dsp/graph_node.h"
#include "dsp/graph_scheduler.h"
#include "dsp/graph_thread.h"
#include "dsp/itransport.h"
#include "dsp/tempo_map.h"
#include "utils/float_ranges.h"
#include "utils/object_registry.h"
#include "utils/units.h"
#include "utils/utf8_string.h"
#include "utils/uuid_reference.h"

#include <benchmark/benchmark.h>

namespace zrythm::dsp::graph
{
namespace
{

/** Seed for the pseudo-random edges of the complex graph. */
constexpr std::uint32_t kComplexGraphSeed = 1;

/** Duration of the audio callback period of the paced benchmarks (512
 * samples at 48 kHz). */
constexpr auto kCallbackInterval = std::chrono::microseconds (10667);

/**
 * @brief Amount of processing a node performs per cycle.
 */
enum class NodeWork : std::uint8_t
{
  /** A few vectorized passes over 64 samples: scheduling cost dominates. */
  Light,
  /** Processing over a whole block, like a simple gain or filter. */
  Block,
  /**
   * A few one-pole filter passes over a block on two channels, around
   * 1.5 us: the cost of an order of magnitude simpler plugin than a
   * synthesizer.
   */
  PluginLight,
  /**
   * Around 25 us: a simple effect in the range of a synthesizer processing
   * a voice (or of an idle synthesizer that still scans its parameters).
   */
  PluginHeavy,
};

/** Buffer length in samples used by the block-sized work kinds. */
constexpr std::size_t kBlockWorkSamples = 512;

/**
 * @brief Number of processing passes per cycle for the plugin-like work
 * kinds, chosen so that PluginLight takes around 1.5 us and PluginHeavy
 * around 25 us on current hardware.
 */
constexpr std::size_t kPluginLightPasses = 4;
constexpr std::size_t kPluginHeavyPasses = 64;

/**
 * @brief Processable that performs a fixed amount of DSP work per cycle.
 *
 * The work touches only memory owned by the node, so processing threads
 * never contend on a lock or on a cache line.
 */
class BenchProcessable final : public IProcessable
{
public:
  explicit BenchProcessable (NodeWork work) : work_ (work)
  {
    switch (work)
      {
      case NodeWork::Light:
        buffer_.resize (64);
        break;
      case NodeWork::Block:
        buffer_.resize (kBlockWorkSamples);
        break;
      case NodeWork::PluginLight:
      case NodeWork::PluginHeavy:
        buffer_.resize (2 * kBlockWorkSamples);
        break;
      }
  }

  utils::Utf8String get_node_name () const override
  {
    return utils::Utf8String (u8"bench_node");
  }

  void process_block (
    const NodeWiring &,
    dsp::graph::ProcessBlockInfo,
    const dsp::ITransport &,
    const dsp::TempoMap &) noexcept override
  {
    switch (work_)
      {
      case NodeWork::Light:
        process_light ();
        break;
      case NodeWork::Block:
        process_block_sized ();
        break;
      case NodeWork::PluginLight:
        process_filter_passes (kPluginLightPasses);
        break;
      case NodeWork::PluginHeavy:
        process_filter_passes (kPluginHeavyPasses);
        break;
      }
  }

private:
  /** Vectorized passes over a small buffer. */
  void process_light ()
  {
    utils::float_ranges::fill (buffer_, 0.5f);
    utils::float_ranges::mul_k2 (buffer_, 0.8f);
    utils::float_ranges::clip (buffer_, -1.0f, 1.0f);
    float peak = utils::float_ranges::abs_max (buffer_);
    benchmark::DoNotOptimize (peak);
  }

  /** Vectorized passes over a whole block. */
  void process_block_sized ()
  {
    process_light ();
    utils::float_ranges::mul_k2 (buffer_, 0.9f);
    utils::float_ranges::clip (buffer_, -1.0f, 1.0f);
    float peak = utils::float_ranges::abs_max (buffer_);
    benchmark::DoNotOptimize (peak);
  }

  /**
   * @brief Runs @p passes of a serial one-pole filter over two channels
   * of a block, starting from a fixed input signal each cycle.
   *
   * A one-pole filter is a data-dependent loop over the buffer that the
   * compiler cannot vectorize or skip, like most plugin DSP. The input is
   * re-seeded every cycle, so every cycle performs the same work on the
   * same values.
   */
  void process_filter_passes (std::size_t passes)
  {
    utils::float_ranges::fill (buffer_, 0.5f);
    for (const auto pass : std::views::iota (0zu, passes))
      {
        const auto coefficient = 0.5f + 0.005f * static_cast<float> (pass);
        for (const auto channel : std::views::iota (0zu, 2zu))
          {
            const auto offset = channel * kBlockWorkSamples;
            for (const auto i : std::views::iota (0zu, kBlockWorkSamples))
              {
                buffer_[offset + i] =
                  buffer_[offset + i]
                  + coefficient * buffer_[offset + (i == 0 ? 0 : i - 1)];
              }
          }
      }
    benchmark::ClobberMemory ();
  }

  NodeWork           work_;
  std::vector<float> buffer_;
};

/** Transport with constant state, so every cycle takes the same path. */
class BenchTransport final : public dsp::ITransport
{
public:
  explicit BenchTransport (PlayState play_state = PlayState::Rolling)
      : play_state_ (play_state)
  {
  }

  std::pair<units::sample_t, units::sample_t>
  loop_range_positions () const noexcept override
  {
    return { units::samples (0), units::samples (960) };
  }

  std::pair<units::sample_t, units::sample_t>
  punch_range_positions () const noexcept override
  {
    return { units::samples (0), units::samples (0) };
  }

  PlayState play_state () const noexcept override { return play_state_; }

  units::sample_t playhead_position_in_audio_thread () const noexcept override
  {
    return units::samples (0);
  }

  bool loop_enabled () const noexcept override { return false; }

  bool punch_enabled () const noexcept override { return false; }

  bool recording_enabled () const noexcept override { return false; }

  units::sample_t recording_preroll_frames_remaining () const noexcept override
  {
    return units::samples (0);
  }

  units::sample_t metronome_countin_frames_remaining () const noexcept override
  {
    return units::samples (0);
  }

private:
  PlayState play_state_;
};

/**
 * @brief Reports wall time and whole-process CPU time per cycle.
 *
 * The CPU time covers every thread of the process, so the worker threads'
 * time is part of the result. Graph setup and thread start/stop run
 * outside the timed loop.
 */
void
measure_whole_process (benchmark::Benchmark * benchmark)
{
  benchmark->MeasureProcessCPUTime ()
    ->UseRealTime ()
    ->Repetitions (3)
    ->DisplayAggregatesOnly (true);
}
} // namespace

class GraphSchedulerBenchmark : public benchmark::Fixture
{
protected:
  void SetUp (benchmark::State &) override
  {
    transport_ = std::make_unique<BenchTransport> ();
    tempo_map_ = std::make_unique<dsp::TempoMap> (sample_rate_);
    scheduler_ = std::make_unique<GraphScheduler> (
      [this] (graph::IProcessable &) {
        return utils::UuidReference (registry_);
      },
      [] (std::function<void ()> func) { func (); }, sample_rate_,
      max_block_length_);
  }

  void TearDown (benchmark::State &) override
  {
    // The graph nodes reference the processables until the scheduler
    // releases them
    scheduler_.reset ();
    transport_.reset ();
    tempo_map_.reset ();
    processables_.clear ();
  }

  GraphNode * add_node (Graph &graph, NodeWork work)
  {
    auto   proc = std::make_unique<BenchProcessable> (work);
    auto * node = graph.add_node (
      std::make_unique<GraphNode> (
        static_cast<GraphNode::NodeId> (graph.nodes ().size ()), *proc));
    processables_.push_back (std::move (proc));
    return node;
  }

  FinalizedGraph create_linear_chain (std::size_t num_nodes, NodeWork work)
  {
    Graph       graph;
    GraphNode * prev = nullptr;
    for (const auto _ : std::views::iota (std::size_t{ 0 }, num_nodes))
      {
        auto * node = add_node (graph, work);
        if (prev != nullptr)
          {
            graph.connect (*prev, *node);
          }
        prev = node;
      }
    return std::move (graph).finalize ();
  }

  /** A root node that feeds @p branches independent chains. */
  FinalizedGraph create_split_chain (
    std::size_t branches,
    std::size_t nodes_per_branch,
    NodeWork    work)
  {
    Graph  graph;
    auto * root = add_node (graph, work);
    for (const auto _ : std::views::iota (std::size_t{ 0 }, branches))
      {
        GraphNode * prev = root;
        for (
          const auto _ : std::views::iota (std::size_t{ 0 }, nodes_per_branch))
          {
            auto * node = add_node (graph, work);
            graph.connect (*prev, *node);
            prev = node;
          }
      }
    return std::move (graph).finalize ();
  }

  /**
   * @brief Nodes connected in layers, each node feeding up to 5 nodes of the
   * next layer.
   *
   * @p connectivity_factor is the probability that each of those up to 5
   * possible connections exists, so a value of 1.0 gives every node 5
   * outgoing edges.
   */
  FinalizedGraph create_complex_graph (
    std::size_t num_nodes,
    float       connectivity_factor,
    NodeWork    work)
  {
    Graph                    graph;
    std::vector<GraphNode *> nodes;
    nodes.reserve (num_nodes);
    for (const auto _ : std::views::iota (std::size_t{ 0 }, num_nodes))
      {
        nodes.push_back (add_node (graph, work));
      }

    const auto layer_size =
      static_cast<std::size_t> (std::sqrt (static_cast<double> (num_nodes)));
    std::mt19937                          rng (kComplexGraphSeed);
    std::uniform_real_distribution<float> uniform (0.0f, 1.0f);
    constexpr std::size_t                 kMaxForwardConnections = 5;
    for (const auto i : std::views::iota (0zu, num_nodes))
      {
        const auto current_layer = i / layer_size;
        const auto max_candidates =
          std::min (kMaxForwardConnections, num_nodes - i - 1);

        for (const auto _ : std::views::iota (std::size_t{ 0 }, max_candidates))
          {
            const auto next_layer_start = (current_layer + 1) * layer_size;
            const auto next_layer_end =
              std::min (next_layer_start + layer_size, num_nodes);
            if (next_layer_start >= num_nodes)
              {
                break;
              }

            if (uniform (rng) >= connectivity_factor)
              {
                continue;
              }

            std::uniform_int_distribution<std::size_t> dist (
              next_layer_start, next_layer_end - 1);
            const auto target = dist (rng);
            graph.connect (*nodes[i], *nodes[target]);
          }
      }
    return std::move (graph).finalize ();
  }

  /**
   * @brief Graph shaped like a small project: a monitor fader fed by a
   * number of parallel tracks, each a serial chain of plugin-like nodes.
   *
   * Mirrors the production graph after pruning: chains that feed the
   * master output run in parallel, and they meet at a single terminal
   * node.
   */
  FinalizedGraph create_project_graph (
    std::size_t num_tracks,
    std::size_t plugins_per_track,
    NodeWork    work)
  {
    Graph  graph;
    auto * master = add_node (graph, NodeWork::Block);
    for (const auto _ : std::views::iota (std::size_t{ 0 }, num_tracks))
      {
        GraphNode * prev = nullptr;
        for (
          const auto _ : std::views::iota (std::size_t{ 0 }, plugins_per_track))
          {
            auto * node = add_node (graph, work);
            if (prev != nullptr)
              {
                graph.connect (*prev, *node);
              }
            prev = node;
          }
        // A track with no plugins feeds the master directly from a
        // passthrough node, so every track still contributes a trigger node
        if (prev == nullptr)
          {
            prev = add_node (graph, NodeWork::Light);
          }
        graph.connect (*prev, *master);
      }
    return std::move (graph).finalize ();
  }

  void start (FinalizedGraph &&graph, int num_threads)
  {
    scheduler_->replace_generation_while_suspended (
      std::move (graph), sample_rate_, max_block_length_);
    scheduler_->start_threads (num_threads);
  }

  void stop () { scheduler_->terminate_threads (); }

  /** Runs cycles back to back. */
  void run_cycles (benchmark::State &state, units::sample_u32_t block_size)
  {
    const auto time_info = dsp::graph::ProcessBlockInfo::
      from_position_and_nframes (units::samples (0), block_size);

    for (auto _ : state)
      {
        scheduler_->run_cycle (
          time_info, units::samples (0), *transport_, *tempo_map_);
      }
  }

  /** Runs one cycle per audio callback period with a paused transport,
   * like the engine of an idle project. */
  void
  run_cycles_paced (benchmark::State &state, units::sample_u32_t block_size)
  {
    transport_ =
      std::make_unique<BenchTransport> (dsp::ITransport::PlayState::Paused);
    const auto time_info = dsp::graph::ProcessBlockInfo::
      from_position_and_nframes (units::samples (0), block_size);

    auto next = std::chrono::steady_clock::now ();
    for (auto _ : state)
      {
        next += kCallbackInterval;
        std::this_thread::sleep_until (next);
        scheduler_->run_cycle (
          time_info, units::samples (0), *transport_, *tempo_map_);
      }
  }

  units::sample_rate_t            sample_rate_{ units::sample_rate (48000) };
  units::sample_u32_t             max_block_length_{ units::samples (1024) };
  std::unique_ptr<BenchTransport> transport_;
  std::unique_ptr<dsp::TempoMap>  tempo_map_;
  /** Outlives the take function the scheduler holds. */
  utils::ObjectRegistry                          registry_;
  std::unique_ptr<GraphScheduler>                scheduler_;
  std::vector<std::unique_ptr<BenchProcessable>> processables_;
};

BENCHMARK_DEFINE_F (GraphSchedulerBenchmark, LinearChain)
(benchmark::State &state)
{
  const auto num_nodes = static_cast<std::size_t> (state.range (0));
  const auto block_size = static_cast<std::uint32_t> (state.range (1));
  const auto num_threads = static_cast<int> (state.range (2));

  start (create_linear_chain (num_nodes, NodeWork::Light), num_threads);
  run_cycles (state, units::samples (block_size));
  stop ();

  state.counters["nodes"] = static_cast<double> (num_nodes);
  state.counters["threads"] = static_cast<double> (num_threads);
}

BENCHMARK_DEFINE_F (GraphSchedulerBenchmark, SplitChain)
(benchmark::State &state)
{
  const auto num_branches = static_cast<std::size_t> (state.range (0));
  const auto nodes_per_branch = static_cast<std::size_t> (state.range (1));
  const auto block_size = static_cast<std::uint32_t> (state.range (2));
  const auto num_threads = static_cast<int> (state.range (3));

  start (
    create_split_chain (num_branches, nodes_per_branch, NodeWork::Light),
    num_threads);
  run_cycles (state, units::samples (block_size));
  stop ();

  state.counters["nodes"] =
    static_cast<double> (num_branches * nodes_per_branch + 1);
  state.counters["threads"] = static_cast<double> (num_threads);
}

/** Split chain where each node processes a full block of samples. */
BENCHMARK_DEFINE_F (GraphSchedulerBenchmark, HeavySplitChain)
(benchmark::State &state)
{
  const auto num_branches = static_cast<std::size_t> (state.range (0));
  const auto nodes_per_branch = static_cast<std::size_t> (state.range (1));
  const auto block_size = static_cast<std::uint32_t> (state.range (2));
  const auto num_threads = static_cast<int> (state.range (3));

  start (
    create_split_chain (num_branches, nodes_per_branch, NodeWork::Block),
    num_threads);
  run_cycles (state, units::samples (block_size));
  stop ();

  state.counters["nodes"] =
    static_cast<double> (num_branches * nodes_per_branch + 1);
  state.counters["threads"] = static_cast<double> (num_threads);
}

BENCHMARK_DEFINE_F (GraphSchedulerBenchmark, ComplexGraph)
(benchmark::State &state)
{
  const auto  num_nodes = static_cast<std::size_t> (state.range (0));
  const auto  block_size = static_cast<std::uint32_t> (state.range (1));
  const auto  num_threads = static_cast<int> (state.range (2));
  const float connectivity = static_cast<float> (state.range (3)) / 100.0f;

  start (
    create_complex_graph (num_nodes, connectivity, NodeWork::Light),
    num_threads);
  run_cycles (state, units::samples (block_size));
  stop ();

  state.counters["nodes"] = static_cast<double> (num_nodes);
  state.counters["threads"] = static_cast<double> (num_threads);
}

/** Project-shaped graph run back to back: measures how much of the
 * parallel work the scheduler distributes to the workers. */
BENCHMARK_DEFINE_F (GraphSchedulerBenchmark, ProjectGraph)
(benchmark::State &state)
{
  const auto num_tracks = static_cast<std::size_t> (state.range (0));
  const auto plugins_per_track = static_cast<std::size_t> (state.range (1));
  const auto work = static_cast<NodeWork> (state.range (2));
  const auto num_threads = static_cast<int> (state.range (3));

  auto       graph = create_project_graph (num_tracks, plugins_per_track, work);
  const auto num_nodes = graph.nodes ().size ();
  start (std::move (graph), num_threads);
  run_cycles (state, units::samples (512));
  stop ();

  state.counters["nodes"] = static_cast<double> (num_nodes);
  state.counters["threads"] = static_cast<double> (num_threads);
}

/** Project-shaped graph run once per audio callback period with the
 * transport paused: the CPU cost of an idle project. */
BENCHMARK_DEFINE_F (GraphSchedulerBenchmark, IdleProject)
(benchmark::State &state)
{
  const auto num_tracks = static_cast<std::size_t> (state.range (0));
  const auto plugins_per_track = static_cast<std::size_t> (state.range (1));
  const auto work = static_cast<NodeWork> (state.range (2));
  const auto num_threads = static_cast<int> (state.range (3));

  auto       graph = create_project_graph (num_tracks, plugins_per_track, work);
  const auto num_nodes = graph.nodes ().size ();
  start (std::move (graph), num_threads);
  run_cycles_paced (state, units::samples (512));
  stop ();

  state.counters["nodes"] = static_cast<double> (num_nodes);
  state.counters["threads"] = static_cast<double> (num_threads);
}

// Register linear chain benchmarks
BENCHMARK_REGISTER_F (GraphSchedulerBenchmark, LinearChain)
  // Format: {num_nodes, block_size, num_threads}
  ->Args ({ 500, 256, 4 })
  ->Args ({ 1000, 256, 4 })
  ->Args ({ 2000, 256, 4 })
  // Thread scaling
  ->Args ({ 1000, 256, 2 })
  ->Args ({ 1000, 256, 6 })
  ->Args ({ 1000, 256, 14 })
  // Block sizes
  ->Args ({ 1000, 64, 4 })
  ->Args ({ 1000, 1024, 4 })
  ->Apply (measure_whole_process)
  ->MinTime (0.3);

// Register split chain benchmarks
BENCHMARK_REGISTER_F (GraphSchedulerBenchmark, SplitChain)
  // Format: {num_branches, nodes_per_branch, block_size, num_threads}
  ->Args ({ 5, 100, 256, 4 })  // 500 nodes
  ->Args ({ 10, 100, 256, 4 }) // 1k nodes
  ->Args ({ 20, 100, 256, 4 }) // 2k nodes
  // Thread scaling
  ->Args ({ 10, 100, 256, 2 })
  ->Args ({ 10, 100, 256, 6 })
  ->Args ({ 10, 100, 256, 14 })
  // Block sizes
  ->Args ({ 10, 100, 64, 4 })
  ->Args ({ 10, 100, 1024, 4 })
  // Branch variations
  ->Args ({ 5, 200, 256, 4 }) // Fewer longer branches
  ->Args ({ 40, 25, 256, 4 }) // More shorter branches
  ->Apply (measure_whole_process)
  ->MinTime (0.3);

// Register split chain benchmarks with a full block of work per node
BENCHMARK_REGISTER_F (GraphSchedulerBenchmark, HeavySplitChain)
  // Format: {num_branches, nodes_per_branch, block_size, num_threads}
  ->Args ({ 10, 100, 512, 4 })
  ->Args ({ 10, 100, 512, 14 })
  ->Apply (measure_whole_process)
  ->MinTime (0.3);

// Register complex graph benchmarks
BENCHMARK_REGISTER_F (GraphSchedulerBenchmark, ComplexGraph)
  // Format: {num_nodes, block_size, num_threads, connectivity_percentage}

  // Test thread scaling
  ->Args ({ 1000, 256, 2, 5 })
  ->Args ({ 1000, 256, 4, 5 })
  ->Args ({ 1000, 256, 6, 5 })
  ->Args ({ 1000, 256, 14, 5 })

  // Test different graph sizes
  ->Args ({ 500, 256, 6, 10 })
  ->Args ({ 1000, 256, 6, 5 })
  ->Args ({ 2000, 256, 6, 2 })

  // Test block sizes
  ->Args ({ 1000, 64, 6, 5 })
  ->Args ({ 1000, 256, 6, 5 })
  ->Args ({ 1000, 1024, 6, 5 })

  // Test connectivity density
  ->Args ({ 1000, 256, 6, 1 })
  ->Args ({ 1000, 256, 6, 5 })
  ->Args ({ 1000, 256, 6, 10 })

  // Extreme cases
  ->Args ({ 2000, 1024, 14, 1 }) // Large but sparse
  ->Args ({ 500, 64, 2, 20 })    // Small but dense
  ->Apply (measure_whole_process)
  ->MinTime (0.3);

// Register project graph benchmarks: parallel tracks with plugin-like
// work, run back to back
// Format: {num_tracks, plugins_per_track, work, num_threads}
// work: 2 = PluginLight, 3 = PluginHeavy
BENCHMARK_REGISTER_F (GraphSchedulerBenchmark, ProjectGraph)
  ->ArgNames ({ "tracks", "plugins", "work", "threads" })
  // Ten plugin instances, not playing
  ->Args ({ 10, 1, 2, 2 })
  ->Args ({ 10, 1, 2, 4 })
  ->Args ({ 10, 1, 3, 2 })
  ->Args ({ 10, 1, 3, 4 })
  // A medium session: 16 tracks with 3 plugins each
  ->Args ({ 16, 3, 2, 4 })
  ->Args ({ 16, 3, 2, 10 })
  ->Args ({ 16, 3, 3, 4 })
  ->Args ({ 16, 3, 3, 10 })
  ->Apply (measure_whole_process)
  ->MinTime (0.3);

// Register idle project benchmarks: the same graphs run once per audio
// callback period with the transport paused
// Format: {num_tracks, plugins_per_track, work, num_threads}
// work: 0 = Light (no plugins), 2 = PluginLight, 3 = PluginHeavy
BENCHMARK_REGISTER_F (GraphSchedulerBenchmark, IdleProject)
  ->ArgNames ({ "tracks", "plugins", "work", "threads" })
  // A fresh project on a 4-core machine: 2 workers
  ->Args ({ 8, 0, 0, 2 })
  ->Args ({ 8, 0, 0, 4 })
  ->Args ({ 8, 0, 0, 14 })
  ->Args ({ 8, 0, 0, 30 })
  // 10 plugin instances not playing, on a 4-thread machine
  ->Args ({ 10, 1, 2, 2 })
  ->Args ({ 10, 1, 3, 2 })
  // 10 plugin instances not playing, on a 32-thread machine
  ->Args ({ 10, 1, 2, 30 })
  ->Args ({ 10, 1, 3, 30 })
  ->Apply (measure_whole_process)
  ->Iterations (300);
}
