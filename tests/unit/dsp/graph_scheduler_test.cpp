// SPDX-FileCopyrightText: © 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <atomic>
#include <chrono>
#include <mutex>
#include <ranges>
#include <thread>
#include <vector>

#include "dsp/graph.h"
#include "dsp/graph_scheduler.h"
#include "dsp/graph_thread.h"
#include "utils/exceptions.h"
#include "utils/utf8_string.h"

#include "./graph_helpers.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace testing;
using namespace std::chrono_literals;
using zrythm::utils::ZrythmException;

namespace zrythm::dsp::graph
{
class GraphSchedulerTest : public ::testing::Test
{
protected:
  using MockProcessable = zrythm::dsp::graph_test::MockProcessable;
  using MockTransport = zrythm::dsp::graph_test::MockTransport;

  void SetUp () override
  {
    transport_ = std::make_unique<MockTransport> ();
    processable_ = std::make_unique<MockProcessable> ();
    scheduler_ = std::make_unique<GraphScheduler> (
      [] (std::function<void ()> func) { func (); }, sample_rate_,
      block_length_);

    ON_CALL (*processable_, get_node_name ())
      .WillByDefault (Return (u8"test_node"));
    ON_CALL (*processable_, get_single_playback_latency ())
      .WillByDefault (Return (units::samples (0)));
    ON_CALL (*processable_, prepare_for_processing_impl (_, _, _))
      .WillByDefault (Return ());
    ON_CALL (*processable_, release_resources ()).WillByDefault (Return ());

    tempo_map_ = std::make_unique<dsp::TempoMap> (sample_rate_);
  }

  FinalizedGraph create_test_collection ()
  {
    Graph  graph;
    auto * node1 =
      graph.add_node (std::make_unique<GraphNode> (1, *processable_));
    auto * node2 =
      graph.add_node (std::make_unique<GraphNode> (2, *processable_));
    auto * node3 =
      graph.add_node (std::make_unique<GraphNode> (3, *processable_));

    graph.connect (*node1, *node2);
    graph.connect (*node2, *node3);

    return std::move (graph).finalize ();
  }

  units::sample_rate_t             sample_rate_{ units::sample_rate (48000) };
  static constexpr auto            block_length_{ units::samples (256u) };
  std::unique_ptr<MockTransport>   transport_;
  std::unique_ptr<MockProcessable> processable_;
  std::unique_ptr<GraphScheduler>  scheduler_;
  std::unique_ptr<dsp::TempoMap>   tempo_map_;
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

TEST_F (GraphSchedulerTest, ProcessingCycle)
{
  auto collection = create_test_collection ();

  EXPECT_CALL (*processable_, process_block (_, _, _)).Times (3); // Once for
                                                                  // each node

  scheduler_->rechain_from_finalized_graph (
    std::move (collection), sample_rate_, block_length_);
  scheduler_->start_threads (2);

  auto time_info = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (256u));
  scheduler_->run_cycle (
    time_info, units::samples (0), *transport_, *tempo_map_);

  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, MultiThreadedProcessing)
{
  auto collection = create_test_collection ();

  std::atomic<int> process_count{ 0 };
  ON_CALL (*processable_, process_block (_, _, _))
    .WillByDefault ([&] (auto, auto &, auto &) {
      process_count++;
      std::this_thread::sleep_for (10ms);
    });

  scheduler_->rechain_from_finalized_graph (
    std::move (collection), sample_rate_, block_length_);
  scheduler_->start_threads (4);

  auto time_info = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (256u));
  scheduler_->run_cycle (
    time_info, units::samples (0), *transport_, *tempo_map_);

  EXPECT_EQ (process_count, 3);
  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, NodeTriggeringOrder)
{
  auto collection = create_test_collection ();

  std::vector<int> process_order;
  std::mutex       mutex;
  ON_CALL (*processable_, process_block (_, _, _))
    .WillByDefault ([&] (auto, auto &, auto &) {
      std::lock_guard<std::mutex> lock (mutex);
      process_order.push_back (static_cast<int> (process_order.size ()));
    });

  scheduler_->rechain_from_finalized_graph (
    std::move (collection), sample_rate_, block_length_);
  scheduler_->start_threads (1); // Single thread to ensure deterministic order

  auto time_info = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (256u));
  scheduler_->run_cycle (
    time_info, units::samples (0), *transport_, *tempo_map_);

  EXPECT_THAT (process_order, ElementsAre (0, 1, 2));
  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, NodeCanForkJoinDuringProcessingCycle)
{
  auto collection = create_test_collection ();

  static constexpr std::uint32_t kNumTasks = 8;
  struct TaskCounter
  {
    std::array<std::atomic<std::uint32_t>, kNumTasks> counts_{};
    std::atomic<bool>                                 saw_executor_{ false };
    std::atomic<int>                                  rejected_calls_{ 0 };
  };
  TaskCounter counter;

  ON_CALL (*processable_, process_block (_, _, _))
    .WillByDefault ([&counter] (auto time_nfo, auto &, auto &) {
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

  scheduler_->rechain_from_finalized_graph (
    std::move (collection), sample_rate_, block_length_);
  scheduler_->start_threads (2);

  auto time_info = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (256u));
  scheduler_->run_cycle (
    time_info, units::samples (0), *transport_, *tempo_map_);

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

TEST_F (GraphSchedulerTest, RechainWithLiveThreadsIsSynchronizedWithWorkers)
{
  scheduler_->rechain_from_finalized_graph (
    create_test_collection (), sample_rate_, block_length_);
  scheduler_->start_threads (2);

  // Rechain replaces the trigger queue underneath live workers
  scheduler_->rechain_from_finalized_graph (
    create_test_collection (), sample_rate_, block_length_);

  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, RechainAfterCyclesWaitsForWorkersBeforeReplacingQueue)
{
  ON_CALL (*processable_, process_block (_, _, _)).WillByDefault (Return ());

  scheduler_->rechain_from_finalized_graph (
    create_test_collection (), sample_rate_, block_length_);
  scheduler_->start_threads (2);

  auto time_info = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (256u));
  scheduler_->run_cycle (
    time_info, units::samples (0), *transport_, *tempo_map_);
  scheduler_->run_cycle (
    time_info, units::samples (0), *transport_, *tempo_map_);

  // Rechain right after a cycle, while workers are going idle
  scheduler_->rechain_from_finalized_graph (
    create_test_collection (), sample_rate_, block_length_);

  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, TerminateAfterRechainThatThrew)
{
  ON_CALL (*processable_, process_block (_, _, _)).WillByDefault (Return ());

  scheduler_->rechain_from_finalized_graph (
    create_test_collection (), sample_rate_, block_length_);
  scheduler_->start_threads (2);

  // Preparing the first node of the new graph fails
  EXPECT_CALL (*processable_, prepare_for_processing_impl (_, _, _))
    .WillOnce (Throw (ZrythmException ("prepare failed")));
  try
    {
      scheduler_->rechain_from_finalized_graph (
        create_test_collection (), sample_rate_, block_length_);
      FAIL () << "The rechain was expected to throw";
    }
  catch (const ZrythmException &)
    {
    }

  // The threads must still be reachable for the terminate handshake
  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, ResourceManagement)
{
  auto collection = create_test_collection ();

  // Expect prepare to be called for each node
  EXPECT_CALL (
    *processable_,
    prepare_for_processing_impl (
      _, units::sample_rate (48000), units::samples (256u)))
    .Times (3);

  // Expect release to be called when scheduler is destroyed
  EXPECT_CALL (*processable_, release_resources ()).Times (3);

  scheduler_->rechain_from_finalized_graph (
    std::move (collection), sample_rate_, block_length_);
  scheduler_->start_threads (2);

  // Trigger resource release
  scheduler_->terminate_threads ();
}

TEST_F (GraphSchedulerTest, RechainWithLargerBufferSize)
{
  auto collection = create_test_collection ();

  // First chain with initial parameters
  EXPECT_CALL (
    *processable_,
    prepare_for_processing_impl (
      _, units::sample_rate (48000), units::samples (256u)))
    .Times (3);
  scheduler_->rechain_from_finalized_graph (
    std::move (collection), sample_rate_, block_length_);

  // Create new collection for rechaining
  auto new_collection = create_test_collection ();

  // Rechain with larger buffer size and different sample rate
  const auto new_sample_rate = units::sample_rate (96000);
  const auto new_block_length = units::samples (512u);

  // Expect prepare to be called with new parameters
  EXPECT_CALL (
    *processable_,
    prepare_for_processing_impl (_, new_sample_rate, new_block_length))
    .Times (3);

  scheduler_->rechain_from_finalized_graph (
    std::move (new_collection), new_sample_rate, new_block_length);

  // Run a processing cycle to ensure everything works
  scheduler_->start_threads (2);

  auto time_info = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), new_block_length);
  scheduler_->run_cycle (
    time_info, units::samples (0), *transport_, *tempo_map_);

  scheduler_->terminate_threads ();
}

/**
 * @brief Starts threads, runs cycles, rechains and terminates repeatedly.
 *
 * Every place a thread can wait (for work, or for the next cycle) and
 * every thread count is exercised many times against the terminate and
 * rechain handshakes.
 */
class GraphSchedulerLifecycleTest
    : public GraphSchedulerTest,
      public ::testing::WithParamInterface<int>
{
protected:
  void SetUp () override
  {
    GraphSchedulerTest::SetUp ();
    EXPECT_CALL (*processable_, process_block (_, _, _))
      .Times (AnyNumber ())
      .WillRepeatedly ([this] (auto, auto &, auto &) { process_count_++; });
  }

  /** Number of parallel branches of the diamond graph. */
  static constexpr int kDiamondBranches = 4;
  /** Nodes of the diamond graph: the source, two per branch, and the
   * terminal node. */
  static constexpr int kDiamondNodeCount = 2 * kDiamondBranches + 2;

  /** A source node, @p num_branches two-node parallel branches, and a
   * common terminal node. */
  FinalizedGraph create_diamond (int num_branches)
  {
    Graph  graph;
    auto * source =
      graph.add_node (std::make_unique<GraphNode> (0, *processable_));
    std::vector<GraphNode *> branch_ends;
    for (const auto i : std::views::iota (0, num_branches))
      {
        auto * first = graph.add_node (
          std::make_unique<GraphNode> (2 * i + 1, *processable_));
        auto * second = graph.add_node (
          std::make_unique<GraphNode> (2 * i + 2, *processable_));
        graph.connect (*source, *first);
        graph.connect (*first, *second);
        branch_ends.push_back (second);
      }
    auto * terminal = graph.add_node (
      std::make_unique<GraphNode> (2 * num_branches + 1, *processable_));
    for (auto * branch_end : branch_ends)
      {
        graph.connect (*branch_end, *terminal);
      }
    return std::move (graph).finalize ();
  }

  /** Runs a cycle and checks that every node of the graph ran once. */
  void run_cycle ()
  {
    const auto processed_before = process_count_.load ();
    const auto time_info = dsp::graph::ProcessBlockInfo::
      from_position_and_nframes (units::samples (0), block_length_);
    scheduler_->run_cycle (
      time_info, units::samples (0), *transport_, *tempo_map_);

    EXPECT_EQ (process_count_.load () - processed_before, kDiamondNodeCount);
  }

  std::atomic<int> process_count_{ 0 };
};

TEST_P (GraphSchedulerLifecycleTest, StartCycleTerminateRepeats)
{
  const auto num_threads = GetParam ();
  for (const auto _ : std::views::iota (0, 50))
    {
      scheduler_->rechain_from_finalized_graph (
        create_diamond (kDiamondBranches), sample_rate_, block_length_);
      scheduler_->start_threads (num_threads);
      for (const auto _ : std::views::iota (0, 5))
        {
          run_cycle ();
        }
      scheduler_->terminate_threads ();
    }
}

TEST_P (GraphSchedulerLifecycleTest, RechainBetweenCyclesRepeats)
{
  const auto num_threads = GetParam ();
  scheduler_->rechain_from_finalized_graph (
    create_diamond (kDiamondBranches), sample_rate_, block_length_);
  scheduler_->start_threads (num_threads);
  for (const auto _ : std::views::iota (0, 50))
    {
      for (const auto _ : std::views::iota (0, 3))
        {
          run_cycle ();
        }
      // Rechain with the worker threads still running
      scheduler_->rechain_from_finalized_graph (
        create_diamond (kDiamondBranches), sample_rate_, block_length_);
    }
  scheduler_->terminate_threads ();
}

TEST_P (GraphSchedulerLifecycleTest, RechainRightAfterRechain)
{
  const auto num_threads = GetParam ();
  scheduler_->rechain_from_finalized_graph (
    create_diamond (kDiamondBranches), sample_rate_, block_length_);
  scheduler_->start_threads (num_threads);
  for (const auto _ : std::views::iota (0, 50))
    {
      // No cycle runs between these rechains
      scheduler_->rechain_from_finalized_graph (
        create_diamond (kDiamondBranches), sample_rate_, block_length_);
      scheduler_->rechain_from_finalized_graph (
        create_diamond (kDiamondBranches), sample_rate_, block_length_);
      run_cycle ();
    }
  scheduler_->terminate_threads ();
}

INSTANTIATE_TEST_SUITE_P (
  ThreadCounts,
  GraphSchedulerLifecycleTest,
  testing::Values (1, 2, 4, 8));
}
