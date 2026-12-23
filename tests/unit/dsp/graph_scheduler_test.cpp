// SPDX-FileCopyrightText: © 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <future>
#include <memory>
#include <mutex>
#include <ranges>
#include <thread>
#include <vector>

#include "dsp/graph.h"
#include "dsp/graph_scheduler.h"
#include "dsp/graph_thread.h"
#include "dsp/processable_reference.h"
#include "utils/exceptions.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/utf8_string.h"

#include "./graph_helpers.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace testing;
using namespace std::chrono_literals;
using zrythm::utils::ZrythmException;

namespace zrythm::dsp::graph
{

/** Processable that counts the calls of the scheduler. */
class CountingProcessable final : public IProcessable
{
public:
  utils::Utf8String get_node_name () const override
  {
    return utils::Utf8String (u8"counting");
  }

  void
  prepare_for_processing_impl (units::sample_rate_t, units::sample_u32_t) override
  {
    ++prepared_;
  }

  void release_resources () override { released_.store (true); }

  void process_block (
    const NodeWiring &,
    dsp::graph::ProcessBlockInfo,
    const dsp::ITransport &,
    const dsp::TempoMap &) noexcept override
  {
    if (released_.load (std::memory_order_relaxed))
      {
        ++processed_after_release_;
      }
    ++processed_;
    if (cycle_counter_ != nullptr)
      {
        cycle_counter_->fetch_add (1, std::memory_order_relaxed);
      }
  }

  /** Counter that every process call increments, or null. */
  std::atomic<int> * cycle_counter_{ nullptr };

  std::atomic<int>  prepared_{ 0 };
  std::atomic<int>  processed_{ 0 };
  std::atomic<bool> released_{ false };
  std::atomic<int>  processed_after_release_{ 0 };
};

/**
 * @brief A cycle that runs @p processable in a chain of three nodes, where
 * every node waits until the test releases it.
 */
class BlockedCycle
{
public:
  explicit BlockedCycle (zrythm::dsp::graph_test::MockProcessable &processable)
  {
    ON_CALL (processable, process_block (_, _, _, _))
      .WillByDefault ([this] (const auto &, auto, auto &, auto &) {
        std::unique_lock lock (mutex_);
        node_started_ = true;
        cv_.notify_all ();
        cv_.wait (lock, [this] { return node_released_; });
      });
  }

  /** Waits until the first node of the cycle is processing. */
  void wait_until_node_started ()
  {
    std::unique_lock lock (mutex_);
    cv_.wait (lock, [this] { return node_started_; });
  }

  /** Lets the nodes of the cycle return. */
  void release_node ()
  {
    std::unique_lock lock (mutex_);
    node_released_ = true;
    cv_.notify_all ();
  }

private:
  std::mutex              mutex_;
  std::condition_variable cv_;
  bool                    node_started_{ false };
  bool                    node_released_{ false };
};

class GraphSchedulerTest : public ::testing::Test
{
protected:
  // NiceMock: the tests state the calls they expect
  using MockProcessable = NiceMock<zrythm::dsp::graph_test::MockProcessable>;
  using MockTransport = NiceMock<zrythm::dsp::graph_test::MockTransport>;

  /** A new mock. It outlives the scheduler, which releases nodes when it
   * is destroyed. */
  MockProcessable &new_processable ()
  {
    auto processable = std::make_unique<MockProcessable> ();
    ON_CALL (*processable, get_node_name ())
      .WillByDefault (Return (u8"test_node"));
    ON_CALL (*processable, get_single_playback_latency ())
      .WillByDefault (Return (units::samples (0)));
    ON_CALL (*processable, prepare_for_processing_impl (_, _))
      .WillByDefault (Return ());
    ON_CALL (*processable, release_resources ()).WillByDefault (Return ());
    processables_.push_back (std::move (processable));
    return *processables_.back ();
  }

  void SetUp () override
  {
    transport_ = std::make_unique<MockTransport> ();
    ON_CALL (*transport_, play_state ())
      .WillByDefault (Return (ITransport::PlayState::Paused));
    ON_CALL (*transport_, playhead_position_in_audio_thread ())
      .WillByDefault (Return (units::samples (0)));
    ON_CALL (*transport_, loop_enabled ()).WillByDefault (Return (false));
    ON_CALL (*transport_, punch_enabled ()).WillByDefault (Return (false));
    ON_CALL (*transport_, recording_enabled ()).WillByDefault (Return (false));
    ON_CALL (*transport_, recording_preroll_frames_remaining ())
      .WillByDefault (Return (units::samples (0)));
    ON_CALL (*transport_, metronome_countin_frames_remaining ())
      .WillByDefault (Return (units::samples (0)));
    ON_CALL (*transport_, loop_range_positions ())
      .WillByDefault (
        Return (std::make_pair (units::samples (0), units::samples (48000))));
    ON_CALL (*transport_, punch_range_positions ())
      .WillByDefault (
        Return (std::make_pair (units::samples (0), units::samples (48000))));
    processable_ = &new_processable ();
    other_processable_ = &new_processable ();
    scheduler_ = std::make_unique<GraphScheduler> (
      graph_test::take_no_reference (registry_),
      [] (std::function<void ()> func) { func (); }, sample_rate_,
      block_length_);

    tempo_map_ = std::make_unique<dsp::TempoMap> (sample_rate_);
  }

  /** A registered processable of @ref registry_ that the test holds a
   * reference on. */
  struct RegisteredProcessableHandle
  {
    std::optional<utils::TypedUuidReference<graph_test::RegisteredProcessable>>
                                        reference;
    graph_test::RegisteredProcessable * processable{};

    QUuid uuid () const { return processable->raw_uuid (); }
  };

  /** A new registered processable. The reference of the test is the only
   * one on it until a generation holds it. */
  RegisteredProcessableHandle new_registered_processable ()
  {
    auto reference =
      utils::create_object<graph_test::RegisteredProcessable> (registry_);
    auto * processable = &graph_test::get_registered_processable (reference);
    return { .reference = std::move (reference), .processable = processable };
  }

  /** Replaces the scheduler with one that holds its processables in @ref
   * registry_, as the scheduler of a project does. */
  void hold_references ()
  {
    scheduler_ = std::make_unique<GraphScheduler> (
      dsp::acquire_processable_reference,
      [] (std::function<void ()> func) { func (); }, sample_rate_,
      block_length_);
  }

  /** A chain of @p num_nodes nodes that all process @p processable. */
  static FinalizedGraph create_chain (IProcessable &processable, int num_nodes)
  {
    Graph       graph;
    GraphNode * prev = nullptr;
    for (const auto i : std::views::iota (0, num_nodes))
      {
        auto * node =
          graph.add_node (std::make_unique<GraphNode> (i, processable));
        if (prev != nullptr)
          {
            graph.connect (*prev, *node);
          }
        prev = node;
      }

    return std::move (graph).finalize ();
  }

  /** A chain of two nodes: @p first feeds @p second. */
  static FinalizedGraph create_pair (IProcessable &first, IProcessable &second)
  {
    Graph  graph;
    auto * first_node = graph.add_node (std::make_unique<GraphNode> (0, first));
    auto * second_node =
      graph.add_node (std::make_unique<GraphNode> (1, second));
    graph.connect (*first_node, *second_node);
    return std::move (graph).finalize ();
  }

  /** Publishes a chain of @p num_nodes nodes that process @p processable. */
  void publish (IProcessable &processable, int num_nodes)
  {
    scheduler_->publish_generation (
      create_chain (processable, num_nodes), sample_rate_, block_length_);
  }

  /** Replaces the installed generation with a chain of @p num_nodes nodes
   * that process @p processable, while no cycle runs. */
  void replace_while_suspended (IProcessable &processable, int num_nodes)
  {
    scheduler_->replace_generation_while_suspended (
      create_chain (processable, num_nodes), sample_rate_, block_length_);
  }

  /** Runs one cycle of the full block length on the installed
   * generation. */
  void run_cycle_on_the_installed_graph ()
  {
    scheduler_->run_cycle (
      dsp::graph::ProcessBlockInfo::from_position_and_nframes (
        units::samples (0), block_length_),
      units::samples (0), *transport_, *tempo_map_);
  }

  /** Runs one cycle as the engine does: installs the generation
   * published last, then runs the cycle. */
  void run_cycle ()
  {
    scheduler_->install_pending_generation ();
    run_cycle_on_the_installed_graph ();
  }

  /** Names of the prepare and release calls on @ref processable_, in
   * order. */
  void log_calls ()
  {
    ON_CALL (*processable_, prepare_for_processing_impl (_, _))
      .WillByDefault ([this] { calls_.push_back ("prepare"); });
    ON_CALL (*processable_, release_resources ()).WillByDefault ([this] {
      calls_.push_back ("release");
    });
  }

  /** Declared before the scheduler so that they outlive it: the scheduler
   * releases nodes when it is destroyed. */
  std::vector<std::string>       calls_;
  units::sample_rate_t           sample_rate_{ units::sample_rate (48000) };
  static constexpr auto          block_length_{ units::samples (256u) };
  std::unique_ptr<MockTransport> transport_;
  std::vector<std::unique_ptr<MockProcessable>> processables_;
  MockProcessable *                             processable_{};
  MockProcessable *                             other_processable_{};
  /** Declared before the scheduler so that it outlives it: the scheduler
   * releases references in it when it is destroyed. */
  utils::ObjectRegistry           registry_;
  std::unique_ptr<GraphScheduler> scheduler_;
  std::unique_ptr<dsp::TempoMap>  tempo_map_;
};

TEST_F (GraphSchedulerTest, ThreadStartAndTermination)
{
  scheduler_->start_threads (2);
  EXPECT_FALSE (scheduler_->contains_thread (current_thread_id.get ()));
  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, TerminateWithoutStartedThreads)
{
  // No thread was created or started
  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, CycleWithoutNodesCompletes)
{
  scheduler_->start_threads (2);

  std::promise<void> cycle_done;
  std::jthread       cycle ([&] {
    run_cycle ();
    cycle_done.set_value ();
  });

  // The bound only decides when the failure is reported
  EXPECT_EQ (cycle_done.get_future ().wait_for (5s), std::future_status::ready)
    << "a cycle on the empty generation did not complete";
  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, ProcessingCycle)
{
  EXPECT_CALL (*processable_, process_block (_, _, _, _))
    .Times (3); // Once for each node

  publish (*processable_, 3);
  scheduler_->start_threads (2);
  run_cycle ();

  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, MultiThreadedProcessing)
{
  std::atomic<int> process_count{ 0 };
  ON_CALL (*processable_, process_block (_, _, _, _))
    .WillByDefault ([&] (const auto &, auto, auto &, auto &) {
      process_count++;
    });

  publish (*processable_, 3);
  scheduler_->start_threads (4);
  run_cycle ();

  EXPECT_EQ (process_count, 3);
  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, NodeTriggeringOrder)
{
  std::vector<int> process_order;
  std::mutex       mutex;
  ON_CALL (*processable_, process_block (_, _, _, _))
    .WillByDefault ([&] (const auto &, auto, auto &, auto &) {
      std::lock_guard<std::mutex> lock (mutex);
      process_order.push_back (static_cast<int> (process_order.size ()));
    });

  publish (*processable_, 3);
  scheduler_->start_threads (1); // Single thread to ensure deterministic order
  run_cycle ();

  EXPECT_THAT (process_order, ElementsAre (0, 1, 2));
  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, NodeCanForkJoinDuringProcessingCycle)
{
  static constexpr std::uint32_t kNumTasks = 8;
  struct TaskCounter
  {
    std::array<std::atomic<std::uint32_t>, kNumTasks> counts_{};
    std::atomic<bool>                                 saw_executor_{ false };
    std::atomic<int>                                  rejected_calls_{ 0 };
  };
  TaskCounter counter;

  ON_CALL (*processable_, process_block (_, _, _, _))
    .WillByDefault ([&counter] (const auto &, auto time_nfo, auto &, auto &) {
      auto * executor = time_nfo.fork_join_executor_;
      if (executor == nullptr)
        return;
      counter.saw_executor_.store (true, std::memory_order_relaxed);
      const auto task = [] (void * context, std::uint32_t task_index) noexcept {
        static_cast<TaskCounter *> (context)->counts_[task_index].fetch_add (
          1, std::memory_order_relaxed);
      };
      if (!executor->exec (task, &counter, kNumTasks))
        {
          counter.rejected_calls_.fetch_add (1, std::memory_order_relaxed);
        }
    });

  publish (*processable_, 3);
  scheduler_->start_threads (2);
  run_cycle ();
  scheduler_->terminate_threads ();

  // Each of the 3 nodes must have received a working executor during its
  // process call and completed all of its tasks
  EXPECT_TRUE (counter.saw_executor_.load ());
  EXPECT_EQ (counter.rejected_calls_.load (), 0);
  for (const auto &count : counter.counts_)
    {
      EXPECT_EQ (count.load (), 3);
    }
}

TEST_F (GraphSchedulerTest, PublishDuringCycleReturnsBeforeTheCycleEnds)
{
  BlockedCycle blocked_cycle (*processable_);
  publish (*processable_, 3);
  scheduler_->start_threads (2);

  std::jthread cycle ([this] { run_cycle (); });
  blocked_cycle.wait_until_node_started ();

  std::mutex              mutex;
  std::condition_variable cv;
  bool                    published = false;
  std::jthread            publisher ([&] {
    publish (*other_processable_, 1);
    std::unique_lock lock (mutex);
    published = true;
    cv.notify_all ();
  });

  {
    std::unique_lock lock (mutex);
    /* The bound only decides when the failure is reported */
    EXPECT_TRUE (cv.wait_for (lock, 5s, [&] { return published; }))
      << "publishing a generation waited for the running cycle to end";
    blocked_cycle.release_node ();
  }

  cycle.join ();
  publisher.join ();
  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, PublishedGenerationRunsFromTheNextCycle)
{
  std::atomic<int> installed_processes{ 0 };
  std::atomic<int> published_processes{ 0 };
  ON_CALL (*processable_, process_block (_, _, _, _))
    .WillByDefault ([&] (const auto &, auto, auto &, auto &) {
      ++installed_processes;
    });
  ON_CALL (*other_processable_, process_block (_, _, _, _))
    .WillByDefault ([&] (const auto &, auto, auto &, auto &) {
      ++published_processes;
    });

  publish (*processable_, 3);
  scheduler_->start_threads (2);
  run_cycle ();
  ASSERT_EQ (installed_processes.load (), 3);

  // Published while the threads run, between two cycles
  publish (*other_processable_, 1);
  EXPECT_EQ (scheduler_->get_installed_graph ().nodes ().size (), 3u);

  run_cycle ();
  EXPECT_EQ (published_processes.load (), 1);
  EXPECT_EQ (installed_processes.load (), 3);
  EXPECT_EQ (scheduler_->get_installed_graph ().nodes ().size (), 1u);

  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, PublishDiscardsGenerationThatWasNotInstalled)
{
  EXPECT_CALL (*processable_, prepare_for_processing_impl (_, _)).Times (1);
  EXPECT_CALL (*processable_, release_resources ()).Times (1);
  EXPECT_CALL (*processable_, process_block (_, _, _, _)).Times (0);
  EXPECT_CALL (*other_processable_, process_block (_, _, _, _)).Times (2);

  publish (*processable_, 2);
  // The first generation is not installed by a cycle before this one
  // replaces it: its processable is released
  publish (*other_processable_, 2);
  EXPECT_EQ (scheduler_->get_installed_graph ().nodes ().size (), 0u);

  scheduler_->start_threads (2);
  run_cycle ();
  EXPECT_EQ (scheduler_->get_installed_graph ().nodes ().size (), 2u);

  scheduler_->terminate_threads ();
}

// A cycle runs on the installed generation. A published generation runs
// from the cycles that start after the install, which the engine does
// once before the cycles of a buffer
TEST_F (GraphSchedulerTest, ACycleRunsTheInstalledGenerationUntilTheInstall)
{
  std::atomic<int> installed_processes{ 0 };
  std::atomic<int> published_processes{ 0 };
  ON_CALL (*processable_, process_block (_, _, _, _))
    .WillByDefault ([&] (const auto &, auto, auto &, auto &) {
      ++installed_processes;
    });
  ON_CALL (*other_processable_, process_block (_, _, _, _))
    .WillByDefault ([&] (const auto &, auto, auto &, auto &) {
      ++published_processes;
    });

  publish (*processable_, 3);
  scheduler_->start_threads (2);
  scheduler_->install_pending_generation ();
  run_cycle_on_the_installed_graph ();
  ASSERT_EQ (installed_processes.load (), 3);

  // Published between two cycles: the next cycle still runs the
  // installed generation
  publish (*other_processable_, 1);
  run_cycle_on_the_installed_graph ();
  EXPECT_EQ (installed_processes.load (), 6);
  EXPECT_EQ (published_processes.load (), 0);
  EXPECT_EQ (scheduler_->get_installed_graph ().nodes ().size (), 3u);

  // The install before the next cycle makes it run the published one
  scheduler_->install_pending_generation ();
  run_cycle_on_the_installed_graph ();
  EXPECT_EQ (published_processes.load (), 1);
  EXPECT_EQ (installed_processes.load (), 6);
  EXPECT_EQ (scheduler_->get_installed_graph ().nodes ().size (), 1u);

  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, DrainReleasesTheReplacedGeneration)
{
  std::atomic<bool> installed_released{ false };
  ON_CALL (*processable_, release_resources ()).WillByDefault ([&] {
    installed_released.store (true);
  });
  ON_CALL (*processable_, process_block (_, _, _, _))
    .WillByDefault ([&] (const auto &, auto, auto &, auto &) {
      EXPECT_FALSE (installed_released.load ())
        << "a node of the installed generation was released";
    });

  publish (*processable_, 3);
  scheduler_->start_threads (2);
  run_cycle ();

  // The next cycle runs on the published generation and retires the
  // installed one
  publish (*other_processable_, 1);
  run_cycle ();
  EXPECT_FALSE (installed_released.load ());

  scheduler_->drain_retired_generations ();
  EXPECT_TRUE (installed_released.load ());

  scheduler_->terminate_threads ();
}

// The publish of a generation frees the generations that were replaced
// before it
TEST_F (GraphSchedulerTest, PublishFreesTheGenerationsReplacedBefore)
{
  std::atomic<bool> installed_released{ false };
  ON_CALL (*processable_, release_resources ()).WillByDefault ([&] {
    installed_released.store (true);
  });

  publish (*processable_, 3);
  scheduler_->start_threads (2);
  run_cycle ();

  // The next cycle runs on the published generation and retires the
  // installed one
  publish (*other_processable_, 1);
  run_cycle ();
  ASSERT_FALSE (installed_released.load ());

  publish (*other_processable_, 1);
  EXPECT_TRUE (installed_released.load ());

  scheduler_->terminate_threads ();
}

// A published generation is pending until a cycle installs it, and the
// generation that cycle replaces is retired until the drain frees it
TEST_F (GraphSchedulerTest, AGenerationIsPendingUntilACycleInstallsIt)
{
  scheduler_->start_threads (2);

  EXPECT_FALSE (scheduler_->has_pending_generation ());
  EXPECT_FALSE (scheduler_->has_retired_generations ());

  publish (*other_processable_, 1);
  EXPECT_TRUE (scheduler_->has_pending_generation ());

  // The cycle installs the generation and retires the one it replaces
  run_cycle ();
  EXPECT_FALSE (scheduler_->has_pending_generation ());
  EXPECT_TRUE (scheduler_->has_retired_generations ());

  scheduler_->drain_retired_generations ();
  EXPECT_FALSE (scheduler_->has_retired_generations ());

  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, PublishThatThrowsKeepsTheInstalledGeneration)
{
  std::atomic<int> processes{ 0 };
  ON_CALL (*processable_, process_block (_, _, _, _))
    .WillByDefault ([&] (const auto &, auto, auto &, auto &) { ++processes; });

  publish (*processable_, 1);
  scheduler_->start_threads (2);
  run_cycle ();
  ASSERT_EQ (processes.load (), 1);

  // Preparing the nodes of the published generation fails
  EXPECT_CALL (*other_processable_, prepare_for_processing_impl (_, _))
    .WillOnce (Throw (ZrythmException ("prepare failed")));
  try
    {
      publish (*other_processable_, 2);
      FAIL () << "The publish was expected to throw";
    }
  catch (const ZrythmException &)
    {
    }

  // The published generation is not installed at the next cycle start
  run_cycle ();
  EXPECT_EQ (processes.load (), 2);
  EXPECT_EQ (scheduler_->get_installed_graph ().nodes ().size (), 1u);

  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, PublishThatThrowsReleasesThePreparedNodes)
{
  // Preparing the processable of the second node throws
  EXPECT_CALL (*other_processable_, prepare_for_processing_impl (_, _))
    .WillOnce (Throw (ZrythmException ("prepare failed")));
  // The processable prepared before the throw is released
  EXPECT_CALL (*processable_, release_resources ()).Times (1);
  EXPECT_CALL (*processable_, process_block (_, _, _, _)).Times (0);
  EXPECT_CALL (*other_processable_, process_block (_, _, _, _)).Times (0);

  try
    {
      scheduler_->publish_generation (
        create_pair (*processable_, *other_processable_), sample_rate_,
        block_length_);
      FAIL () << "The publish was expected to throw";
    }
  catch (const ZrythmException &)
    {
    }
}

TEST_F (GraphSchedulerTest, ProcessableOfALiveGenerationIsNotPreparedAgain)
{
  log_calls ();
  replace_while_suspended (*processable_, 2);
  calls_.clear ();

  // The published generation shares the processable with the installed
  // one
  publish (*processable_, 2);
  scheduler_->start_threads (2);

  // The next cycle runs on the published generation and retires the
  // installed one
  run_cycle ();
  scheduler_->drain_retired_generations ();
  EXPECT_THAT (calls_, ElementsAre ());

  // The processable is released when the last generation that holds it
  // is freed
  scheduler_->terminate_threads ();
  scheduler_.reset ();
  EXPECT_THAT (calls_, ElementsAre ("release"));
}

TEST_F (GraphSchedulerTest, PublishPreparesOnlyTheProcessablesThatAreNotPrepared)
{
  log_calls ();
  ON_CALL (*other_processable_, prepare_for_processing_impl (_, _))
    .WillByDefault ([this] { calls_.push_back ("prepare other"); });
  replace_while_suspended (*processable_, 1);
  calls_.clear ();

  scheduler_->publish_generation (
    create_pair (*processable_, *other_processable_), sample_rate_,
    block_length_);
  EXPECT_THAT (calls_, ElementsAre ("prepare other"));

  scheduler_->start_threads (2);
  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, ProcessableThatLeavesTheGraphIsReleasedAtTheDrain)
{
  log_calls ();
  ON_CALL (*other_processable_, release_resources ()).WillByDefault ([this] {
    calls_.push_back ("release other");
  });
  scheduler_->replace_generation_while_suspended (
    create_pair (*processable_, *other_processable_), sample_rate_,
    block_length_);
  calls_.clear ();
  scheduler_->start_threads (2);

  // The published generation has the first processable only
  publish (*processable_, 1);
  run_cycle ();

  // The replaced generation waits for the drain
  EXPECT_THAT (calls_, ElementsAre ());

  scheduler_->drain_retired_generations ();
  EXPECT_THAT (calls_, ElementsAre ("release other"));

  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, ProcessableOfTwoReplacedGenerationsIsReleasedOnce)
{
  log_calls ();
  ON_CALL (*other_processable_, release_resources ()).WillByDefault ([this] {
    calls_.push_back ("release other");
  });
  scheduler_->replace_generation_while_suspended (
    create_pair (*processable_, *other_processable_), sample_rate_,
    block_length_);
  calls_.clear ();
  scheduler_->start_threads (2);

  // Two generations that hold both processables are replaced, then a
  // generation that holds the first one only
  scheduler_->publish_generation (
    create_pair (*processable_, *other_processable_), sample_rate_,
    block_length_);
  run_cycle ();
  publish (*processable_, 1);
  run_cycle ();

  scheduler_->drain_retired_generations ();
  EXPECT_THAT (calls_, ElementsAre ("release other"));

  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, SharedProcessableCannotBePublishedForAnotherFormat)
{
#ifndef NDEBUG
  replace_while_suspended (*processable_, 2);
  EXPECT_DEATH (
    {
      scheduler_->publish_generation (
        create_chain (*processable_, 1), units::sample_rate (96000),
        block_length_);
    },
    "another format");
#else
  GTEST_SKIP () << "assertions are disabled in this build";
#endif
}

TEST_F (GraphSchedulerTest, PublishThatThrowsKeepsASharedProcessablePrepared)
{
  log_calls ();
  replace_while_suspended (*processable_, 1);
  calls_.clear ();

  // Preparing the new processable fails
  EXPECT_CALL (*other_processable_, prepare_for_processing_impl (_, _))
    .WillOnce (Throw (ZrythmException ("prepare failed")));
  // A processable is released only when its preparation completed
  EXPECT_CALL (*other_processable_, release_resources ()).Times (0);
  try
    {
      scheduler_->publish_generation (
        create_pair (*processable_, *other_processable_), sample_rate_,
        block_length_);
      FAIL () << "The publish was expected to throw";
    }
  catch (const ZrythmException &)
    {
    }

  // The shared processable is neither prepared again nor released
  EXPECT_THAT (calls_, ElementsAre ());

  scheduler_->start_threads (2);
  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, LatencyUpdatePublishesACopyAndKeepsTheInstalledOne)
{
  log_calls ();
  publish (*processable_, 3);
  scheduler_->start_threads (2);
  run_cycle ();
  calls_.clear ();
  const auto trigger_route_latency = [&] {
    return scheduler_->get_installed_graph ()
      .trigger_nodes ()
      .front ()
      .get ()
      .wiring ()
      .route_playback_latency_;
  };
  ASSERT_EQ (trigger_route_latency (), units::samples (0));

  // The processable reports a latency
  ON_CALL (*processable_, get_single_playback_latency ())
    .WillByDefault (Return (units::samples (128)));
  scheduler_->publish_generation_with_updated_latencies ();

  // The installed generation is not modified, and nothing is prepared
  EXPECT_EQ (trigger_route_latency (), units::samples (0));
  EXPECT_EQ (scheduler_->get_installed_graph ().nodes ().size (), 3u);

  // The copy runs from the next cycle
  run_cycle ();
  EXPECT_EQ (trigger_route_latency (), units::samples (128));
  EXPECT_EQ (scheduler_->get_installed_graph ().nodes ().size (), 3u);
  EXPECT_THAT (calls_, ElementsAre ());

  // The copy holds the processable, so it is released once at the end
  scheduler_->terminate_threads ();
  scheduler_.reset ();
  EXPECT_THAT (calls_, ElementsAre ("release"));
}

TEST_F (GraphSchedulerTest, LatencyUpdateCopiesTheGenerationThatIsNotInstalledYet)
{
  publish (*processable_, 2);
  scheduler_->start_threads (2);
  run_cycle ();
  publish (*other_processable_, 5);

  scheduler_->publish_generation_with_updated_latencies ();
  run_cycle ();

  auto &graph = scheduler_->get_installed_graph ();
  ASSERT_EQ (graph.nodes ().size (), 5u);
  EXPECT_EQ (&graph.nodes ().front ()->get_processable (), other_processable_);

  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, ResourceManagement)
{
  // The three nodes process the same processable: it is prepared once
  EXPECT_CALL (
    *processable_,
    prepare_for_processing_impl (
      units::sample_rate (48000), units::samples (256u)))
    .Times (1);

  // Expect release to be called when scheduler is destroyed
  EXPECT_CALL (*processable_, release_resources ()).Times (1);

  publish (*processable_, 3);
  scheduler_->start_threads (2);

  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, ReplaceWhileSuspendedReleasesReplacedNodesFirst)
{
  log_calls ();

  replace_while_suspended (*processable_, 1);
  EXPECT_THAT (calls_, ElementsAre ("prepare"));

  replace_while_suspended (*processable_, 1);
  EXPECT_THAT (calls_, ElementsAre ("prepare", "release", "prepare"));

  EXPECT_EQ (scheduler_->get_installed_graph ().nodes ().size (), 1u);
}

TEST_F (GraphSchedulerTest, ReplaceThatThrowsLeavesReplacedGenerationPrepared)
{
  log_calls ();

  replace_while_suspended (*processable_, 1);

  // Preparing the nodes of the new generation fails
  EXPECT_CALL (*other_processable_, prepare_for_processing_impl (_, _))
    .WillOnce (Throw (ZrythmException ("prepare failed")));
  EXPECT_CALL (*other_processable_, release_resources ()).Times (0);
  try
    {
      replace_while_suspended (*other_processable_, 1);
      FAIL () << "The replacement was expected to throw";
    }
  catch (const ZrythmException &)
    {
    }

  // The replaced generation is released before the new nodes are prepared,
  // then prepared again
  EXPECT_THAT (calls_, ElementsAre ("prepare", "release", "prepare"));

  std::atomic<int> processes{ 0 };
  ON_CALL (*processable_, process_block (_, _, _, _))
    .WillByDefault ([&] (const auto &, auto, auto &, auto &) { ++processes; });
  scheduler_->start_threads (2);
  run_cycle ();
  EXPECT_EQ (processes.load (), 1);

  scheduler_->terminate_threads ();
}

TEST_F (
  GraphSchedulerTest,
  ReplaceWithAProcessableOfARetiredGenerationKeepsItPrepared)
{
  // The scheduler releases the node when it is destroyed, after this
  // function returned
  const auto released = std::make_shared<std::atomic<bool>> (false);
  ON_CALL (*processable_, prepare_for_processing_impl (_, _))
    .WillByDefault ([released] { released->store (false); });
  ON_CALL (*processable_, release_resources ()).WillByDefault ([released] {
    released->store (true);
  });
  ON_CALL (*processable_, process_block (_, _, _, _))
    .WillByDefault ([released] (const auto &, auto, auto &, auto &) {
      EXPECT_FALSE (released->load ())
        << "a node of the installed generation was released";
    });

  publish (*processable_, 1);
  scheduler_->start_threads (2);
  run_cycle ();

  // The next cycle runs on the published generation and retires the one
  // with processable_, which stays alive until it is drained
  publish (*other_processable_, 1);
  run_cycle ();

  replace_while_suspended (*processable_, 1);
  run_cycle ();

  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, ReplaceThatThrowsTwiceLeavesAnEmptyGeneration)
{
  std::atomic<int> processes{ 0 };
  ON_CALL (*processable_, process_block (_, _, _, _))
    .WillByDefault ([&] (const auto &, auto, auto &, auto &) { ++processes; });

  replace_while_suspended (*processable_, 1);

  // Preparing the nodes of the new generation fails
  EXPECT_CALL (*other_processable_, prepare_for_processing_impl (_, _))
    .WillOnce (Throw (ZrythmException ("prepare failed")));
  // Preparing the installed generation again fails as well
  EXPECT_CALL (*processable_, prepare_for_processing_impl (_, _))
    .WillOnce (Throw (ZrythmException ("prepare failed again")));
  try
    {
      replace_while_suspended (*other_processable_, 1);
      FAIL () << "The replacement was expected to throw";
    }
  catch (const ZrythmException &)
    {
    }

  // The nodes of the installed generation stay released, so no node is
  // left to process
  scheduler_->start_threads (2);
  run_cycle ();
  EXPECT_EQ (processes.load (), 0);
  EXPECT_EQ (scheduler_->get_installed_graph ().nodes ().size (), 0u);

  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, ReplaceWithLargerBufferSize)
{
  // First generation with initial parameters
  EXPECT_CALL (
    *processable_,
    prepare_for_processing_impl (
      units::sample_rate (48000), units::samples (256u)))
    .Times (1);
  publish (*processable_, 3);

  // Replace with larger buffer size and different sample rate
  const auto new_sample_rate = units::sample_rate (96000);
  const auto new_block_length = units::samples (512u);

  EXPECT_CALL (
    *processable_,
    prepare_for_processing_impl (new_sample_rate, new_block_length))
    .Times (1);
  scheduler_->replace_generation_while_suspended (
    create_chain (*processable_, 3), new_sample_rate, new_block_length);

  // Run a processing cycle to ensure everything works
  scheduler_->start_threads (2);
  scheduler_->run_cycle (
    dsp::graph::ProcessBlockInfo::from_position_and_nframes (
      units::samples (0), new_block_length),
    units::samples (0), *transport_, *tempo_map_);
  scheduler_->terminate_threads ();
}

// A generation holds a reference on each of its processables. A
// processable that its owners drop stays alive while a live generation
// holds it, and it is deleted when the last one is freed
TEST_F (GraphSchedulerTest, ProcessableDroppedByItsOwnersLivesUntilTheDrain)
{
  hold_references ();
  auto       held = new_registered_processable ();
  const auto uuid = held.uuid ();

  replace_while_suspended (*held.processable, 2);
  EXPECT_EQ (registry_.ref_count (uuid), 2);
  scheduler_->start_threads (2);

  // The owners of the processable drop it
  held.reference.reset ();
  EXPECT_EQ (registry_.ref_count (uuid), 1);

  // The next cycle runs on a generation without the processable and
  // retires the one that holds it
  auto other = new_registered_processable ();
  publish (*other.processable, 1);
  run_cycle ();
  EXPECT_EQ (registry_.ref_count (uuid), 1);
  EXPECT_TRUE (registry_.contains (uuid));

  scheduler_->drain_retired_generations ();
  EXPECT_EQ (registry_.ref_count (uuid), 0);
  EXPECT_FALSE (registry_.contains (uuid));

  scheduler_->terminate_threads ();
}

// A processable that a published generation shares with the installed
// one gets a reference from each generation
TEST_F (GraphSchedulerTest, SharedProcessableIsHeldByEachGeneration)
{
  hold_references ();
  auto       held = new_registered_processable ();
  const auto uuid = held.uuid ();

  replace_while_suspended (*held.processable, 2);
  scheduler_->start_threads (2);

  // The published generation does not prepare the processable again
  publish (*held.processable, 2);
  EXPECT_EQ (registry_.ref_count (uuid), 3);

  run_cycle ();
  EXPECT_EQ (registry_.ref_count (uuid), 3);
  scheduler_->drain_retired_generations ();
  EXPECT_EQ (registry_.ref_count (uuid), 2);

  scheduler_->terminate_threads ();
  scheduler_.reset ();
  EXPECT_EQ (registry_.ref_count (uuid), 1);
}

// The graph owns its initial processor: the scheduler takes no reference
// on it, also in the copy that a latency update publishes, which has an
// initial processor of its own
TEST_F (GraphSchedulerTest, InitialProcessorGetsNoReference)
{
  int takes = 0;
  scheduler_ = std::make_unique<GraphScheduler> (
    [&] (IProcessable &processable) {
      ++takes;
      return dsp::acquire_processable_reference (processable);
    },
    [] (std::function<void ()> func) { func (); }, sample_rate_, block_length_);
  auto held = new_registered_processable ();

  Graph  graph;
  auto * initial = graph.add_initial_processor ();
  auto * node =
    graph.add_node (std::make_unique<GraphNode> (1, *held.processable));
  graph.connect (*initial, *node);
  scheduler_->replace_generation_while_suspended (
    std::move (graph).finalize (), sample_rate_, block_length_);

  EXPECT_EQ (takes, 1);
  EXPECT_EQ (registry_.ref_count (held.uuid ()), 2);

  // The copy holds the processable as well
  EXPECT_NO_THROW (scheduler_->publish_generation_with_updated_latencies ());
  EXPECT_EQ (takes, 2);
  EXPECT_EQ (registry_.ref_count (held.uuid ()), 3);
}

// A publish whose take function throws for a processable keeps the
// installed generation: the processables the publish prepared are
// released, and the references it took are released
TEST_F (
  GraphSchedulerTest,
  PublishThatFailsToTakeAReferenceKeepsTheInstalledGeneration)
{
  hold_references ();
  auto       held = new_registered_processable ();
  const auto uuid = held.uuid ();

  replace_while_suspended (*held.processable, 1);
  scheduler_->start_threads (2);
  run_cycle ();

  // The other processable of the published generation is not a
  // registered object
  EXPECT_CALL (*other_processable_, release_resources ()).Times (1);
  EXPECT_CALL (*other_processable_, process_block (_, _, _, _)).Times (0);
  EXPECT_THROW (
    scheduler_->publish_generation (
      create_pair (*held.processable, *other_processable_), sample_rate_,
      block_length_),
    std::runtime_error);
  EXPECT_EQ (registry_.ref_count (uuid), 2);

  // The installed generation still runs
  run_cycle ();
  EXPECT_EQ (scheduler_->get_installed_graph ().nodes ().size (), 1u);
  EXPECT_EQ (registry_.ref_count (uuid), 2);

  scheduler_->terminate_threads ();
}

/**
 * @brief Starts threads, runs cycles, publishes generations and terminates
 * repeatedly.
 *
 * Every place a thread can wait (for work, or for the next cycle) and
 * every thread count is exercised many times against the terminate and
 * drain handshakes.
 */
class GraphSchedulerLifecycleTest
    : public GraphSchedulerTest,
      public ::testing::WithParamInterface<int>
{
protected:
  /** A processable for a generation that no other one contains. Every
   * process call counts in @ref process_count_. */
  MockProcessable &make_counting_processable ()
  {
    auto &processable = new_processable ();
    ON_CALL (processable, process_block (_, _, _, _))
      .WillByDefault ([this] (const auto &, auto, auto &, auto &) {
        process_count_++;
      });
    return processable;
  }

  /** Number of parallel branches of the diamond graph. */
  static constexpr int kDiamondBranches = 4;
  /** Nodes of the diamond graph: the source, two per branch, and the
   * terminal node. */
  static constexpr int kDiamondNodeCount = 2 * kDiamondBranches + 2;

  /** A source node, @p num_branches two-node parallel branches, and a
   * common terminal node, all processing @p processable. */
  static FinalizedGraph
  create_diamond (int num_branches, IProcessable &processable)
  {
    Graph  graph;
    auto * source =
      graph.add_node (std::make_unique<GraphNode> (0, processable));
    std::vector<GraphNode *> branch_ends;
    for (const auto i : std::views::iota (0, num_branches))
      {
        auto * first =
          graph.add_node (std::make_unique<GraphNode> (2 * i + 1, processable));
        auto * second =
          graph.add_node (std::make_unique<GraphNode> (2 * i + 2, processable));
        graph.connect (*source, *first);
        graph.connect (*first, *second);
        branch_ends.push_back (second);
      }
    auto * terminal = graph.add_node (
      std::make_unique<GraphNode> (2 * num_branches + 1, processable));
    for (auto * branch_end : branch_ends)
      {
        graph.connect (*branch_end, *terminal);
      }
    return std::move (graph).finalize ();
  }

  void publish_diamond ()
  {
    scheduler_->publish_generation (
      create_diamond (kDiamondBranches, make_counting_processable ()),
      sample_rate_, block_length_);
  }

  /** Runs a cycle and checks that every node of the graph ran once. */
  void run_cycle ()
  {
    const auto processed_before = process_count_.load ();
    GraphSchedulerTest::run_cycle ();
    EXPECT_EQ (process_count_.load () - processed_before, kDiamondNodeCount);
  }

  std::atomic<int> process_count_{ 0 };
};

TEST_P (GraphSchedulerLifecycleTest, StartCycleTerminateRepeats)
{
  const auto num_threads = GetParam ();
  for (const auto _ : std::views::iota (0, 50))
    {
      publish_diamond ();
      scheduler_->start_threads (num_threads);
      for (const auto _ : std::views::iota (0, 5))
        {
          run_cycle ();
        }
      scheduler_->drain_retired_generations ();
      scheduler_->terminate_threads ();
    }
}

TEST_P (GraphSchedulerLifecycleTest, PublishBetweenCyclesRepeats)
{
  const auto num_threads = GetParam ();
  publish_diamond ();
  scheduler_->start_threads (num_threads);
  for (const auto _ : std::views::iota (0, 50))
    {
      for (const auto _ : std::views::iota (0, 3))
        {
          run_cycle ();
        }
      // Published with the worker threads still running
      publish_diamond ();
    }
  scheduler_->drain_retired_generations ();
  scheduler_->terminate_threads ();
}

TEST_P (GraphSchedulerLifecycleTest, PublishRightAfterPublish)
{
  const auto num_threads = GetParam ();
  publish_diamond ();
  scheduler_->start_threads (num_threads);
  for (const auto _ : std::views::iota (0, 50))
    {
      // No cycle runs between these two publishes
      publish_diamond ();
      publish_diamond ();
      run_cycle ();
    }
  scheduler_->drain_retired_generations ();
  scheduler_->terminate_threads ();
}

TEST_P (GraphSchedulerLifecycleTest, ReplaceBetweenCyclesWithStartedThreads)
{
  const auto num_threads = GetParam ();
  scheduler_->start_threads (num_threads);
  for (const auto _ : std::views::iota (0, 20))
    {
      // No cycle runs: the threads wait for the next one
      scheduler_->replace_generation_while_suspended (
        create_diamond (kDiamondBranches, make_counting_processable ()),
        sample_rate_, block_length_);
      for (const auto _ : std::views::iota (0, 3))
        {
          run_cycle ();
        }
    }
  scheduler_->terminate_threads ();
}

INSTANTIATE_TEST_SUITE_P (
  ThreadCounts,
  GraphSchedulerLifecycleTest,
  testing::Values (1, 2, 4, 8));

/**
 * @brief Generations of nodes with counters, one processable per node.
 *
 * The test waits until the first node of a generation is processed.
 */
class GraphSchedulerGaplessTest
    : public GraphSchedulerTest,
      public ::testing::WithParamInterface<int>
{
protected:
  void SetUp () override
  {
    GraphSchedulerTest::SetUp ();
    for (const auto _ : std::views::iota (0uz, kGenerations * kNodes))
      {
        auto processable = std::make_unique<CountingProcessable> ();
        processable->cycle_counter_ = &processed_in_cycle_;
        processables_.push_back (std::move (processable));
      }
  }

  /** The processable of the node @p node of @p generation. */
  CountingProcessable &processable (std::size_t generation, std::size_t node)
  {
    return *processables_[(generation * kNodes) + node];
  }

  /** Publishes @p generation: a chain in which every node has its own
   * processable. */
  void publish_generation (std::size_t generation)
  {
    Graph       graph;
    GraphNode * prev = nullptr;
    for (const auto node : std::views::iota (0uz, kNodes))
      {
        auto * node_in_graph = graph.add_node (
          std::make_unique<GraphNode> (
            static_cast<GraphNode::NodeId> (node),
            processable (generation, node)));
        if (prev != nullptr)
          {
            graph.connect (*prev, *node_in_graph);
          }
        prev = node_in_graph;
      }
    scheduler_->publish_generation (
      std::move (graph).finalize (), sample_rate_, block_length_);
  }

  /** Waits until @p generation is processed: it is installed by then. */
  void wait_until_generation_runs (std::size_t generation)
  {
    const auto &first_node = processable (generation, 0);
    const auto  deadline = std::chrono::steady_clock::now () + 10s;
    while (first_node.processed_.load () == 0)
      {
        if (std::chrono::steady_clock::now () >= deadline)
          {
            ADD_FAILURE () << "the generation " << generation << " never ran";
            return;
          }
        std::this_thread::yield ();
      }
  }

  /**
   * @brief Waits until the first node of the installed generation is
   * another one than @p node.
   */
  void wait_until_first_node_is_not (const GraphNode * node)
  {
    const auto deadline = std::chrono::steady_clock::now () + 10s;
    while (scheduler_->get_installed_graph ().nodes ().front ().get () == node)
      {
        if (std::chrono::steady_clock::now () >= deadline)
          {
            ADD_FAILURE () << "the published copy was never installed";
            return;
          }
        std::this_thread::yield ();
      }
  }

  /** Generations published by the test. */
  static constexpr std::size_t kGenerations = 200;
  /** Nodes per generation. */
  static constexpr std::size_t kNodes = 8;
  /** The publisher drains after this many generations. */
  static constexpr std::size_t kDrainEveryGenerations = 8;

  /** Declared first so that it outlives the processables that count in it. */
  std::atomic<int>                                  processed_in_cycle_{ 0 };
  std::vector<std::unique_ptr<CountingProcessable>> processables_;
};

TEST_P (GraphSchedulerGaplessTest, PublishAndDrainWhileCyclesRun)
{
  publish_generation (0);
  scheduler_->start_threads (GetParam ());

  std::atomic<int>  incomplete_cycles{ 0 };
  std::atomic<bool> stop{ false };
  // The audio callback: cycles back to back
  std::jthread callback ([&] {
    while (!stop.load ())
      {
        /* No process call of the finished cycle can follow: every terminal
         * node returned before the cycle completed */
        processed_in_cycle_.store (0);
        run_cycle ();
        if (processed_in_cycle_.load () != static_cast<int> (kNodes))
          {
            ++incomplete_cycles;
          }
      }
  });

  // The first generation runs before any other one is published
  wait_until_generation_runs (0);
  for (const auto generation : std::views::iota (1uz, kGenerations))
    {
      publish_generation (generation);
      // The generation runs from the next cycle start
      wait_until_generation_runs (generation);
      if (generation % kDrainEveryGenerations == 0)
        {
          scheduler_->drain_retired_generations ();
        }
    }

  stop.store (true);
  callback.join ();
  scheduler_->drain_retired_generations ();
  scheduler_->terminate_threads ();
  // Releases the nodes of the installed generation
  scheduler_.reset ();

  EXPECT_EQ (incomplete_cycles.load (), 0);
  for (const auto &processable : processables_)
    {
      ASSERT_NE (processable, nullptr);
      EXPECT_EQ (processable->prepared_.load (), 1);
      // The generation of the node ran at least one cycle
      EXPECT_GE (processable->processed_.load (), 1);
      EXPECT_TRUE (processable->released_.load ());
      EXPECT_EQ (processable->processed_after_release_.load (), 0);
    }
}

TEST_P (GraphSchedulerGaplessTest, LatencyUpdatesWhileCyclesRun)
{
  publish_generation (0);
  scheduler_->start_threads (GetParam ());

  std::atomic<int>  incomplete_cycles{ 0 };
  std::atomic<bool> stop{ false };
  // The audio callback: cycles back to back
  std::jthread callback ([&] {
    while (!stop.load ())
      {
        processed_in_cycle_.store (0);
        run_cycle ();
        if (processed_in_cycle_.load () != static_cast<int> (kNodes))
          {
            ++incomplete_cycles;
          }
      }
  });

  // The first generation runs before any copy of it is published
  wait_until_generation_runs (0);
  for (const auto _ : std::views::iota (1uz, kGenerations))
    {
      // Every copy shares the processables of the generation it replaces
      const auto * replaced_first_node =
        scheduler_->get_installed_graph ().nodes ().front ().get ();
      scheduler_->publish_generation_with_updated_latencies ();
      wait_until_first_node_is_not (replaced_first_node);
    }

  stop.store (true);
  callback.join ();
  scheduler_->drain_retired_generations ();
  scheduler_->terminate_threads ();
  // Releases the nodes of the installed generation
  scheduler_.reset ();

  EXPECT_EQ (incomplete_cycles.load (), 0);
  // Every copy holds the processables of the first generation
  for (const auto node : std::views::iota (0uz, kNodes))
    {
      const auto &first_generation_node = processable (0, node);
      EXPECT_EQ (first_generation_node.prepared_.load (), 1);
      EXPECT_GE (first_generation_node.processed_.load (), 1);
      EXPECT_TRUE (first_generation_node.released_.load ());
      EXPECT_EQ (first_generation_node.processed_after_release_.load (), 0);
    }
}

INSTANTIATE_TEST_SUITE_P (
  ThreadCounts,
  GraphSchedulerGaplessTest,
  testing::Values (1, 2, 4, 8));
}
