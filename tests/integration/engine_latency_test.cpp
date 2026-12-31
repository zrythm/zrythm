// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

/**
 * @file
 * Integration tests for the latency handling of the audio engine.
 *
 * The engine runs a real dispatcher and scheduler over a graph of routes
 * whose latency the test sets. The test thread drives the cycles through
 * AudioEngine::process(), one block each.
 */

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <ranges>
#include <span>
#include <string_view>
#include <vector>

#include "dsp/engine.h"
#include "dsp/graph.h"
#include "dsp/graph_builder.h"
#include "dsp/graph_dispatcher.h"
#include "dsp/graph_node.h"
#include "dsp/midi_device_buffer.h"
#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/transport.h"
#include "utils/qt.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QTest>

#include "helpers/mock_hardware_audio_interface.h"
#include "helpers/mock_hardware_midi_interface.h"
#include "helpers/scoped_juce_qapplication.h"

#include "unit/dsp/graph_helpers.h"
#include <gtest/gtest.h>

namespace zrythm::dsp
{

namespace
{

/** One call of IProcessable::process_block(). */
struct ProcessedChunk
{
  /** Where the chunk starts in the buffers of the block. */
  units::sample_u32_t buffer_offset;
  units::sample_u32_t nframes;
  /** The latency of the route of the node at the time of the call. */
  units::sample_u32_t route_latency;
  /** The transport position of the first frame of the chunk. */
  units::sample_t transport_position;
};

/** The part of a block and the transport position a route is expected to
 * process. */
struct ExpectedChunk
{
  units::sample_u32_t buffer_offset;
  units::sample_u32_t nframes;
  units::sample_t     transport_position;
};

constexpr ExpectedChunk
chunk (std::uint32_t offset, std::uint32_t nframes, std::int64_t position)
{
  return {
    .buffer_offset = units::samples (offset),
    .nframes = units::samples (nframes),
    .transport_position = units::samples (position)
  };
}

/**
 * @brief The last processable of a route of the test graph.
 *
 * It reports the latency the test gives it and notes each call, with the
 * part of the block and the transport position it received.
 */
class RouteEnd final : public graph::IProcessable
{
public:
  void set_latency (units::sample_u32_t latency) { latency_ = latency; }

  utils::Utf8String get_node_name () const override { return u8"Route end"; }

  units::sample_u32_t get_single_playback_latency () const override
  {
    return latency_;
  }

  void prepare_for_processing_impl (
    units::sample_rate_t sample_rate,
    units::sample_u32_t  max_block_length) override
  {
    ++prepare_count_;
  }

  void release_resources () override { ++release_count_; }

  void process_block (
    const graph::NodeWiring &wiring,
    graph::ProcessBlockInfo  time_nfo,
    const ITransport        &transport,
    const TempoMap          &tempo_map) noexcept override
  {
    const auto count = chunk_count_.load (std::memory_order_relaxed);
    if (count == chunks_.size ())
      {
        ++dropped_chunk_count_;
        return;
      }
    chunks_[count] = {
      .buffer_offset = time_nfo.buffer_offset_,
      .nframes = time_nfo.nframes_,
      .route_latency = wiring.route_playback_latency_,
      .transport_position = time_nfo.transport_position_
    };
    chunk_count_.store (count + 1, std::memory_order_release);
  }

  /** The calls so far. To be called when no cycle runs. */
  [[nodiscard]] std::vector<ProcessedChunk> chunks () const
  {
    const auto count = chunk_count_.load (std::memory_order_acquire);
    return { chunks_.begin (), chunks_.begin () + count };
  }

  [[nodiscard]] unsigned int prepare_count () const { return prepare_count_; }
  [[nodiscard]] unsigned int release_count () const { return release_count_; }
  [[nodiscard]] unsigned int dropped_chunk_count () const
  {
    return dropped_chunk_count_.load (std::memory_order_relaxed);
  }

private:
  static constexpr std::size_t kMaxChunks = 64;

  units::sample_u32_t                    latency_{ units::samples (0u) };
  std::atomic<std::size_t>               chunk_count_{ 0 };
  std::array<ProcessedChunk, kMaxChunks> chunks_{};
  std::atomic<unsigned int>              dropped_chunk_count_{ 0 };
  unsigned int                           prepare_count_{};
  unsigned int                           release_count_{};
};

/** A graph with one node for each route end and no edges. */
class RoutesGraphBuilder final : public graph::IGraphBuilder
{
public:
  explicit RoutesGraphBuilder (std::span<graph::IProcessable * const> routes)
      : routes_ (routes.begin (), routes.end ())
  {
  }

  void build_graph_impl (graph::Graph &graph) override
  {
    for (auto * route : routes_)
      {
        graph.add_node_for_processable (*route);
      }
  }

private:
  std::vector<graph::IProcessable *> routes_;
};

void
expect_chunks (
  std::string_view                route,
  std::span<const ProcessedChunk> actual,
  std::span<const ExpectedChunk>  expected)
{
  ASSERT_EQ (actual.size (), expected.size ()) << route;
  for (const auto i : std::views::iota (0uz, expected.size ()))
    {
      SCOPED_TRACE (testing::Message () << route << ", chunk " << i);
      EXPECT_EQ (actual[i].buffer_offset, expected[i].buffer_offset);
      EXPECT_EQ (actual[i].nframes, expected[i].nframes);
      EXPECT_EQ (actual[i].transport_position, expected[i].transport_position);
    }
}

class EngineLatencyTest
    : public ::testing::Test,
      protected test_helpers::ScopedJuceQApplication
{
protected:
  void SetUp () override
  {
    tempo_map_ = std::make_unique<TempoMap> (units::sample_rate (48000));
    tempo_map_wrapper_ = std::make_unique<TempoMapWrapper> (*tempo_map_);
    transport_ =
      std::make_unique<Transport> (*tempo_map_wrapper_, config_provider_);
    for (auto &route : routes_)
      {
        route_ptrs_.push_back (&route);
      }

    // The engine-lock function of the dispatcher reaches the engine: it
    // is constructed after the dispatcher.
    graph_dispatcher_ = std::make_unique<DspGraphDispatcher> (
      std::make_unique<RoutesGraphBuilder> (route_ptrs_),
      [this] (const graph::Graph &) {
        return std::span<graph::IProcessable *> (route_ptrs_);
      },
      hw_interface_,
      [this] (const std::function<void ()> &func) {
        ++engine_lock_calls_;
        engine_->run_with_processing_suspended (func);
      },
      [] (std::function<void ()> func) { func (); },
      graph_test::take_no_reference (registry_),
      [this] (std::function<void ()> func, std::chrono::nanoseconds /*delay*/) {
        posted_.push_back (std::move (func));
      });
    engine_ = utils::make_qobject_unique<AudioEngine> (
      *transport_, hw_interface_, midi_interface_, *graph_dispatcher_,
      *tempo_map_wrapper_);
  }

  /** Runs the functions the dispatcher posted to the main thread. */
  void run_posted ()
  {
    const auto posted = std::exchange (posted_, {});
    for (const auto &func : posted)
      {
        func ();
      }
  }

  /** Processes one block and returns the status of the cycle. */
  AudioEngine::ProcessReturnStatus process_block ()
  {
    auto lock = engine_->get_processing_lock ();
    return engine_->process (lock, block_length_);
  }

  Transport::ConfigProvider config_provider_{
    .return_to_cue_on_pause_ = [] () { return false; },
    .metronome_countin_bars_ = [] () { return 0; },
    .recording_preroll_bars_ = [] () { return 0; }
  };

  units::sample_u32_t block_length_{ units::samples (256u) };
  test_helpers::MockHardwareAudioInterface hw_interface_;
  test_helpers::MockHardwareMidiInterface  midi_interface_;
  std::unique_ptr<TempoMap>                tempo_map_;
  std::unique_ptr<TempoMapWrapper>         tempo_map_wrapper_;
  std::unique_ptr<Transport>               transport_;

  static constexpr std::size_t kRouteCount = 3;

  /** One route end for each route. The test sets the latency of each. */
  std::array<RouteEnd, kRouteCount>  routes_;
  std::vector<graph::IProcessable *> route_ptrs_;
  /** Outlives the take function the scheduler of the dispatcher holds. */
  utils::ObjectRegistry               registry_;
  std::unique_ptr<DspGraphDispatcher> graph_dispatcher_;
  /**
   * @brief Constructed last: it is destroyed before everything it uses.
   *
   * The stop callback of the engine asks the dispatcher to clear the
   * graph while the engine is destroyed, and the dispatcher asks this
   * fixture for the engine lock: the pointer must still name the engine
   * then. QObjectUniquePtr clears the pointer after the deletion.
   */
  utils::QObjectUniquePtr<AudioEngine> engine_;

  /** The functions posted to the main thread, most recent last. Declared
   * after the dispatcher: they refer to it. */
  std::vector<std::function<void ()>> posted_;

  /** How many times the dispatcher asked for the engine lock. */
  unsigned int engine_lock_calls_{};
};

// A latency that a route reports while the engine runs reaches the next
// cycle. The engine keeps processing: every cycle completes, the update
// prepares and releases nothing, and the engine lock is not taken.
TEST_F (EngineLatencyTest, LatencyUpdateReachesTheNextCycleWithoutAPause)
{
  const auto kOldLatency = units::sample_u32_t{ units::samples (0u) };
  const auto kNewLatency = units::sample_u32_t{ units::samples (300u) };

  engine_->activate ();
  engine_->set_running (true);

  // The activation built the graph: each route is prepared
  std::array<unsigned int, kRouteCount> prepare_counts{};
  std::array<unsigned int, kRouteCount> release_counts{};
  for (const auto i : std::views::iota (0uz, routes_.size ()))
    {
      prepare_counts[i] = routes_[i].prepare_count ();
      release_counts[i] = routes_[i].release_count ();
      EXPECT_GT (prepare_counts[i], 0u);
    }
  const auto lock_calls_of_activation = engine_lock_calls_;

  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);

  // The route reports a latency of 300 samples
  routes_[1].set_latency (kNewLatency);
  engine_->graph_dispatcher ().update_latencies ();

  for (const auto _ : std::views::iota (0, 3))
    {
      ASSERT_EQ (
        process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
    }

  for (const auto &route : routes_)
    {
      EXPECT_EQ (route.dropped_chunk_count (), 0u);
    }

  const auto chunks = routes_[1].chunks ();
  ASSERT_EQ (chunks.size (), 5u);
  // The two cycles before the update ran with the latency the route had
  // then, and every cycle after it with the latency it reports now
  for (const auto i : std::views::iota (0uz, chunks.size ()))
    {
      SCOPED_TRACE (testing::Message () << "chunk " << i);
      EXPECT_EQ (chunks[i].route_latency, i < 2uz ? kOldLatency : kNewLatency);
    }
  for (const auto &route : { &routes_[0], &routes_[2] })
    {
      for (const auto &processed : route->chunks ())
        {
          ASSERT_EQ (processed.route_latency, kOldLatency);
        }
    }

  // The update prepared and released nothing and took no engine lock
  for (const auto i : std::views::iota (0uz, routes_.size ()))
    {
      SCOPED_TRACE (testing::Message () << "route " << i);
      EXPECT_EQ (routes_[i].prepare_count (), prepare_counts[i]);
      EXPECT_EQ (routes_[i].release_count (), release_counts[i]);
    }
  EXPECT_EQ (engine_lock_calls_, lock_calls_of_activation);
}

// When playback starts, the engine prerolls: a route plays as soon as the
// routes with more latency prerolled the difference. Each route plays the
// timeline without a gap from the position playback starts at, also where
// the engine splits a block because a route starts or the preroll ends
// inside it.
TEST_F (EngineLatencyTest, PrerollKeepsTheTimelineOfEachRouteContinuous)
{
  routes_[0].set_latency (units::samples (300u));
  routes_[1].set_latency (units::samples (200u));
  routes_[2].set_latency (units::samples (100u));

  engine_->activate ();
  engine_->set_running (true);
  transport_->request_roll ();

  // First block: 300 frames of preroll. The cycle is split where the
  // route with 200 samples and the route with 100 samples start
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (0));

  // Second block: the last 44 frames of the preroll, then 212 frames of
  // playback
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (212));

  // Third block: playback without a preroll
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (468));

  for (const auto &route : routes_)
    {
      EXPECT_EQ (route.dropped_chunk_count (), 0u);
    }

  // A route plays as far ahead of the playhead as its latency is long
  constexpr ExpectedChunk kRouteOf300[] = {
    chunk (0, 100, 0),  chunk (100, 100, 100), chunk (200, 56, 200),
    chunk (0, 44, 256), chunk (44, 212, 300),  chunk (0, 256, 512),
  };
  constexpr ExpectedChunk kRouteOf200[] = {
    chunk (100, 100, 0),  chunk (200, 56, 100), chunk (0, 44, 156),
    chunk (44, 212, 200), chunk (0, 256, 412),
  };
  constexpr ExpectedChunk kRouteOf100[] = {
    chunk (200, 56, 0),
    chunk (0, 44, 56),
    chunk (44, 212, 100),
    chunk (0, 256, 312),
  };
  expect_chunks ("route of 300 samples", routes_[0].chunks (), kRouteOf300);
  expect_chunks ("route of 200 samples", routes_[1].chunks (), kRouteOf200);
  expect_chunks ("route of 100 samples", routes_[2].chunks (), kRouteOf100);

  for (const auto &route : routes_)
    {
      for (const auto &processed : route.chunks ())
        {
          EXPECT_EQ (
            processed.route_latency, route.get_single_playback_latency ());
        }
    }
}

// A roll that starts after a rebuild in a pause prerolls with the latency
// of the new graph: the cycle that starts the roll runs that graph, and
// the engine reads the latency of the graph that runs the cycle
TEST_F (
  EngineLatencyTest,
  RollStartedAfterAPausedRebuildPrerollsTheLatencyOfTheNewGraph)
{
  engine_->activate ();
  engine_->set_running (true);
  transport_->request_roll ();

  // Playback without a preroll: no route has a latency
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (256));
  // The pause reads the play state of the main thread, which its property
  // timer updates from the audio thread
  EXPECT_TRUE (QTest::qWaitFor ([this] () {
    return transport_->isRolling ();
  }));

  // A route reports a latency of 300 samples and the graph is rebuilt in
  // a pause. The pause is hard: no cycle runs that settles a pause
  // request, which a soft pause waits for
  routes_[0].set_latency (units::samples (300u));
  {
    AudioEngine::ProcessingPauseScope pause (
      *engine_, { .hard_transport_pause = true });
    engine_->graph_dispatcher ().rebuild_graph ();
  }
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (256));

  // The flush cycle of the pause processed one frame of each route
  std::array<std::size_t, kRouteCount> chunks_before{};
  for (const auto i : std::views::iota (0uz, routes_.size ()))
    {
      chunks_before[i] = routes_[i].chunks ().size ();
    }

  // First block after the pause: 300 frames of preroll, so the playhead
  // stays where the pause left it
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (256));

  // Second block: the last 44 frames of the preroll, then 212 frames of
  // playback
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (468));

  // Third block: playback
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (724));

  // The drain of the rebuild frees the replaced graph
  run_posted ();

  for (const auto &route : routes_)
    {
      EXPECT_EQ (route.dropped_chunk_count (), 0u);
    }

  // The route with latency plays from where playback resumes, as far
  // ahead of the playhead as its latency is long. The other routes play
  // once it prerolled
  constexpr ExpectedChunk kRouteOf300[] = {
    chunk (0, 256, 256),
    chunk (0, 44, 512),
    chunk (44, 212, 556),
    chunk (0, 256, 768),
  };
  constexpr ExpectedChunk kRouteOf0[] = {
    chunk (44, 212, 256),
    chunk (0, 256, 468),
  };
  const auto chunks_of_300 = routes_[0].chunks ();
  const auto chunks_of_0 = routes_[1].chunks ();
  expect_chunks (
    "route of 300 samples",
    std::span (chunks_of_300).subspan (chunks_before[0]), kRouteOf300);
  expect_chunks (
    "route of 0 samples", std::span (chunks_of_0).subspan (chunks_before[1]),
    kRouteOf0);
}

// A roll that starts with the flush cycle of a pause prerolls with the
// latency of the graph published before the pause: the flush installs that
// graph before the engine reads the latency
TEST_F (
  EngineLatencyTest,
  RollStartedByTheFlushCyclePrerollsTheLatencyOfThePublishedGraph)
{
  engine_->activate ();
  engine_->set_running (true);
  transport_->request_roll ();

  // Playback without a preroll: no route has a latency
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (256));
  EXPECT_TRUE (QTest::qWaitFor ([this] () {
    return transport_->isRolling ();
  }));

  // A route reports a latency of 300 samples and the graph is published in
  // a pause. The pause is hard: no cycle runs that settles a pause
  // request, which a soft pause waits for
  routes_[0].set_latency (units::samples (300u));
  {
    AudioEngine::ProcessingPauseScope pause (
      *engine_, { .hard_transport_pause = true });
    engine_->graph_dispatcher ().rebuild_graph ();
  }
  // The pause resumed with a roll request. No cycle applied it, and the
  // play state of the main thread is still the request, which the next
  // pause reads as not rolling
  EXPECT_FALSE (transport_->isRolling ());

  std::array<std::size_t, kRouteCount> chunks_before{};
  for (const auto i : std::views::iota (0uz, routes_.size ()))
    {
      chunks_before[i] = routes_[i].chunks ().size ();
    }

  // A second pause before a cycle ran: its flush cycle applies the roll
  // request on the published graph
  {
    AudioEngine::ProcessingPauseScope pause (
      *engine_, { .hard_transport_pause = true });
  }

  // First block after the pause: 256 frames of the preroll of 300, so
  // the playhead stays where it was
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (256));

  // Second block: the last 44 frames of the preroll, then 212 frames of
  // playback
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (468));

  // Third block: playback
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (724));

  // The drains of the rebuilds free the replaced graphs
  run_posted ();

  for (const auto &route : routes_)
    {
      EXPECT_EQ (route.dropped_chunk_count (), 0u);
    }

  // The flush cycle ran one frame of the route with latency, which plays
  // as far ahead of the playhead as its latency is long. The other
  // routes play once it prerolled
  constexpr ExpectedChunk kRouteOf300[] = {
    chunk (0, 1, 256),    chunk (0, 256, 256), chunk (0, 44, 512),
    chunk (44, 212, 556), chunk (0, 256, 768),
  };
  constexpr ExpectedChunk kRouteOf0[] = {
    chunk (44, 212, 256),
    chunk (0, 256, 468),
  };
  const auto chunks_of_300 = routes_[0].chunks ();
  const auto chunks_of_0 = routes_[1].chunks ();
  expect_chunks (
    "route of 300 samples",
    std::span (chunks_of_300).subspan (chunks_before[0]), kRouteOf300);
  expect_chunks (
    "route of 0 samples", std::span (chunks_of_0).subspan (chunks_before[1]),
    kRouteOf0);
}

// A rebuild that suspends processing, requested inside a pause scope,
// takes the engine lock once: the scope releases the lock before it runs
// the function of its caller. The engine processing lock is not recursive,
// so a second acquisition aborts the process
TEST_F (EngineLatencyTest, SuspendedRebuildInsideAPauseAcquiresTheEngineLockOnce)
{
  engine_->activate ();
  engine_->set_running (true);
  const auto                            lock_calls_before = engine_lock_calls_;
  std::array<unsigned int, kRouteCount> prepare_counts{};
  for (const auto i : std::views::iota (0uz, routes_.size ()))
    {
      prepare_counts[i] = routes_[i].prepare_count ();
    }

  engine_->with_paused_processing ([this] () {
    engine_->graph_dispatcher ().rebuild_graph_while_suspended ();
  });

  // The rebuild took the engine lock once and prepared every node again,
  // and the engine runs again
  EXPECT_EQ (engine_lock_calls_, lock_calls_before + 1);
  for (const auto i : std::views::iota (0uz, routes_.size ()))
    {
      EXPECT_EQ (routes_[i].prepare_count (), prepare_counts[i] + 1);
    }
  EXPECT_TRUE (engine_->running ());
}

// A route that reports a latency while the transport rolls, with the
// graph published without a pause, reads as far ahead of the playhead as
// its latency from the next buffer on: its output stays aligned with the
// routes whose latency did not change
TEST_F (EngineLatencyTest, LatencyReportedWhileRollingKeepsTheRoutesAligned)
{
  engine_->activate ();
  engine_->set_running (true);
  transport_->request_roll ();
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  ASSERT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (256));

  // A route reports a latency of 300 samples; the graph is published
  // while the transport rolls
  routes_[0].set_latency (units::samples (300u));
  engine_->graph_dispatcher ().rebuild_graph ();

  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (512));
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (768));

  // The drain frees the replaced graph
  run_posted ();

  for (const auto &route : routes_)
    {
      EXPECT_EQ (route.dropped_chunk_count (), 0u);
    }

  // The route with latency reads 300 samples ahead of the playhead from
  // the first buffer on the new graph; the other routes read at the
  // playhead
  constexpr ExpectedChunk kRouteOf300[] = {
    chunk (0, 256, 556),
    chunk (0, 256, 812),
  };
  constexpr ExpectedChunk kRouteOf0[] = {
    chunk (0, 256, 256),
    chunk (0, 256, 512),
  };
  const auto chunks_of_300 = routes_[0].chunks ();
  const auto chunks_of_0 = routes_[1].chunks ();
  expect_chunks (
    "route of 300 samples", std::span (chunks_of_300).subspan (1u), kRouteOf300);
  expect_chunks (
    "route of 0 samples", std::span (chunks_of_0).subspan (1u), kRouteOf0);
}

// A route that reports a latency that exceeds the preroll while the
// preroll of the roll runs, with the graph published without a pause,
// reads as far ahead as its latency allows once the preroll ends
TEST_F (EngineLatencyTest, LatencyReportedDuringThePrerollKeepsTheRoutesAligned)
{
  routes_[0].set_latency (units::samples (300u));

  engine_->activate ();
  engine_->set_running (true);
  transport_->request_roll ();

  // First block: 256 frames of the preroll of 300. Only the route with
  // latency reads
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (0));

  // Another route reports a latency of 500 samples, more than the
  // preroll; the graph is published during the preroll
  routes_[1].set_latency (units::samples (500u));
  engine_->graph_dispatcher ().rebuild_graph ();

  // Second block: the last 44 frames of the preroll, then 212 frames of
  // playback
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (212));
  // Third block: playback
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
  EXPECT_EQ (
    transport_->playhead_position_in_audio_thread (), units::samples (468));

  // The drain frees the replaced graph
  run_posted ();

  for (const auto &route : routes_)
    {
      EXPECT_EQ (route.dropped_chunk_count (), 0u);
    }

  // During the preroll a route reads as far ahead as its latency exceeds
  // the preroll left; afterwards as far as its latency. The third route
  // reads at the playhead once the preroll ended
  constexpr ExpectedChunk kRouteOf300[] = {
    chunk (0, 256, 0),
    chunk (0, 44, 256),
    chunk (44, 212, 300),
    chunk (0, 256, 512),
  };
  constexpr ExpectedChunk kRouteOf500[] = {
    chunk (0, 44, 456),
    chunk (44, 212, 500),
    chunk (0, 256, 712),
  };
  constexpr ExpectedChunk kRouteOf0[] = {
    chunk (44, 212, 0),
    chunk (0, 256, 212),
  };
  expect_chunks ("route of 300 samples", routes_[0].chunks (), kRouteOf300);
  expect_chunks ("route of 500 samples", routes_[1].chunks (), kRouteOf500);
  expect_chunks ("route of 0 samples", routes_[2].chunks (), kRouteOf0);
}

// A change of the MIDI devices runs in a pause: the handler of the
// change takes the engine lock once and prepares every node again
TEST_F (EngineLatencyTest, MidiDeviceChangeRebuildsTheGraphInsideAPause)
{
  engine_->activate ();
  engine_->set_running (true);
  const auto                            lock_calls_before = engine_lock_calls_;
  std::array<unsigned int, kRouteCount> prepare_counts{};
  for (const auto i : std::views::iota (0uz, routes_.size ()))
    {
      prepare_counts[i] = routes_[i].prepare_count ();
    }

  midi_interface_.simulate_device_change (
    {
      { u8"Test device", std::make_shared<dsp::MidiDeviceBuffer> () }
  });

  // The engine runs again, the rebuild of the handler took the engine
  // lock once and prepared every node again
  EXPECT_TRUE (engine_->running ());
  EXPECT_EQ (engine_lock_calls_, lock_calls_before + 1);
  for (const auto i : std::views::iota (0uz, routes_.size ()))
    {
      EXPECT_EQ (routes_[i].prepare_count (), prepare_counts[i] + 1);
    }

  // The cycles run on the rebuilt graph
  ASSERT_EQ (
    process_block (), AudioEngine::ProcessReturnStatus::ProcessCompleted);
}

} // namespace

} // namespace zrythm::dsp
