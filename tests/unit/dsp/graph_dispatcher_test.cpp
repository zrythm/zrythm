// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <chrono>
#include <functional>
#include <ranges>
#include <utility>

#include "dsp/graph_builder.h"
#include "dsp/graph_dispatcher.h"
#include "utils/object_registry.h"
#include "utils/utf8_string.h"

#include "helpers/mock_hardware_audio_interface.h"
#include "helpers/scoped_juce_qapplication.h"

#include "./graph_helpers.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace testing;
using namespace std::chrono_literals;

namespace zrythm::dsp
{

// Mock implementation of IGraphBuilder for testing
class MockGraphBuilder : public graph::IGraphBuilder
{
public:
  MOCK_METHOD (void, build_graph_impl, (graph::Graph &), (override));
};

class DspGraphDispatcherTest
    : public ::testing::Test,
      public test_helpers::ScopedJuceQApplication
{
protected:
  using MockProcessable = zrythm::dsp::graph_test::MockProcessable;
  using MockTransport = zrythm::dsp::graph_test::MockTransport;

  void SetUp () override
  {
    // Create mock processables
    for (const auto _ : std::views::iota (0, 3))
      {
        processables_.emplace_back (std::make_unique<MockProcessable> ());
        ON_CALL (*processables_.back (), get_node_name ())
          .WillByDefault (Return (u8"test_node"));
        ON_CALL (*processables_.back (), get_single_playback_latency ())
          .WillByDefault (Return (units::samples (0)));
        ON_CALL (
          *processables_.back (),
          prepare_for_processing_impl (
            An<units::sample_rate_t> (), An<units::sample_u32_t> ()))
          .WillByDefault (Return ());
        ON_CALL (*processables_.back (), release_resources ())
          .WillByDefault (Return ());
      }

    // Create mock transport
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

    // Create mock graph builder
    mock_graph_builder_ = std::make_unique<MockGraphBuilder> ();

    // Setup terminal processables (last processable in chain)
    terminal_processables_.push_back (processables_.back ().get ());

    // Setup mock run function with engine lock
    run_function_with_engine_lock_ = [] (std::function<void ()> func) {
      func ();
    };

    hw_interface_ =
      std::make_unique<test_helpers::MockHardwareAudioInterface> ();

    tempo_map_ = std::make_unique<dsp::TempoMap> (units::sample_rate (48000));
  }

  /** Runs @p func as the engine would on the main thread, then posts the
   * re-entrant request the test asked for. */
  void run_on_main_thread (std::function<void ()> func)
  {
    func ();
    if (std::exchange (trigger_reentrant_rebuild_, false))
      {
        dispatcher_->rebuild_graph ();
      }
  }

  void create_dispatcher ()
  {
    dispatcher_ = std::make_unique<DspGraphDispatcher> (
      std::move (mock_graph_builder_),
      [this] (const graph::Graph &) {
        return std::span (terminal_processables_);
      },
      *hw_interface_, run_function_with_engine_lock_,
      [this] (std::function<void ()> func) { run_on_main_thread (func); },
      graph_test::take_no_reference (registry_),
      [this] (std::function<void ()> func, std::chrono::nanoseconds delay) {
        posted_delays_.push_back (delay);
        post_to_main_thread (std::move (func));
      });
  }

  /** Collects what the dispatcher posts to the main thread. */
  void post_to_main_thread (std::function<void ()> func)
  {
    posted_.push_back (std::move (func));
  }

  /** Makes the builder create a chain of the three nodes on the first
   * build, and a graph of the last node alone afterwards. */
  void build_chain_then_last_node ()
  {
    EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
      .WillRepeatedly ([this] (graph::Graph &graph) {
        if (build_count_++ == 0)
          {
            auto * node1 = graph.add_node_for_processable (*processables_[0]);
            auto * node2 = graph.add_node_for_processable (*processables_[1]);
            auto * node3 = graph.add_node_for_processable (*processables_[2]);
            graph.connect (*node1, *node2);
            graph.connect (*node2, *node3);
            return;
          }
        // The routing changed: only the last node is left
        graph.add_node_for_processable (*processables_[2]);
      });
  }

  /** Counts the releases of every node, and expects that no node is
   * prepared from here on. */
  void count_releases_and_expect_no_preparation ()
  {
    releases_ = 0;
    for (auto &processable : processables_)
      {
        EXPECT_CALL (*processable, prepare_for_processing_impl (_, _)).Times (0);
        ON_CALL (*processable, release_resources ()).WillByDefault ([this] {
          ++releases_;
        });
      }
  }

  /** Runs one cycle on the dispatcher, as the engine does: installs the
   * graph published last, then starts the cycle. */
  void run_cycle ()
  {
    const auto time_info = dsp::graph::ProcessBlockInfo::
      from_position_and_nframes (units::samples (0), units::samples (256));
    dispatcher_->install_published_graph ();
    dispatcher_->start_cycle (
      *transport_, time_info, units::samples (0), true, *tempo_map_);
  }

  /** Runs the functions posted since the last call, in their order. */
  void run_posted ()
  {
    const auto posted = std::exchange (posted_, {});
    posted_delays_.clear ();
    for (const auto &func : posted)
      {
        func ();
      }
  }

  std::vector<std::unique_ptr<MockProcessable>> processables_;
  std::unique_ptr<MockTransport>                transport_;
  std::unique_ptr<MockGraphBuilder>             mock_graph_builder_;
  std::vector<graph::IProcessable *>            terminal_processables_;
  DspGraphDispatcher::RunFunctionWithEngineLock run_function_with_engine_lock_;
  bool                                          engine_lock_held_ = false;
  int                                           engine_lock_acquisitions_ = 0;
  /** Releases of a node counted by a test. It outlives the dispatcher,
   * which releases the installed nodes when it is destroyed. */
  int releases_ = 0;
  /** Builds of the graph so far. */
  int  build_count_ = 0;
  bool trigger_reentrant_latency_update_ = false;
  bool trigger_reentrant_rebuild_ = false;
  bool trigger_reentrant_suspended_rebuild_ = false;
  std::unique_ptr<test_helpers::MockHardwareAudioInterface> hw_interface_;
  /** Outlives the take function the scheduler of the dispatcher holds. */
  utils::ObjectRegistry               registry_;
  std::unique_ptr<DspGraphDispatcher> dispatcher_;
  std::unique_ptr<dsp::TempoMap>      tempo_map_;
  /** The functions posted to the main thread, most recent last. Declared
   * after the dispatcher: they refer to it. */
  std::vector<std::function<void ()>> posted_;
  /** The delay of each posted function, in the order of @ref posted_. */
  std::vector<std::chrono::nanoseconds> posted_delays_;
};

TEST_F (DspGraphDispatcherTest, ConstructorInitializesCorrectly)
{
  create_dispatcher ();
  EXPECT_NE (dispatcher_, nullptr);
  EXPECT_FALSE (dispatcher_->is_processing_kickoff_thread ());
  EXPECT_FALSE (dispatcher_->is_processing_thread ());
}

TEST_F (
  DspGraphDispatcherTest,
  GetMaxRoutePlaybackLatencyReturnsZeroWhenNoScheduler)
{
  create_dispatcher ();
  EXPECT_EQ (dispatcher_->get_max_route_playback_latency (), units::samples (0));
}

TEST_F (
  DspGraphDispatcherTest,
  RebuildGraphPreparesTheNodesAndReadsTheirLatencies)
{
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .Times (1)
    .WillOnce ([this] (graph::Graph &graph) {
      // Create a simple chain: node1 -> node2 -> node3
      auto * node1 = graph.add_node_for_processable (*processables_[0]);
      auto * node2 = graph.add_node_for_processable (*processables_[1]);
      auto * node3 = graph.add_node_for_processable (*processables_[2]);

      graph.connect (*node1, *node2);
      graph.connect (*node2, *node3);
    });

  create_dispatcher ();

  // Expect prepare_for_processing to be called for each node
  EXPECT_CALL (
    *processables_[0],
    prepare_for_processing_impl (
      units::sample_rate (48000), units::samples (256u)))
    .Times (1);
  EXPECT_CALL (
    *processables_[1],
    prepare_for_processing_impl (
      units::sample_rate (48000), units::samples (256u)))
    .Times (1);
  EXPECT_CALL (
    *processables_[2],
    prepare_for_processing_impl (
      units::sample_rate (48000), units::samples (256u)))
    .Times (1);

  // Adjust playback latency for a node
  ON_CALL (*processables_[0], get_single_playback_latency ())
    .WillByDefault (Return (units::samples (128)));

  dispatcher_->rebuild_graph ();

  // Should have non-zero latency after graph is built
  EXPECT_GT (dispatcher_->get_max_route_playback_latency (), units::samples (0));
}

TEST_F (DspGraphDispatcherTest, UpdateLatenciesDoesNotBuildTheGraph)
{
  // First build the graph
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .Times (1)
    .WillOnce ([this] (graph::Graph &graph) {
      auto * node1 = graph.add_node_for_processable (*processables_[0]);
      auto * node2 = graph.add_node_for_processable (*processables_[1]);
      auto * node3 = graph.add_node_for_processable (*processables_[2]);

      graph.connect (*node1, *node2);
      graph.connect (*node2, *node3);
    });

  create_dispatcher ();
  dispatcher_->rebuild_graph ();

  // A latency update publishes a copy of the graph: it is not built again
  dispatcher_->update_latencies ();
}

// A latency update publishes a copy with the latencies read again, without
// the engine lock and without preparing or releasing a node
TEST_F (DspGraphDispatcherTest, UpdateLatenciesPublishesACopyWithoutTheEngineLock)
{
  run_function_with_engine_lock_ = [this] (std::function<void ()> func) {
    ++engine_lock_acquisitions_;
    func ();
  };
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .Times (1)
    .WillOnce ([this] (graph::Graph &graph) {
      auto * node1 = graph.add_node_for_processable (*processables_[0]);
      auto * node2 = graph.add_node_for_processable (*processables_[1]);
      auto * node3 = graph.add_node_for_processable (*processables_[2]);

      graph.connect (*node1, *node2);
      graph.connect (*node2, *node3);
    });

  create_dispatcher ();
  dispatcher_->rebuild_graph ();
  ASSERT_EQ (dispatcher_->get_max_route_playback_latency (), units::samples (0));

  // A plugin reports a latency
  ON_CALL (*processables_[0], get_single_playback_latency ())
    .WillByDefault (Return (units::samples (128)));
  // Nothing is prepared again; the releases are counted
  releases_ = 0;
  for (auto &processable : processables_)
    {
      EXPECT_CALL (*processable, prepare_for_processing_impl (_, _)).Times (0);
      ON_CALL (*processable, release_resources ()).WillByDefault ([this] {
        ++releases_;
      });
    }
  const auto acquisitions_before = engine_lock_acquisitions_;

  dispatcher_->update_latencies ();

  // Processing was not paused, nothing was released, and the installed
  // generation is unchanged until the engine installs the copy before
  // its next cycles
  EXPECT_EQ (engine_lock_acquisitions_, acquisitions_before);
  EXPECT_EQ (releases_, 0);
  EXPECT_EQ (dispatcher_->get_max_route_playback_latency (), units::samples (0));

  EXPECT_CALL (*processables_[0], process_block (_, _, _, _)).Times (1);
  EXPECT_CALL (*processables_[1], process_block (_, _, _, _)).Times (1);
  EXPECT_CALL (*processables_[2], process_block (_, _, _, _)).Times (1);
  const auto time_info = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (256));
  dispatcher_->install_published_graph ();
  dispatcher_->start_cycle (
    *transport_, time_info, units::samples (0), true, *tempo_map_);

  EXPECT_EQ (
    dispatcher_->get_max_route_playback_latency (), units::samples (128));
}

TEST_F (DspGraphDispatcherTest, UpdateLatenciesBeforeTheFirstRebuildDoesNothing)
{
  create_dispatcher ();
  EXPECT_NO_THROW (dispatcher_->update_latencies ());
  EXPECT_EQ (dispatcher_->get_max_route_playback_latency (), units::samples (0));
}

TEST_F (DspGraphDispatcherTest, LatencyUpdateRequestedDuringARebuildIsCoveredByIt)
{
  // The production engine processing lock is non-recursive; model it here
  // so nested acquisitions fail (without deadlocking the test)
  run_function_with_engine_lock_ = [this] (std::function<void ()> func) {
    ++engine_lock_acquisitions_;
    EXPECT_FALSE (engine_lock_held_) << "engine lock acquired re-entrantly";
    engine_lock_held_ = true;
    func ();
    engine_lock_held_ = false;
  };

  int build_count = 0;
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .WillRepeatedly ([&] (graph::Graph &graph) {
      ++build_count;
      auto * node1 = graph.add_node_for_processable (*processables_[0]);
      auto * node2 = graph.add_node_for_processable (*processables_[1]);
      graph.connect (
        *node2, *graph.add_node_for_processable (*processables_[2]));
      graph.connect (*node1, *node2);
      if (trigger_reentrant_latency_update_)
        {
          trigger_reentrant_latency_update_ = false;
          // A plugin reporting a latency change while it is activated
          // surfaces here as a re-entrant latency update
          dispatcher_->update_latencies ();
        }
    });

  create_dispatcher ();

  // The first rebuild creates the scheduler, without the lock
  dispatcher_->rebuild_graph ();
  ASSERT_EQ (build_count, 1);
  ASSERT_EQ (engine_lock_acquisitions_, 0);

  trigger_reentrant_latency_update_ = true;
  dispatcher_->rebuild_graph ();

  // The rebuild in progress reads the latency of every node, so the
  // re-entrant latency update is covered by it: no nested lock
  // acquisition, no extra pass
  EXPECT_EQ (engine_lock_acquisitions_, 0);
  EXPECT_EQ (build_count, 2);
}

TEST_F (DspGraphDispatcherTest, RebuildRequestedDuringARebuildIsIgnored)
{
  run_function_with_engine_lock_ = [this] (std::function<void ()> func) {
    ++engine_lock_acquisitions_;
    EXPECT_FALSE (engine_lock_held_) << "engine lock acquired re-entrantly";
    engine_lock_held_ = true;
    func ();
    engine_lock_held_ = false;
  };

  int build_count = 0;
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .WillRepeatedly ([&] (graph::Graph &graph) {
      ++build_count;
      auto * node1 = graph.add_node_for_processable (*processables_[0]);
      auto * node2 = graph.add_node_for_processable (*processables_[1]);
      graph.connect (
        *node2, *graph.add_node_for_processable (*processables_[2]));
      graph.connect (*node1, *node2);
      if (trigger_reentrant_rebuild_)
        {
          trigger_reentrant_rebuild_ = false;
          dispatcher_->rebuild_graph ();
        }
    });

  create_dispatcher ();

  dispatcher_->rebuild_graph ();
  ASSERT_EQ (build_count, 1);
  ASSERT_EQ (engine_lock_acquisitions_, 0);

  trigger_reentrant_rebuild_ = true;
  dispatcher_->rebuild_graph ();

  // Re-entrant requests must not nest or trigger a follow-up rebuild
  EXPECT_EQ (engine_lock_acquisitions_, 0);
  EXPECT_EQ (build_count, 2);
}

TEST_F (DspGraphDispatcherTest, RebuildRequestedDuringALatencyUpdateRunsAfter)
{
  run_function_with_engine_lock_ = [this] (std::function<void ()> func) {
    ++engine_lock_acquisitions_;
    EXPECT_FALSE (engine_lock_held_) << "engine lock acquired re-entrantly";
    engine_lock_held_ = true;
    func ();
    engine_lock_held_ = false;
  };

  int build_count = 0;
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .WillRepeatedly ([&] (graph::Graph &graph) {
      ++build_count;
      auto * node1 = graph.add_node_for_processable (*processables_[0]);
      auto * node2 = graph.add_node_for_processable (*processables_[1]);
      graph.connect (
        *node2, *graph.add_node_for_processable (*processables_[2]));
      graph.connect (*node1, *node2);
    });

  create_dispatcher ();

  // The first rebuild creates the scheduler, without the lock
  dispatcher_->rebuild_graph ();
  ASSERT_EQ (build_count, 1);
  ASSERT_EQ (engine_lock_acquisitions_, 0);

  // A rebuild requested while a latency update is in progress runs after
  // it. The request is posted from the main-thread function of the
  // latency update
  trigger_reentrant_rebuild_ = true;
  dispatcher_->update_latencies ();

  EXPECT_EQ (build_count, 2) << "the deferred rebuild did not run";
  // The deferred rebuild takes no engine lock
  EXPECT_EQ (engine_lock_acquisitions_, 0);
}

TEST_F (DspGraphDispatcherTest, StartCycleInRealtimeContext)
{
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .Times (1)
    .WillOnce ([this] (graph::Graph &graph) {
      auto * node1 = graph.add_node_for_processable (*processables_[0]);
      auto * node2 = graph.add_node_for_processable (*processables_[1]);
      auto * node3 = graph.add_node_for_processable (*processables_[2]);

      graph.connect (*node1, *node2);
      graph.connect (*node2, *node3);
    });

  create_dispatcher ();
  dispatcher_->rebuild_graph ();

  // Expect process_block to be called for each node
  EXPECT_CALL (*processables_[0], process_block (_, _, _, _)).Times (1);
  EXPECT_CALL (*processables_[1], process_block (_, _, _, _)).Times (1);
  EXPECT_CALL (*processables_[2], process_block (_, _, _, _)).Times (1);

  const auto time_info = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (256));

  dispatcher_->start_cycle (
    *transport_, time_info, units::samples (0), true, *tempo_map_);

  // Should be marked as processing kickoff thread
  EXPECT_TRUE (dispatcher_->is_processing_kickoff_thread ());
}

TEST_F (DspGraphDispatcherTest, StartCycleInNonRealtimeContext)
{
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .Times (1)
    .WillOnce ([this] (graph::Graph &graph) {
      auto * node1 = graph.add_node_for_processable (*processables_[0]);
      auto * node2 = graph.add_node_for_processable (*processables_[1]);
      auto * node3 = graph.add_node_for_processable (*processables_[2]);

      graph.connect (*node1, *node2);
      graph.connect (*node2, *node3);
    });

  create_dispatcher ();
  dispatcher_->rebuild_graph ();

  // Expect process_block to be called for each node
  EXPECT_CALL (*processables_[0], process_block (_, _, _, _)).Times (1);
  EXPECT_CALL (*processables_[1], process_block (_, _, _, _)).Times (1);
  EXPECT_CALL (*processables_[2], process_block (_, _, _, _)).Times (1);

  const auto time_info = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (256));

  dispatcher_->start_cycle (
    *transport_, time_info, units::samples (0), false, *tempo_map_);

  // Should NOT be marked as processing kickoff thread
  EXPECT_FALSE (dispatcher_->is_processing_kickoff_thread ());
}

TEST_F (DspGraphDispatcherTest, StartCycleWithLatencyPreroll)
{
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .Times (1)
    .WillOnce ([this] (graph::Graph &graph) {
      auto * node1 = graph.add_node_for_processable (*processables_[0]);
      auto * node2 = graph.add_node_for_processable (*processables_[1]);
      auto * node3 = graph.add_node_for_processable (*processables_[2]);

      graph.connect (*node1, *node2);
      graph.connect (*node2, *node3);
    });

  // Set up latency expectations
  ON_CALL (*processables_[0], get_single_playback_latency ())
    .WillByDefault (Return (units::samples (128)));
  ON_CALL (*processables_[1], get_single_playback_latency ())
    .WillByDefault (Return (units::samples (64)));
  ON_CALL (*processables_[2], get_single_playback_latency ())
    .WillByDefault (Return (units::samples (32)));

  create_dispatcher ();
  dispatcher_->rebuild_graph ();

  EXPECT_CALL (*processables_[0], process_block (_, _, _, _)).Times (1);
  EXPECT_CALL (*processables_[1], process_block (_, _, _, _)).Times (1);
  // Latency preroll means this will not be processed in this cycle
  // TODO: I haven't done the calculations yet to see if this is correct
  EXPECT_CALL (*processables_[2], process_block (_, _, _, _)).Times (0);

  const auto time_info = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (256));

  constexpr auto remaining_latency_preroll = units::samples (64);
  dispatcher_->start_cycle (
    *transport_, time_info, remaining_latency_preroll, true, *tempo_map_);
}

TEST_F (DspGraphDispatcherTest, CurrentTriggerNodesAccess)
{
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .Times (1)
    .WillOnce ([this] (graph::Graph &graph) {
      auto * node1 = graph.add_node_for_processable (*processables_[0]);
      auto * node2 = graph.add_node_for_processable (*processables_[1]);
      auto * node3 = graph.add_node_for_processable (*processables_[2]);

      graph.connect (*node1, *node2);
      graph.connect (*node2, *node3);
    });

  create_dispatcher ();
  dispatcher_->rebuild_graph ();

  // Should be able to access current trigger nodes
  auto &trigger_nodes = dispatcher_->current_trigger_nodes ();
  EXPECT_GT (trigger_nodes.size (), 0);
}

TEST_F (DspGraphDispatcherTest, ProcessingThreadDetection)
{
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .Times (1)
    .WillOnce ([this] (graph::Graph &graph) {
      auto * node1 = graph.add_node_for_processable (*processables_[0]);
      auto * node2 = graph.add_node_for_processable (*processables_[1]);
      auto * node3 = graph.add_node_for_processable (*processables_[2]);

      graph.connect (*node1, *node2);
      graph.connect (*node2, *node3);
    });

  create_dispatcher ();
  dispatcher_->rebuild_graph ();

  // Initially should not be a processing thread
  EXPECT_FALSE (dispatcher_->is_processing_thread ());

  EXPECT_CALL (*processables_[0], process_block (_, _, _, _)).Times (1);
  EXPECT_CALL (*processables_[1], process_block (_, _, _, _)).Times (1);
  EXPECT_CALL (*processables_[2], process_block (_, _, _, _)).Times (1);

  const auto time_info = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (256));

  // After starting a cycle, main thread might be detected as processing thread
  // depending on implementation, but this test ensures the method doesn't crash
  dispatcher_->start_cycle (
    *transport_, time_info, units::samples (0), true, *tempo_map_);

  // Just ensure the method can be called without issues
  [[maybe_unused]] bool is_processing = dispatcher_->is_processing_thread ();
}

// A rebuild that installs the graph while processing is suspended releases
// the nodes of the installed graph and prepares the new graph again
TEST_F (DspGraphDispatcherTest, RebuildWhileSuspendedReleasesAndPreparesTheNodes)
{
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .Times (2)
    .WillRepeatedly ([this] (graph::Graph &graph) {
      auto * node1 = graph.add_node_for_processable (*processables_[0]);
      auto * node2 = graph.add_node_for_processable (*processables_[1]);
      auto * node3 = graph.add_node_for_processable (*processables_[2]);

      graph.connect (*node1, *node2);
      graph.connect (*node2, *node3);
    });

  create_dispatcher ();

  // First rebuild
  EXPECT_CALL (
    *processables_[0],
    prepare_for_processing_impl (
      units::sample_rate (48000), units::samples (256u)))
    .Times (1);
  EXPECT_CALL (
    *processables_[1],
    prepare_for_processing_impl (
      units::sample_rate (48000), units::samples (256u)))
    .Times (1);
  EXPECT_CALL (
    *processables_[2],
    prepare_for_processing_impl (
      units::sample_rate (48000), units::samples (256u)))
    .Times (1);

  dispatcher_->rebuild_graph ();

  // Second rebuild: the nodes are released and prepared again
  EXPECT_CALL (*processables_[0], release_resources ()).Times (1);
  EXPECT_CALL (*processables_[1], release_resources ()).Times (1);
  EXPECT_CALL (*processables_[2], release_resources ()).Times (1);

  EXPECT_CALL (
    *processables_[0],
    prepare_for_processing_impl (
      units::sample_rate (48000), units::samples (256u)))
    .Times (1);
  EXPECT_CALL (
    *processables_[1],
    prepare_for_processing_impl (
      units::sample_rate (48000), units::samples (256u)))
    .Times (1);
  EXPECT_CALL (
    *processables_[2],
    prepare_for_processing_impl (
      units::sample_rate (48000), units::samples (256u)))
    .Times (1);

  dispatcher_->rebuild_graph_while_suspended ();

  // These will be called again on destruction
  EXPECT_CALL (*processables_[0], release_resources ()).Times (1);
  EXPECT_CALL (*processables_[1], release_resources ()).Times (1);
  EXPECT_CALL (*processables_[2], release_resources ()).Times (1);
}

// A rebuild publishes the new graph without the engine lock: nothing is
// released or prepared again, the next cycle runs the new graph, and the
// drain the rebuild posted frees the nodes that left the graph
TEST_F (DspGraphDispatcherTest, RebuildPublishesWithoutTheEngineLock)
{
  run_function_with_engine_lock_ = [this] (std::function<void ()> func) {
    ++engine_lock_acquisitions_;
    func ();
  };
  build_chain_then_last_node ();

  create_dispatcher ();
  dispatcher_->rebuild_graph ();
  ASSERT_EQ (engine_lock_acquisitions_, 0);

  count_releases_and_expect_no_preparation ();
  dispatcher_->rebuild_graph ();

  EXPECT_EQ (engine_lock_acquisitions_, 0);
  EXPECT_EQ (releases_, 0);
  EXPECT_EQ (posted_.size (), 1u);

  // The next cycle runs the published graph
  EXPECT_CALL (*processables_[0], process_block (_, _, _, _)).Times (0);
  EXPECT_CALL (*processables_[1], process_block (_, _, _, _)).Times (0);
  EXPECT_CALL (*processables_[2], process_block (_, _, _, _)).Times (1);
  run_cycle ();
  EXPECT_EQ (releases_, 0);

  // The drain frees the graph that left: its two nodes are released. The
  // node that both graphs hold stays prepared
  run_posted ();
  EXPECT_EQ (releases_, 2);
  EXPECT_TRUE (posted_.empty ());
}

// A drain that runs before the next cycle started frees nothing and
// posts itself again: the replaced graph exists once a cycle installed
// the published one. The drain after that cycle frees it
TEST_F (DspGraphDispatcherTest, PostedDrainBeforeTheNextCycleIsPostedAgain)
{
  build_chain_then_last_node ();

  create_dispatcher ();
  dispatcher_->rebuild_graph ();
  count_releases_and_expect_no_preparation ();
  dispatcher_->rebuild_graph ();
  ASSERT_EQ (posted_.size (), 1u);
  // The rebuild posts the drain for the next pass of the event loop
  EXPECT_EQ (posted_delays_[0], std::chrono::nanoseconds::zero ());

  // No cycle started since the publish: the drain frees nothing and
  // posts itself again after the recheck interval
  run_posted ();
  EXPECT_EQ (releases_, 0);
  ASSERT_EQ (posted_.size (), 1u);
  EXPECT_EQ (posted_delays_[0], kDrainRecheckInterval);

  run_cycle ();
  EXPECT_EQ (releases_, 0);

  // The drain frees the graph that left: its two nodes are released
  run_posted ();
  EXPECT_EQ (releases_, 2);
  EXPECT_TRUE (posted_.empty ());
}

// Rebuilds in a row share one posted drain, and so does the check that
// the drain posts again
TEST_F (DspGraphDispatcherTest, PostedDrainIsCoalesced)
{
  terminal_processables_ = { processables_[0].get () };
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .WillRepeatedly ([this] (graph::Graph &graph) {
      graph.add_node_for_processable (*processables_[0]);
    });

  create_dispatcher ();
  for (const auto _ : std::views::iota (0, 3))
    {
      dispatcher_->rebuild_graph ();
    }
  EXPECT_EQ (posted_.size (), 1u);

  // No cycle ran, so the drain posted itself again
  run_posted ();
  EXPECT_EQ (posted_.size (), 1u);

  // The post of the next rebuild is coalesced with it
  dispatcher_->rebuild_graph ();
  EXPECT_EQ (posted_.size (), 1u);

  // The cycle installs the published graph, and the drain stops
  run_cycle ();
  run_posted ();
  EXPECT_TRUE (posted_.empty ());
}

// A drain posted before the graph was cleared runs without effect
TEST_F (DspGraphDispatcherTest, PostedDrainAfterClearGraphDoesNothing)
{
  terminal_processables_ = { processables_[0].get () };
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .WillRepeatedly ([this] (graph::Graph &graph) {
      graph.add_node_for_processable (*processables_[0]);
    });
  // Released by clear_graph (); the graph installed then has no node
  EXPECT_CALL (*processables_[0], release_resources ()).Times (1);

  create_dispatcher ();
  dispatcher_->rebuild_graph ();
  dispatcher_->rebuild_graph ();
  ASSERT_EQ (posted_.size (), 1u);

  dispatcher_->clear_graph ();
  run_posted ();

  EXPECT_TRUE (posted_.empty ());
}

// The drain runs on the main thread later, when the device may be closed
// in the meantime: it reads nothing from the device, waits for nothing
// and, as a generation is still pending, posts itself again
TEST_F (DspGraphDispatcherTest, PostedDrainRunsAfterTheDeviceClosed)
{
  terminal_processables_ = { processables_[0].get () };
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .WillRepeatedly ([this] (graph::Graph &graph) {
      graph.add_node_for_processable (*processables_[0]);
    });

  create_dispatcher ();
  dispatcher_->rebuild_graph ();
  dispatcher_->rebuild_graph ();
  ASSERT_EQ (posted_.size (), 1u);

  // No cycle started since the publish
  hw_interface_->set_device_open (false);
  EXPECT_NO_THROW (run_posted ());
  EXPECT_EQ (posted_.size (), 1u);
}

// A drain that runs after the dispatcher was destroyed does nothing. The
// sanitizers detect a touch of the dispatcher
TEST_F (DspGraphDispatcherTest, PostedDrainOutlivingTheDispatcherDoesNothing)
{
  terminal_processables_ = { processables_[0].get () };
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .WillRepeatedly ([this] (graph::Graph &graph) {
      graph.add_node_for_processable (*processables_[0]);
    });

  create_dispatcher ();
  dispatcher_->rebuild_graph ();
  dispatcher_->rebuild_graph ();
  ASSERT_EQ (posted_.size (), 1u);

  dispatcher_.reset ();
  EXPECT_NO_THROW (run_posted ());
  EXPECT_TRUE (posted_.empty ());
}

// A rebuild that installs the graph while processing is suspended, and is
// requested while a rebuild publishes, runs once that rebuild finished: a
// published rebuild does not prepare every node again
TEST_F (
  DspGraphDispatcherTest,
  SuspendedRebuildRequestedDuringAPublishingRebuildRunsAfter)
{
  terminal_processables_ = { processables_[0].get () };
  run_function_with_engine_lock_ = [this] (std::function<void ()> func) {
    ++engine_lock_acquisitions_;
    func ();
  };

  int build_count = 0;
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .WillRepeatedly ([&, this] (graph::Graph &graph) {
      ++build_count;
      graph.add_node_for_processable (*processables_[0]);
      if (trigger_reentrant_suspended_rebuild_)
        {
          trigger_reentrant_suspended_rebuild_ = false;
          dispatcher_->rebuild_graph_while_suspended ();
        }
    });

  create_dispatcher ();
  dispatcher_->rebuild_graph ();
  ASSERT_EQ (engine_lock_acquisitions_, 0);

  trigger_reentrant_suspended_rebuild_ = true;
  dispatcher_->rebuild_graph ();

  EXPECT_EQ (build_count, 3);
  // Only the deferred suspended rebuild took the engine lock
  EXPECT_EQ (engine_lock_acquisitions_, 1);
}

// A rebuild requested while the posted drain runs, as a processable it
// releases may request, runs once the drain finished: the drain releases
// nodes that the new graph may hold
TEST_F (DspGraphDispatcherTest, RebuildRequestedDuringAPostedDrainRunsAfter)
{
  run_function_with_engine_lock_ = [this] (std::function<void ()> func) {
    ++engine_lock_acquisitions_;
    func ();
  };

  int  build_count = 0;
  bool in_release = false;
  bool build_during_release = false;
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .WillRepeatedly ([&, this] (graph::Graph &graph) {
      build_during_release |= in_release;
      if (build_count++ == 0)
        {
          auto * node1 = graph.add_node_for_processable (*processables_[0]);
          auto * node2 = graph.add_node_for_processable (*processables_[1]);
          auto * node3 = graph.add_node_for_processable (*processables_[2]);
          graph.connect (*node1, *node2);
          graph.connect (*node2, *node3);
          return;
        }
      graph.add_node_for_processable (*processables_[2]);
    });

  create_dispatcher ();
  dispatcher_->rebuild_graph ();
  count_releases_and_expect_no_preparation ();
  dispatcher_->rebuild_graph ();
  ASSERT_EQ (posted_.size (), 1u);

  EXPECT_CALL (*processables_[0], process_block (_, _, _, _)).Times (0);
  EXPECT_CALL (*processables_[1], process_block (_, _, _, _)).Times (0);
  EXPECT_CALL (*processables_[2], process_block (_, _, _, _)).Times (2);
  // The next cycle installs the published graph
  run_cycle ();
  ASSERT_EQ (engine_lock_acquisitions_, 0);

  // The drain releases the two nodes that left the graph. The release of
  // the first one requests a rebuild
  ON_CALL (*processables_[0], release_resources ()).WillByDefault ([&, this] {
    ++releases_;
    in_release = true;
    dispatcher_->rebuild_graph ();
    in_release = false;
  });
  run_posted ();

  // The drain released both nodes, and the rebuild ran after it: it built
  // the graph once more, outside the release, and posted a drain
  EXPECT_EQ (releases_, 2);
  EXPECT_FALSE (build_during_release);
  EXPECT_EQ (build_count, 3);
  EXPECT_EQ (posted_.size (), 1u);
  EXPECT_EQ (engine_lock_acquisitions_, 0);

  // The graph built by the deferred rebuild runs the next cycle
  run_cycle ();
}

// A latency update requested while the posted drain runs runs once the
// drain finished: a drain reads no latency
TEST_F (DspGraphDispatcherTest, LatencyUpdateRequestedDuringAPostedDrainRunsAfter)
{
  build_chain_then_last_node ();

  create_dispatcher ();
  dispatcher_->rebuild_graph ();
  count_releases_and_expect_no_preparation ();
  dispatcher_->rebuild_graph ();
  ASSERT_EQ (posted_.size (), 1u);
  EXPECT_CALL (*processables_[2], process_block (_, _, _, _)).Times (2);
  run_cycle ();
  ASSERT_EQ (dispatcher_->get_max_route_playback_latency (), units::samples (0));

  // A node reports a latency, and the release of a node the drain frees
  // requests the latency update
  ON_CALL (*processables_[2], get_single_playback_latency ())
    .WillByDefault (Return (units::samples (128)));
  ON_CALL (*processables_[0], release_resources ()).WillByDefault ([this] {
    ++releases_;
    dispatcher_->update_latencies ();
  });
  run_posted ();

  // The update ran after the drain: the copy it published has the latency,
  // and the next cycle installs it
  EXPECT_EQ (releases_, 2);
  EXPECT_EQ (dispatcher_->get_max_route_playback_latency (), units::samples (0));
  run_cycle ();
  EXPECT_EQ (
    dispatcher_->get_max_route_playback_latency (), units::samples (128));
}

TEST_F (DspGraphDispatcherTest, PreprocessAtStartOfCycleNoThrow)
{
  create_dispatcher ();

  const auto time_info = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (256));

  // This should not throw even without a scheduler
  EXPECT_NO_THROW ({
    // Access private method through a test-specific approach
    // Since preprocess_at_start_of_cycle is private, we test it indirectly
    // through start_cycle which calls it
    dispatcher_->start_cycle (
      *transport_, time_info, units::samples (0), false, *tempo_map_);
  });
}

TEST_F (DspGraphDispatcherTest, DynamicTerminalProviderAffectsPruning)
{
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_))
    .Times (2)
    .WillRepeatedly ([this] (graph::Graph &graph) {
      auto * node1 = graph.add_node_for_processable (*processables_[0]);
      auto * node2 = graph.add_node_for_processable (*processables_[1]);
      auto * node3 = graph.add_node_for_processable (*processables_[2]);
      graph.connect (*node1, *node2);
      graph.connect (*node2, *node3);
    });

  terminal_processables_ = { processables_[2].get () };

  create_dispatcher ();

  EXPECT_CALL (*processables_[0], prepare_for_processing_impl (_, _)).Times (1);
  EXPECT_CALL (*processables_[1], prepare_for_processing_impl (_, _)).Times (1);
  EXPECT_CALL (*processables_[2], prepare_for_processing_impl (_, _)).Times (1);
  dispatcher_->rebuild_graph ();

  const auto time_info = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (256));

  EXPECT_CALL (*processables_[0], process_block (_, _, _, _)).Times (1);
  EXPECT_CALL (*processables_[1], process_block (_, _, _, _)).Times (1);
  EXPECT_CALL (*processables_[2], process_block (_, _, _, _)).Times (1);
  dispatcher_->start_cycle (
    *transport_, time_info, units::samples (0), true, *tempo_map_);

  // Terminal B: C is left out of the next rebuild
  terminal_processables_ = { processables_[1].get () };

  EXPECT_CALL (*processables_[0], release_resources ()).Times (1);
  EXPECT_CALL (*processables_[1], release_resources ()).Times (1);
  EXPECT_CALL (*processables_[2], release_resources ()).Times (1);
  EXPECT_CALL (*processables_[0], prepare_for_processing_impl (_, _)).Times (1);
  EXPECT_CALL (*processables_[1], prepare_for_processing_impl (_, _)).Times (1);
  dispatcher_->rebuild_graph_while_suspended ();

  EXPECT_CALL (*processables_[0], process_block (_, _, _, _)).Times (1);
  EXPECT_CALL (*processables_[1], process_block (_, _, _, _)).Times (1);
  EXPECT_CALL (*processables_[2], process_block (_, _, _, _)).Times (0);
  dispatcher_->start_cycle (
    *transport_, time_info, units::samples (0), true, *tempo_map_);

  EXPECT_CALL (*processables_[0], release_resources ()).Times (1);
  EXPECT_CALL (*processables_[1], release_resources ()).Times (1);
}

}
