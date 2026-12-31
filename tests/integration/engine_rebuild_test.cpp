// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

/**
 * @file
 * Integration tests for graph rebuilds and tempo map publications of a
 * running engine.
 *
 * The engine runs a real dispatcher and scheduler over registered
 * processables, which the generations hold as they do in a project. One
 * thread drives the cycles through AudioEngine::process(); the test
 * thread rebuilds the graph or changes the tempo map meanwhile.
 */

#include <atomic>
#include <cassert>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <semaphore>
#include <span>
#include <thread>
#include <utility>
#include <vector>

#if defined(__has_feature) && __has_feature(realtime_sanitizer)
#  include <sanitizer/rtsan_interface.h>
#endif

#include "dsp/engine.h"
#include "dsp/graph.h"
#include "dsp/graph_builder.h"
#include "dsp/graph_dispatcher.h"
#include "dsp/graph_node.h"
#include "dsp/itransport.h"
#include "dsp/processable_reference.h"
#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/transport.h"
#include "utils/object_registry.h"
#include "utils/qt.h"
#include "utils/registry_utils.h"
#include "utils/typed_uuid_reference.h"
#include "utils/units.h"
#include "utils/utf8_string.h"
#include "utils/uuid_identifiable_object.h"

#include "helpers/mock_hardware_audio_interface.h"
#include "helpers/mock_hardware_midi_interface.h"
#include "helpers/scoped_juce_qapplication.h"

#include <gtest/gtest.h>

namespace zrythm::dsp
{

namespace rebuild_test
{

DEFINE_UUID_TYPE (CountingProcessableUuid)

/**
 * @brief A registered processable that counts its calls and can hold the
 * cycle that processes it.
 */
class CountingProcessable final
    : public utils::UuidIdentifiableObject,
      public graph::IProcessable
{
public:
  DEFINE_UUID_IDENTITY (CountingProcessableUuid)

  explicit CountingProcessable (std::shared_ptr<std::atomic<bool>> destroyed)
      : destroyed_ (std::move (destroyed))
  {
  }

  CountingProcessable (const CountingProcessable &) = delete;
  CountingProcessable &operator= (const CountingProcessable &) = delete;
  CountingProcessable (CountingProcessable &&) = delete;
  CountingProcessable &operator= (CountingProcessable &&) = delete;

  ~CountingProcessable () override
  {
    destroyed_->store (true, std::memory_order_release);
  }

  utils::Utf8String get_node_name () const override { return u8"counting"; }

  void
  prepare_for_processing_impl (units::sample_rate_t, units::sample_u32_t) override
  {
    ++prepare_count_;
  }

  void release_resources () override { ++release_count_; }

  void process_block (
    const graph::NodeWiring &,
    graph::ProcessBlockInfo,
    const ITransport &,
    const TempoMap &tempo_map) noexcept override
  {
    last_base_bpm_.store (
      tempo_map.base_bpm ().in (units::bpm), std::memory_order_relaxed);
    process_count_.fetch_add (1, std::memory_order_relaxed);
    if (block_once_.exchange (false, std::memory_order_acq_rel))
      {
        blocked_.release ();
        // Holding a cycle is a test device: the wait blocks the graph
        // thread on purpose until the test proceeds
#if defined(__has_feature) && __has_feature(realtime_sanitizer)
        __rtsan::ScopedDisabler disabler;
#endif
        proceed_.acquire ();
        base_bpm_after_hold_.store (
          tempo_map.base_bpm ().in (units::bpm), std::memory_order_relaxed);
        held_cycle_ended_.store (true, std::memory_order_release);
      }
  }

  /** Process calls so far. */
  std::atomic<unsigned int> process_count_{ 0 };
  /** The base tempo of the tempo map of the last process call. */
  std::atomic<double> last_base_bpm_{ 120.0 };
  /** The base tempo that the held cycle reads once its hold ended. */
  std::atomic<double> base_bpm_after_hold_{ 0.0 };
  /** Whether the cycle that the processable held ended. */
  std::atomic<bool> held_cycle_ended_{ false };
  /** Preparations and releases so far (main thread only). */
  unsigned int prepare_count_{};
  unsigned int release_count_{};

  /** Set by the test: the next process call holds its cycle until
   * @ref proceed_ is released. The semaphore counts: the test and the
   * guard of the test may both release it. */
  std::atomic<bool>         block_once_{ false };
  std::binary_semaphore     blocked_{ 0 };
  std::counting_semaphore<> proceed_{ 0 };

  /** Holds no cycle any more and lets a cycle that is held return. */
  void unblock ()
  {
    block_once_.store (false, std::memory_order_relaxed);
    proceed_.release ();
  }

private:
  std::shared_ptr<std::atomic<bool>> destroyed_;
};

} // namespace rebuild_test

namespace
{

using rebuild_test::CountingProcessable;
using namespace std::chrono_literals;

/** A graph with one node for each processable of a list, and no edges. */
class NodesGraphBuilder final : public graph::IGraphBuilder
{
public:
  explicit NodesGraphBuilder (std::vector<graph::IProcessable *> &nodes)
      : nodes_ (&nodes)
  {
  }

  void build_graph_impl (graph::Graph &graph) override
  {
    for (auto * node : *nodes_)
      {
        graph.add_node_for_processable (*node);
      }
  }

private:
  std::vector<graph::IProcessable *> * nodes_{};
};

/** Waits until @p condition holds. The bound only decides when a failure
 * is reported. */
bool
wait_until (const std::function<bool ()> &condition)
{
  const auto deadline = std::chrono::steady_clock::now () + 5s;
  while (!condition ())
    {
      if (std::chrono::steady_clock::now () >= deadline)
        {
          return false;
        }
      std::this_thread::yield ();
    }
  return true;
}

/** Lets a cycle that the processable holds return when the scope ends,
 * also when an assertion ended the test. */
class UnblockOnExit
{
public:
  explicit UnblockOnExit (CountingProcessable &processable)
      : processable_ (processable)
  {
  }

  UnblockOnExit (const UnblockOnExit &) = delete;
  UnblockOnExit &operator= (const UnblockOnExit &) = delete;

  ~UnblockOnExit () { processable_.unblock (); }

private:
  CountingProcessable &processable_;
};

class EngineRebuildTest
    : public ::testing::Test,
      protected test_helpers::ScopedJuceQApplication
{
protected:
  /** A processable of the test, with the reference of the test on it. */
  struct Node
  {
    std::optional<utils::TypedUuidReference<CountingProcessable>> reference;
    CountingProcessable *                                         processable{};
    std::shared_ptr<std::atomic<bool>>                            destroyed;
  };

  /** A new registered processable. The reference of the test is the only
   * one on it until a generation holds it. */
  Node new_node ()
  {
    Node node;
    node.destroyed = std::make_shared<std::atomic<bool>> (false);
    node.reference.emplace (
      utils::create_object<CountingProcessable> (registry_, node.destroyed));
    // No Q_OBJECT: the target has no moc, so the object is cast
    node.processable =
      dynamic_cast<CountingProcessable *> (node.reference->get_object_base ());
    assert (node.processable != nullptr);
    return node;
  }

  void SetUp () override
  {
    tempo_map_ = std::make_unique<TempoMap> (units::sample_rate (48000));
    tempo_map_wrapper_ = std::make_unique<TempoMapWrapper> (*tempo_map_);
    transport_ =
      std::make_unique<Transport> (*tempo_map_wrapper_, config_provider_);

    // The engine-lock function of the dispatcher reaches the engine: it
    // is constructed after the dispatcher
    graph_dispatcher_ = std::make_unique<DspGraphDispatcher> (
      std::make_unique<NodesGraphBuilder> (graph_nodes_),
      [this] (const graph::Graph &) {
        return std::span<graph::IProcessable *> (graph_nodes_);
      },
      hw_interface_,
      [this] (const std::function<void ()> &func) {
        ++engine_lock_calls_;
        engine_->run_with_processing_suspended (func);
      },
      [] (std::function<void ()> func) { func (); },
      dsp::acquire_processable_reference,
      [this] (std::function<void ()> func, std::chrono::nanoseconds /*delay*/) {
        posted_.push_back (std::move (func));
      });
    engine_ = utils::make_qobject_unique<AudioEngine> (
      *transport_, hw_interface_, midi_interface_, *graph_dispatcher_,
      *tempo_map_wrapper_);
  }

  void TearDown () override
  {
    stop_processing ();
    // The posted functions refer to the dispatcher
    posted_.clear ();
  }

  /** Processes blocks on a thread until @ref stop_processing(). Every
   * block that does not complete is counted. */
  void start_processing ()
  {
    stop_.store (false);
    processing_ = std::jthread ([this] {
      while (!stop_.load (std::memory_order_relaxed))
        {
          auto lock = engine_->get_processing_lock ();
          if (
            engine_->process (lock, block_length_)
            != AudioEngine::ProcessReturnStatus::ProcessCompleted)
            {
              ++failed_blocks_;
            }
        }
    });
  }

  void stop_processing ()
  {
    stop_.store (true);
    if (processing_.joinable ())
      {
        processing_.join ();
      }
  }

  /** Processes one block on the test thread. */
  void process_block ()
  {
    auto lock = engine_->get_processing_lock ();
    ASSERT_EQ (
      engine_->process (lock, block_length_),
      AudioEngine::ProcessReturnStatus::ProcessCompleted);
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

  /** The processables of the next build. Changed between rebuilds only. */
  std::vector<graph::IProcessable *> graph_nodes_;

  /** Outlives the references of the generations and of the test. */
  utils::ObjectRegistry               registry_;
  std::unique_ptr<DspGraphDispatcher> graph_dispatcher_;
  /**
   * @brief Constructed last of the engine's dependencies: it is destroyed
   * before the dispatcher, whose engine-lock function reaches it while the
   * engine's stop callback clears the graph.
   */
  utils::QObjectUniquePtr<AudioEngine> engine_;

  /** The functions posted to the main thread, most recent last. Declared
   * after the dispatcher: they refer to it. */
  std::vector<std::function<void ()>> posted_;

  std::jthread              processing_;
  std::atomic<bool>         stop_{ false };
  std::atomic<unsigned int> failed_blocks_{ 0 };

  /** How many times the dispatcher asked for the engine lock. */
  unsigned int engine_lock_calls_{};
};

// A rebuild while cycles run takes no engine lock and every cycle completes.
// The node that left the graph is released by the drain the rebuild posted,
// and it is deleted with the reference of the test
TEST_F (EngineRebuildTest, RebuildWhileCyclesRunTakesNoEngineLock)
{
  const auto a = new_node ();
  auto       b = new_node ();
  const auto c = new_node ();
  graph_nodes_ = { a.processable, b.processable };

  engine_->activate ();
  engine_->set_running (true);

  // The activation built the graph: each node is prepared once
  EXPECT_EQ (a.processable->prepare_count_, 1u);
  EXPECT_EQ (b.processable->prepare_count_, 1u);
  EXPECT_EQ (engine_lock_calls_, 0u);

  start_processing ();
  ASSERT_TRUE (wait_until ([&] {
    return a.processable->process_count_ >= 10u;
  }));

  // b leaves the graph, c enters it
  graph_nodes_ = { a.processable, c.processable };
  engine_->graph_dispatcher ().rebuild_graph ();

  // From the first cycle that starts after the publish on, c processes
  // and b does not
  ASSERT_TRUE (wait_until ([&] {
    return c.processable->process_count_ >= 10u;
  }));
  const auto processes_of_b = b.processable->process_count_.load ();
  ASSERT_TRUE (wait_until ([&] {
    return a.processable->process_count_ >= 200u;
  }));
  EXPECT_EQ (b.processable->process_count_, processes_of_b);

  stop_processing ();
  EXPECT_EQ (failed_blocks_, 0u);

  // The drain of the rebuild did not run yet: b is still prepared
  EXPECT_EQ (b.processable->release_count_, 0u);
  run_posted ();
  EXPECT_EQ (b.processable->release_count_, 1u);
  EXPECT_EQ (a.processable->release_count_, 0u);
  EXPECT_EQ (c.processable->release_count_, 0u);
  EXPECT_EQ (engine_lock_calls_, 0u);

  // b lives as long as the test holds its reference
  EXPECT_FALSE (b.destroyed->load ());
  b.reference.reset ();
  EXPECT_TRUE (wait_until ([&] { return b.destroyed->load (); }));
}

// A cycle that runs when a rebuild publishes finishes on the graph it
// started with, and the next cycle runs the published graph
TEST_F (EngineRebuildTest, CycleInProgressFinishesOnItsGeneration)
{
  const auto a = new_node ();
  const auto b = new_node ();
  const auto c = new_node ();
  graph_nodes_ = { a.processable, b.processable };

  engine_->activate ();
  engine_->set_running (true);
  start_processing ();
  ASSERT_TRUE (wait_until ([&] {
    return a.processable->process_count_ >= 10u;
  }));

  // A cycle is held inside its process call of a. The guard ends the
  // hold also when an assertion ends the test
  const UnblockOnExit unblock_on_exit (*a.processable);
  a.processable->block_once_ = true;
  ASSERT_TRUE (a.processable->blocked_.try_acquire_for (5s))
    << "no cycle processed a";
  const auto processes_of_a = a.processable->process_count_.load ();
  const auto processes_of_b = b.processable->process_count_.load ();

  // b leaves the graph and c enters it while the cycle is held
  graph_nodes_ = { a.processable, c.processable };
  engine_->graph_dispatcher ().rebuild_graph ();
  EXPECT_EQ (c.processable->prepare_count_, 1u);

  a.processable->proceed_.release ();

  // The held cycle ends: b processes in it at most once more, then never
  ASSERT_TRUE (wait_until ([&] {
    return a.processable->process_count_ >= processes_of_a + 20u;
  }));
  const auto processes_of_b_after = b.processable->process_count_.load ();
  EXPECT_LE (processes_of_b_after, processes_of_b + 1);
  ASSERT_TRUE (wait_until ([&] {
    return a.processable->process_count_ >= processes_of_a + 200u;
  }));
  EXPECT_EQ (b.processable->process_count_, processes_of_b_after);
  EXPECT_GT (c.processable->process_count_, 0u);

  stop_processing ();
  EXPECT_EQ (failed_blocks_, 0u);
}

// A change of the tempo map while the cycles run reaches the nodes from
// the next buffer on. Every block completes and the engine keeps running
TEST_F (EngineRebuildTest, CyclesReadTheTempoMapPublishedLast)
{
  const auto a = new_node ();
  graph_nodes_ = { a.processable };

  engine_->activate ();
  engine_->set_running (true);
  start_processing ();
  ASSERT_TRUE (wait_until ([&] {
    return a.processable->process_count_ >= 10u;
  }));
  EXPECT_DOUBLE_EQ (a.processable->last_base_bpm_.load (), 120.0);

  tempo_map_wrapper_->setBaseBpm (150.0);

  ASSERT_TRUE (wait_until ([&] {
    return a.processable->last_base_bpm_.load () == 150.0;
  }));
  stop_processing ();
  EXPECT_EQ (failed_blocks_, 0u);
  EXPECT_EQ (engine_lock_calls_, 0u);
  EXPECT_TRUE (engine_->running ());
}

// A cycle that runs when the map of the project changes finishes on the
// tempo map version it started with
TEST_F (EngineRebuildTest, CycleInProgressKeepsTheTempoMapVersionItStartedWith)
{
  const auto a = new_node ();
  graph_nodes_ = { a.processable };

  engine_->activate ();
  engine_->set_running (true);
  start_processing ();
  ASSERT_TRUE (wait_until ([&] {
    return a.processable->process_count_ >= 10u;
  }));

  // A cycle is held inside its process call of a. The guard ends the
  // hold also when an assertion ends the test
  const UnblockOnExit unblock_on_exit (*a.processable);
  a.processable->block_once_ = true;
  ASSERT_TRUE (a.processable->blocked_.try_acquire_for (5s))
    << "no cycle processed a";
  // The held cycle read the version before the change
  EXPECT_DOUBLE_EQ (a.processable->last_base_bpm_.load (), 120.0);

  // The map of the project changes while the cycle is held, and the
  // wrapper reports the change: its publication waits for the cycle. A
  // thread ends the hold once the map changed, so the node reads the
  // map again after the change
  std::atomic<bool> map_changed{ false };
  std::jthread      releaser ([&] {
    wait_until ([&] { return map_changed.load (); });
    a.processable->proceed_.release ();
  });
  tempo_map_->set_base_bpm (units::bpm (150.0));
  map_changed.store (true);
  tempo_map_wrapper_->rebuildWrappers ();
  releaser.join ();

  // The held cycle ended
  ASSERT_TRUE (wait_until ([&] {
    return a.processable->held_cycle_ended_.load ();
  }));
  // The held cycle still read the version it started with once its hold
  // ended, although the map of the project changed before that
  EXPECT_DOUBLE_EQ (a.processable->base_bpm_after_hold_.load (), 120.0);
  EXPECT_EQ (engine_lock_calls_, 0u);

  // The cycles that follow read the new version
  ASSERT_TRUE (wait_until ([&] {
    return a.processable->last_base_bpm_.load () == 150.0;
  }));
  stop_processing ();
  EXPECT_EQ (failed_blocks_, 0u);
}

// A publication of the tempo map returns once the buffer in progress
// ended
TEST_F (EngineRebuildTest, TempoMapPublicationWaitsForTheBufferInProgress)
{
  const auto a = new_node ();
  graph_nodes_ = { a.processable };

  engine_->activate ();
  engine_->set_running (true);
  start_processing ();
  ASSERT_TRUE (wait_until ([&] {
    return a.processable->process_count_ >= 10u;
  }));

  // A cycle is held inside its process call of a. The guard ends the
  // hold also when an assertion ends the test
  const UnblockOnExit unblock_on_exit (*a.processable);
  a.processable->block_once_ = true;
  ASSERT_TRUE (a.processable->blocked_.try_acquire_for (5s))
    << "no cycle processed a";

  // A thread ends the hold after it noted whether the publication
  // returned meanwhile. The publication cannot return while the cycle is
  // held: the bound only decides when a returned publication is reported
  std::atomic<bool>     publication_calling{ false };
  std::binary_semaphore publication_finished{ 0 };
  bool                  returned_while_held = false;
  std::jthread          releaser ([&] {
    wait_until ([&] { return publication_calling.load (); });
    returned_while_held = publication_finished.try_acquire_for (200ms);
    a.processable->proceed_.release ();
  });
  publication_calling.store (true);
  tempo_map_wrapper_->setBaseBpm (150.0);
  publication_finished.release ();
  releaser.join ();

  EXPECT_FALSE (returned_while_held);
  EXPECT_TRUE (a.processable->held_cycle_ended_.load ());
  EXPECT_EQ (engine_lock_calls_, 0u);

  // The cycles that follow read the new version
  ASSERT_TRUE (wait_until ([&] {
    return a.processable->last_base_bpm_.load () == 150.0;
  }));
  stop_processing ();
  EXPECT_EQ (failed_blocks_, 0u);
}

// A drain that runs before a cycle installed the published graph frees
// nothing and posts itself again. After the cycle, the drain frees the
// replaced graph and posts nothing
TEST_F (EngineRebuildTest, DrainRunsAgainAfterACycleInstallsThePublishedGraph)
{
  const auto a = new_node ();
  const auto b = new_node ();
  graph_nodes_ = { a.processable, b.processable };

  engine_->activate ();
  engine_->set_running (true);
  process_block ();

  graph_nodes_ = { a.processable };
  engine_->graph_dispatcher ().rebuild_graph ();
  ASSERT_EQ (posted_.size (), 1u);

  // No cycle ran since the publish
  run_posted ();
  EXPECT_EQ (b.processable->release_count_, 0u);
  EXPECT_EQ (posted_.size (), 1u);

  process_block ();
  EXPECT_EQ (b.processable->release_count_, 0u);

  // The drain frees the replaced graph
  run_posted ();
  EXPECT_EQ (b.processable->release_count_, 1u);
  EXPECT_EQ (a.processable->release_count_, 0u);
  EXPECT_TRUE (posted_.empty ());
}

// A rebuild that installs the graph while processing is suspended takes
// the engine lock once and prepares every node again. The new graph is
// installed when the rebuild returns
TEST_F (EngineRebuildTest, RebuildWhileSuspendedPreparesEveryNodeAgain)
{
  const auto a = new_node ();
  const auto b = new_node ();
  const auto c = new_node ();
  graph_nodes_ = { a.processable, b.processable };

  engine_->activate ();
  engine_->set_running (true);
  ASSERT_EQ (engine_lock_calls_, 0u);

  graph_nodes_ = { a.processable, c.processable };
  engine_->graph_dispatcher ().rebuild_graph_while_suspended ();

  EXPECT_EQ (engine_lock_calls_, 1u);
  EXPECT_EQ (a.processable->release_count_, 1u);
  EXPECT_EQ (a.processable->prepare_count_, 2u);
  EXPECT_EQ (b.processable->release_count_, 1u);
  EXPECT_EQ (c.processable->prepare_count_, 1u);
  EXPECT_EQ (posted_.size (), 0u);

  const auto processes_of_b = b.processable->process_count_.load ();
  process_block ();
  EXPECT_EQ (b.processable->process_count_, processes_of_b);
  EXPECT_GT (c.processable->process_count_, 0u);
}

} // namespace

} // namespace zrythm::dsp
