// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <chrono>
#include <stdexcept>
#include <thread>
#include <tuple>

#include "dsp/engine.h"
#include "dsp/graph_builder.h"
#include "dsp/midi_device_buffer.h"
#include "dsp/processable_reference.h"
#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/tick_types.h"
#include "dsp/transport.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"

#include "helpers/mock_hardware_audio_interface.h"
#include "helpers/mock_hardware_midi_interface.h"
#include "helpers/scoped_juce_qapplication.h"

#include "./graph_helpers.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace testing;
using namespace std::chrono_literals;

namespace zrythm::dsp
{

class AudioEngineTest
    : public ::testing::Test,
      public test_helpers::ScopedJuceQApplication
{
protected:
  using MockProcessable = graph_test::MockProcessable;

  void SetUp () override
  {
    // Create real tempo map
    tempo_map_ = std::make_unique<TempoMap> (units::sample_rate (48000.0));
    tempo_map_wrapper_ = std::make_unique<TempoMapWrapper> (*tempo_map_);

    // Setup config provider with default values
    config_provider_ = {
      .return_to_cue_on_pause_ = [] () { return false; },
      .metronome_countin_bars_ = [] () { return 0; },
      .recording_preroll_bars_ = [] () { return 0; }
    };

    // Create real transport with default settings
    transport_ =
      std::make_unique<Transport> (*tempo_map_wrapper_, config_provider_);

    // Create real graph builder using the actual implementation
    // We'll use a simple mock implementation for testing
    graph_builder_ = std::make_unique<MockGraphBuilder> ();
    mock_graph_builder_ = graph_builder_.get ();
    processable_ = std::make_unique<MockProcessable> ();
    ON_CALL (*graph_builder_, build_graph_impl (_))
      .WillByDefault ([this] (graph::Graph &graph) {
        // Simple graph with 1 node
        graph.add_node_for_processable (*processable_);
      });

    // Create real graph dispatcher
    auto run_function_with_engine_lock = [] (std::function<void ()> func) {
      func ();
    };

    hw_interface_ =
      std::make_unique<test_helpers::MockHardwareAudioInterface> ();

    graph_dispatcher_ = std::make_unique<DspGraphDispatcher> (
      std::move (graph_builder_),
      [this] (const graph::Graph &) {
        return std::span (terminal_processables_);
      },
      *hw_interface_, run_function_with_engine_lock,
      run_function_with_engine_lock, graph_test::take_no_reference (registry_),
      // The drains of these tests may stay posted
      [] (std::function<void ()>, std::chrono::nanoseconds) { });
  }

  /** A dispatcher whose scheduler holds its processables in their
   * registries, as the dispatcher of a project does. */
  std::unique_ptr<DspGraphDispatcher> create_dispatcher_holding_references (
    std::unique_ptr<graph::IGraphBuilder> graph_builder)
  {
    auto run_function_with_engine_lock = [] (std::function<void ()> func) {
      func ();
    };
    return std::make_unique<DspGraphDispatcher> (
      std::move (graph_builder),
      [this] (const graph::Graph &) {
        return std::span (terminal_processables_);
      },
      *hw_interface_, run_function_with_engine_lock,
      run_function_with_engine_lock, dsp::acquire_processable_reference,
      [] (std::function<void ()>, std::chrono::nanoseconds) { });
  }

  // Mock implementation of IGraphBuilder for testing
  class MockGraphBuilder : public graph::IGraphBuilder
  {
  public:
    MOCK_METHOD (void, build_graph_impl, (graph::Graph &), (override));
  };

  std::unique_ptr<TempoMap>         tempo_map_;
  std::unique_ptr<TempoMapWrapper>  tempo_map_wrapper_;
  std::unique_ptr<Transport>        transport_;
  std::unique_ptr<MockProcessable>  processable_;
  std::unique_ptr<MockGraphBuilder> graph_builder_;
  MockGraphBuilder *                mock_graph_builder_ = nullptr;
  /** Outlives the take function the dispatcher's scheduler holds. */
  utils::ObjectRegistry               registry_;
  std::unique_ptr<DspGraphDispatcher> graph_dispatcher_;
  std::vector<graph::IProcessable *>  terminal_processables_;
  std::unique_ptr<test_helpers::MockHardwareAudioInterface> hw_interface_;
  test_helpers::MockHardwareMidiInterface                   midi_interface_;
  Transport::ConfigProvider                                 config_provider_;
};

TEST_F (AudioEngineTest, ConstructorInitializesCorrectly)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  EXPECT_FALSE (engine->activated ());
  EXPECT_FALSE (engine->running ());
  EXPECT_NE (engine->midi_panic_processor (), nullptr);
  EXPECT_EQ (engine->xRunCount (), 0); // Initial value should be 0
}

TEST_F (AudioEngineTest, BlockLengthReturnsCorrectValue)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  EXPECT_EQ (engine->blockLength (), 256);
}

TEST_F (AudioEngineTest, SampleRateReturnsCorrectValue)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  EXPECT_EQ (engine->sampleRate (), 48000);
}

TEST_F (AudioEngineTest, ActivateWithTrueSetsStateToActive)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->activate ();

  EXPECT_TRUE (engine->activated ());
}

TEST_F (AudioEngineTest, ActivateWithFalseSetsStateToInitialized)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  // First activate
  engine->activate ();
  EXPECT_TRUE (engine->activated ());

  // Then deactivate
  engine->deactivate ();
  EXPECT_FALSE (engine->activated ());
}

TEST_F (AudioEngineTest, ActivateWithSameStateDoesNothing)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  // Activate once
  engine->activate ();
  EXPECT_TRUE (engine->activated ());

  // Activate again with same state - should do nothing
  engine->activate ();
  EXPECT_TRUE (engine->activated ());
}

TEST_F (AudioEngineTest, DeactivateBeforeActivateDoesNothing)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->set_running (true);

  // The mock hardware asserts when a callback that was never added is
  // removed
  engine->deactivate ();

  EXPECT_FALSE (engine->activated ());
  EXPECT_TRUE (engine->running ());
}

TEST_F (AudioEngineTest, SetAndGetRunning)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  EXPECT_FALSE (engine->running ());

  engine->set_running (true);
  EXPECT_TRUE (engine->running ());

  engine->set_running (false);
  EXPECT_FALSE (engine->running ());
}

TEST_F (AudioEngineTest, PanicAllCallsMidiPanicProcessor)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->panic_all ();

  // Should not crash - we can't easily verify the midi panic processor call
  // without exposing more internals, but we can at least ensure it doesn't crash
}

TEST_F (AudioEngineTest, PreprocessWithPauseRequestedUpdatesPlayState)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  // Activate and start device to initialize monitor out port buffer
  engine->activate ();

  // Setup transport to return PauseRequested state
  transport_->request_pause ();

  auto lock = engine->get_processing_lock ();

  // Get transport snapshot to test preprocess
  auto snapshot = transport_->get_snapshot ();

  engine->preprocess (snapshot, lock);

  // The pause request is applied
  EXPECT_EQ (snapshot.play_state (), dsp::ITransport::PlayState::Paused);
  EXPECT_EQ (
    transport_->effective_rt_play_state (), dsp::ITransport::PlayState::Paused);
}

TEST_F (AudioEngineTest, PreprocessWithRollRequestedAndNoCountinUpdatesPlayState)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  // Activate and start device to initialize monitor out port buffer
  engine->activate ();

  // Setup transport to return RollRequested state
  transport_->request_roll ();

  auto lock = engine->get_processing_lock ();

  // Get transport snapshot to test preprocess
  auto snapshot = transport_->get_snapshot ();

  engine->preprocess (snapshot, lock);

  // With no count-in, the roll request is applied immediately
  EXPECT_EQ (snapshot.play_state (), dsp::ITransport::PlayState::Rolling);
  EXPECT_EQ (
    transport_->effective_rt_play_state (), dsp::ITransport::PlayState::Rolling);
}

TEST_F (AudioEngineTest, PreprocessWithRollRequestedAndCountinKeepsRequestPending)
{
  // Count-in of 1 bar (the fixture's transport has none, and ConfigProvider
  // is copied at construction, so use a dedicated transport)
  Transport::ConfigProvider countin_config = {
    .return_to_cue_on_pause_ = [] () { return false; },
    .metronome_countin_bars_ = [] () { return 1; },
    .recording_preroll_bars_ = [] () { return 0; }
  };
  Transport countin_transport (*tempo_map_wrapper_, countin_config);

  auto engine = std::make_unique<AudioEngine> (
    countin_transport, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);
  engine->activate ();

  countin_transport.request_roll ();

  auto lock = engine->get_processing_lock ();
  auto snapshot = countin_transport.get_snapshot ();
  ASSERT_GT (snapshot.metronome_countin_frames_remaining (), units::samples (0));

  engine->preprocess (snapshot, lock);

  // The roll request stays pending while the count-in runs
  EXPECT_EQ (snapshot.play_state (), dsp::ITransport::PlayState::RollRequested);
  EXPECT_EQ (
    countin_transport.effective_rt_play_state (),
    dsp::ITransport::PlayState::RollRequested);
}

TEST_F (AudioEngineTest, ProcessWhenNotRunningReturnsSkipped)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  // Activate and start device to initialize monitor out port buffer
  engine->activate ();
  engine->set_running (false);

  auto lock = engine->get_processing_lock ();
  auto result = engine->process (lock, units::samples (256));

  EXPECT_EQ (result, AudioEngine::ProcessReturnStatus::ProcessSkipped);
}

TEST_F (AudioEngineTest, ProcessWithZeroFramesReturnsFailed)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  // Activate and start device to initialize monitor out port buffer
  engine->activate ();
  engine->set_running (true);

  auto lock = engine->get_processing_lock ();
  auto result = engine->process (lock, units::samples (0));

  EXPECT_EQ (result, AudioEngine::ProcessReturnStatus::ProcessFailed);
}

TEST_F (AudioEngineTest, ProcessWhenRunningReturnsCompleted)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  // Activate and start device to initialize monitor out port buffer
  engine->activate ();
  engine->set_running (true);

  auto lock = engine->get_processing_lock ();
  auto result = engine->process (lock, units::samples (256));

  EXPECT_EQ (result, AudioEngine::ProcessReturnStatus::ProcessCompleted);
}

// ============================================================================
// MIDI device management tests
// ============================================================================

TEST_F (AudioEngineTest, MidiDeviceChangeBeforeActivateDoesNothing)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  auto buffer = std::make_shared<dsp::MidiDeviceBuffer> ();
  midi_interface_.simulate_device_change (
    {
      { utils::Utf8String::from_utf8_encoded_string ("dev1"), buffer }
  });

  EXPECT_TRUE (engine->midi_input_processors ().empty ())
    << "No processors should be created before activation — the callback is "
       "not registered yet";
}

TEST_F (AudioEngineTest, MidiDeviceChangeAfterActivateCreatesProcessor)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->activate ();

  auto       buffer = std::make_shared<dsp::MidiDeviceBuffer> ();
  const auto dev_id = utils::Utf8String::from_utf8_encoded_string ("dev1");
  midi_interface_.simulate_device_change (
    {
      { dev_id, buffer }
  });

  EXPECT_EQ (engine->midi_input_processors ().size (), 1u);
  EXPECT_TRUE (engine->midi_input_processors ().contains (dev_id));

  engine->deactivate ();
}

TEST_F (AudioEngineTest, MidiDeviceRemovalRemovesProcessor)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->activate ();

  auto       buffer = std::make_shared<dsp::MidiDeviceBuffer> ();
  const auto dev_id = utils::Utf8String::from_utf8_encoded_string ("dev1");
  midi_interface_.simulate_device_change (
    {
      { dev_id, buffer }
  });
  ASSERT_EQ (engine->midi_input_processors ().size (), 1u);

  midi_interface_.simulate_device_change (
    dsp::IHardwareMidiInterface::BufferMap{});

  EXPECT_TRUE (engine->midi_input_processors ().empty ())
    << "Removing all devices should remove all processors";

  engine->deactivate ();
}

// The processing graph's nodes hold raw references to the per-device MIDI
// input processors. Removing a device keeps its processor alive until the
// graph rebuild that follows has freed the generation that holds it
TEST_F (AudioEngineTest, MidiDeviceRemovalFreesProcessorOnlyAfterGraphRechained)
{
  // The graph holds registered processables only, as the graph of a
  // project does, so the scheduler of the dispatcher holds them
  auto node =
    utils::create_object<graph_test::RegisteredProcessable> (registry_);
  auto   builder = std::make_unique<MockGraphBuilder> ();
  auto * mock_builder = builder.get ();
  auto dispatcher = create_dispatcher_holding_references (std::move (builder));
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *dispatcher,
    *tempo_map_wrapper_);

  ON_CALL (*mock_builder, build_graph_impl (_))
    .WillByDefault ([&] (graph::Graph &graph) {
      graph.add_node_for_processable (
        graph_test::get_registered_processable (node));
      for (const auto &mip : engine->midi_input_processors ())
        {
          dsp::ProcessorGraphBuilder::add_nodes (graph, *mip.second);
          dsp::ProcessorGraphBuilder::add_connections (graph, *mip.second);
        }
    });

  engine->activate ();

  auto       buffer = std::make_shared<dsp::MidiDeviceBuffer> ();
  const auto dev_id = utils::Utf8String::from_utf8_encoded_string ("dev1");
  midi_interface_.simulate_device_change (
    {
      { dev_id, buffer }
  });
  ASSERT_EQ (engine->midi_input_processors ().size (), 1u);

  midi_interface_.simulate_device_change (
    dsp::IHardwareMidiInterface::BufferMap{});

  EXPECT_TRUE (engine->midi_input_processors ().empty ());

  engine->deactivate ();
}

TEST_F (AudioEngineTest, MidiDeviceChangeAfterDeactivateDoesNothing)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->activate ();

  auto       buffer = std::make_shared<dsp::MidiDeviceBuffer> ();
  const auto dev_id = utils::Utf8String::from_utf8_encoded_string ("dev1");
  midi_interface_.simulate_device_change (
    {
      { dev_id, buffer }
  });
  ASSERT_EQ (engine->midi_input_processors ().size (), 1u);

  engine->deactivate ();

  auto       buffer2 = std::make_shared<dsp::MidiDeviceBuffer> ();
  const auto dev_id2 = utils::Utf8String::from_utf8_encoded_string ("dev2");
  midi_interface_.simulate_device_change (
    {
      { dev_id2, buffer2 }
  });

  EXPECT_TRUE (engine->midi_input_processors ().empty ())
    << "Device change after deactivation should not create processors — "
       "callback was unregistered";
}

TEST_F (AudioEngineTest, MultipleMidiDevicesCreateMultipleProcessors)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->activate ();

  auto       buffer_a = std::make_shared<dsp::MidiDeviceBuffer> ();
  auto       buffer_b = std::make_shared<dsp::MidiDeviceBuffer> ();
  const auto dev_a = utils::Utf8String::from_utf8_encoded_string ("devA");
  const auto dev_b = utils::Utf8String::from_utf8_encoded_string ("devB");

  midi_interface_.simulate_device_change (
    {
      { dev_a, buffer_a },
      { dev_b, buffer_b }
  });

  EXPECT_EQ (engine->midi_input_processors ().size (), 2u);
  EXPECT_TRUE (engine->midi_input_processors ().contains (dev_a));
  EXPECT_TRUE (engine->midi_input_processors ().contains (dev_b));

  engine->deactivate ();
}

TEST_F (AudioEngineTest, MidiDeviceSwapRemovesOldAndCreatesNew)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->activate ();

  auto       buffer_a = std::make_shared<dsp::MidiDeviceBuffer> ();
  auto       buffer_b = std::make_shared<dsp::MidiDeviceBuffer> ();
  const auto dev_a = utils::Utf8String::from_utf8_encoded_string ("devA");
  const auto dev_b = utils::Utf8String::from_utf8_encoded_string ("devB");

  midi_interface_.simulate_device_change (
    {
      { dev_a, buffer_a }
  });
  ASSERT_EQ (engine->midi_input_processors ().size (), 1u);
  ASSERT_TRUE (engine->midi_input_processors ().contains (dev_a));

  midi_interface_.simulate_device_change (
    {
      { dev_b, buffer_b }
  });

  EXPECT_EQ (engine->midi_input_processors ().size (), 1u);
  EXPECT_FALSE (engine->midi_input_processors ().contains (dev_a));
  EXPECT_TRUE (engine->midi_input_processors ().contains (dev_b));

  engine->deactivate ();
}

TEST_F (AudioEngineTest, MidiDeviceReplugCreatesNewProcessor)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->activate ();

  auto       buffer = std::make_shared<dsp::MidiDeviceBuffer> ();
  const auto dev_id = utils::Utf8String::from_utf8_encoded_string ("dev1");

  midi_interface_.simulate_device_change (
    {
      { dev_id, buffer }
  });
  ASSERT_EQ (engine->midi_input_processors ().size (), 1u);
  const auto port_uuid_before =
    engine->midi_input_processors ().at (dev_id)->get_output_port ().get_uuid ();

  midi_interface_.simulate_device_change (
    dsp::IHardwareMidiInterface::BufferMap{});

  EXPECT_TRUE (engine->midi_input_processors ().empty ());

  midi_interface_.simulate_device_change (
    {
      { dev_id, buffer }
  });
  ASSERT_EQ (engine->midi_input_processors ().size (), 1u);

  const auto port_uuid_after =
    engine->midi_input_processors ().at (dev_id)->get_output_port ().get_uuid ();
  EXPECT_NE (port_uuid_before, port_uuid_after)
    << "Replugged device should get a new processor instance";

  engine->deactivate ();
}

TEST_F (AudioEngineTest, MidiSameDevicesKeepsExistingProcessors)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->activate ();

  auto       buffer = std::make_shared<dsp::MidiDeviceBuffer> ();
  const auto dev_id = utils::Utf8String::from_utf8_encoded_string ("dev1");

  midi_interface_.simulate_device_change (
    {
      { dev_id, buffer }
  });
  ASSERT_EQ (engine->midi_input_processors ().size (), 1u);
  auto * processor_before = engine->midi_input_processors ().at (dev_id).get ();

  midi_interface_.simulate_device_change (
    {
      { dev_id, buffer }
  });

  ASSERT_EQ (engine->midi_input_processors ().size (), 1u);
  auto * processor_after = engine->midi_input_processors ().at (dev_id).get ();
  EXPECT_EQ (processor_before, processor_after)
    << "Same device set should keep existing processor";

  engine->deactivate ();
}

TEST_F (AudioEngineTest, MidiActivateDeactivateActivateRestoresCallback)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  auto       buffer = std::make_shared<dsp::MidiDeviceBuffer> ();
  const auto dev_id = utils::Utf8String::from_utf8_encoded_string ("dev1");

  engine->activate ();
  midi_interface_.simulate_device_change (
    {
      { dev_id, buffer }
  });
  EXPECT_EQ (engine->midi_input_processors ().size (), 1u);
  engine->deactivate ();

  EXPECT_TRUE (engine->midi_input_processors ().empty ());

  engine->activate ();
  midi_interface_.simulate_device_change (
    {
      { dev_id, buffer }
  });
  EXPECT_EQ (engine->midi_input_processors ().size (), 1u)
    << "Re-activating should register the callback again and accept device "
       "changes";
  engine->deactivate ();
}

TEST_F (AudioEngineTest, PostProcessWithRollingStateUpdatesPlayhead)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  // Activate and start device to initialize monitor out port buffer
  engine->activate ();
  engine->set_running (true);

  // Start rolling to test post_process
  transport_->set_play_state (dsp::ITransport::PlayState::Rolling);

  // Get transport snapshot to test post_process
  auto snapshot = transport_->get_snapshot ();

  // Store initial playhead position
  auto initial_pos =
    transport_->playhead ()->playhead ().position_samples_FOR_TESTING ();

  {
    dsp::PlayheadProcessingGuard guard{ transport_->playhead ()->playhead () };
    engine->advance_playhead_after_processing (
      snapshot, guard, units::samples (128), units::samples (256));
  }

  // Playhead should have advanced by 128 samples
  auto new_pos =
    transport_->playhead ()->playhead ().position_samples_FOR_TESTING ();
  EXPECT_DOUBLE_EQ (
    new_pos.in (units::samples), initial_pos.in (units::samples) + 128);
}

TEST_F (AudioEngineTest, PostProcessWithNonRollingStateDoesNotUpdatePlayhead)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  // Activate and start device to initialize monitor out port buffer
  engine->activate ();
  engine->set_running (true);

  // Ensure transport is paused
  transport_->request_pause ();

  // Get transport snapshot to test post_process
  auto snapshot = transport_->get_snapshot ();

  // Store initial playhead position
  auto initial_pos =
    transport_->playhead ()->playhead ().position_samples_FOR_TESTING ();

  {
    dsp::PlayheadProcessingGuard guard{ transport_->playhead ()->playhead () };
    engine->advance_playhead_after_processing (
      snapshot, guard, units::samples (128), units::samples (256));
  }

  // Playhead should not have advanced since transport is not rolling
  auto new_pos =
    transport_->playhead ()->playhead ().position_samples_FOR_TESTING ();
  EXPECT_EQ (new_pos.in (units::samples), initial_pos.in (units::samples));
}

TEST_F (AudioEngineTest, PauseScopeOnNonRunningEnginePausesAndRestoresNothing)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->set_running (false);

  transport_->setLoopEnabled (false);
  transport_->set_play_state (dsp::ITransport::PlayState::Paused);

  {
    AudioEngine::ProcessingPauseScope pause (*engine);
    EXPECT_FALSE (engine->running ());
  }

  EXPECT_FALSE (engine->running ());
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Paused);
}

TEST_F (AudioEngineTest, HardPauseScopeWhilePlayingStopsProcessing)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->set_running (true);

  // Start rolling and enable loop
  transport_->set_play_state (dsp::ITransport::PlayState::Rolling);
  transport_->setLoopEnabled (true);

  {
    AudioEngine::ProcessingPauseScope pause (
      *engine, { .hard_transport_pause = true });
    EXPECT_FALSE (engine->running ());
    EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Paused);
  }

  // The outermost scope's destruction restores processing and rolls again
  // from the position the pause left the playhead at
  EXPECT_TRUE (engine->running ());
  EXPECT_TRUE (transport_->loopEnabled ());
  EXPECT_EQ (
    transport_->playState (), dsp::ITransport::PlayState::RollRequested);
}

TEST_F (AudioEngineTest, PauseScopeDestructionRestoresStateCapturedAtPause)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->set_running (true);

  // Start rolling and enable loop
  transport_->set_play_state (dsp::ITransport::PlayState::Rolling);
  transport_->setLoopEnabled (true);

  {
    AudioEngine::ProcessingPauseScope pause (
      *engine, { .hard_transport_pause = true });
    // A loop change made during the pause is replaced by the restoration
    transport_->setLoopEnabled (false);
  }

  EXPECT_TRUE (engine->running ());
  EXPECT_TRUE (transport_->loopEnabled ());
  EXPECT_EQ (
    transport_->playState (), dsp::ITransport::PlayState::RollRequested);
}

TEST_F (AudioEngineTest, PauseScopeWhileNotPlayingLeavesTransportUntouched)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->set_running (true);

  transport_->set_play_state (dsp::ITransport::PlayState::Paused);
  transport_->move_playhead (TimelineTick{ units::ticks (1920.0) }, false);

  {
    AudioEngine::ProcessingPauseScope pause (*engine);
  }

  EXPECT_TRUE (engine->running ());
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Paused);
  EXPECT_EQ (
    transport_->playhead ()->playhead ().position_ticks ().asDouble (), 1920.0);
}

TEST_F (AudioEngineTest, EnginePauseDoesNotMovePlayheadToCue)
{
  // Enable return-to-cue: a user-initiated pause moves the playhead to the cue
  // point, but an engine-internal pause must leave the playhead untouched
  config_provider_.return_to_cue_on_pause_ = [] () { return true; };
  transport_ =
    std::make_unique<Transport> (*tempo_map_wrapper_, config_provider_);

  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->set_running (true);

  // Paused away from the cue point (which is at tick 0)
  transport_->set_play_state (dsp::ITransport::PlayState::Paused);
  transport_->move_playhead (TimelineTick{ units::ticks (1920.0) }, false);

  engine->with_paused_processing ([] () { });

  EXPECT_EQ (
    transport_->playhead ()->playhead ().position_ticks ().asDouble (), 1920.0);
}

TEST_F (AudioEngineTest, HardPauseWhilePlayingDoesNotMovePlayheadToCue)
{
  config_provider_.return_to_cue_on_pause_ = [] () { return true; };
  transport_ =
    std::make_unique<Transport> (*tempo_map_wrapper_, config_provider_);

  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->set_running (true);

  transport_->set_play_state (dsp::ITransport::PlayState::Rolling);
  transport_->move_playhead (TimelineTick{ units::ticks (1920.0) }, false);

  {
    AudioEngine::ProcessingPauseScope pause (
      *engine, { .hard_transport_pause = true });
    EXPECT_EQ (
      transport_->playhead ()->playhead ().position_ticks ().asDouble (),
      1920.0);
  }

  EXPECT_EQ (
    transport_->playhead ()->playhead ().position_ticks ().asDouble (), 1920.0);
}

TEST_F (AudioEngineTest, TempoChangeWhilePausedKeepsMusicalPosition)
{
  transport_->set_play_state (dsp::ITransport::PlayState::Paused);
  transport_->move_playhead (TimelineTick{ units::ticks (1920.0) }, false);

  tempo_map_wrapper_->setBaseBpm (tempo_map_wrapper_->baseBpm () * 2.0);

  EXPECT_DOUBLE_EQ (
    transport_->playhead ()->playhead ().position_ticks ().asDouble (), 1920.0);
}

TEST_F (AudioEngineTest, TempoChangeWhileRollingKeepsSamplePosition)
{
  transport_->set_play_state (dsp::ITransport::PlayState::Rolling);
  transport_->move_playhead (TimelineTick{ units::ticks (1920.0) }, false);
  const auto samples_before =
    transport_->playhead ()->playhead ().position_samples_FOR_TESTING ();

  tempo_map_wrapper_->setBaseBpm (tempo_map_wrapper_->baseBpm () * 2.0);

  EXPECT_EQ (
    transport_->playhead ()->playhead ().position_samples_FOR_TESTING ().in (
      units::samples),
    samples_before.in (units::samples));
}

TEST_F (AudioEngineTest, GetProcessingLockReturnsValidLock)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  auto lock = engine->get_processing_lock ();

  // Should be able to acquire the lock
  EXPECT_TRUE (lock.is_acquired ());
}

TEST_F (AudioEngineTest, ReentrantProcessingLockAcquisitionFails)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  auto lock = engine->get_processing_lock ();
  ASSERT_TRUE (lock.is_acquired ());

  // The processing lock is non-recursive: re-acquiring it from the thread
  // that already holds it must fail loudly instead of deadlocking
  EXPECT_DEATH (
    { std::ignore = engine->get_processing_lock (); }, "non-recursive");
}

TEST_F (AudioEngineTest, ProcessingLockIsReacquirableAfterRelease)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  {
    auto lock = engine->get_processing_lock ();
  }

  auto lock2 = engine->get_processing_lock ();
  EXPECT_TRUE (lock2.is_acquired ());
}

TEST_F (AudioEngineTest, TryProcessingLockSucceedsWhenFree)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->activate ();
  engine->set_running (true);

  auto lock = engine->try_get_processing_lock ();
  EXPECT_TRUE (lock.is_acquired ());
  EXPECT_EQ (
    engine->process (lock, units::samples (256)),
    AudioEngine::ProcessReturnStatus::ProcessCompleted);
}

TEST_F (AudioEngineTest, TryProcessingLockFailsWhileHeldByAnotherThread)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->activate ();
  engine->set_running (true);

  // Hold the lock, as the main thread would while flushing or rebuilding
  // the graph
  auto main_lock = engine->get_processing_lock ();

  // A pending request proves the skip happened before get_snapshot(): a
  // running cycle would latch the request into the RT state there
  transport_->request_roll ();

  // The audio thread fails to acquire and skips the cycle before touching
  // any shared state
  {
    std::jthread audio_thread ([&] {
      auto try_lock = engine->try_get_processing_lock ();
      EXPECT_FALSE (try_lock.is_acquired ());
      EXPECT_EQ (
        engine->process (try_lock, units::samples (256)),
        AudioEngine::ProcessReturnStatus::ProcessSkipped);
    });
  }

  // The request was never latched: the RT state still shows the settled
  // pre-request state
  EXPECT_EQ (
    transport_->effective_rt_play_state (), dsp::ITransport::PlayState::Paused);
}

TEST_F (AudioEngineTest, ReentrantTryProcessingLockAcquisitionFails)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  auto lock = engine->get_processing_lock ();
  ASSERT_TRUE (lock.is_acquired ());

  // Try-acquiring from the lock-owning thread is a bug and must fail loudly
  EXPECT_DEATH (
    { std::ignore = engine->try_get_processing_lock (); }, "non-recursive");
}

TEST_F (AudioEngineTest, LoadPercentageReturnsValidValue)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  // Should return a valid percentage (initially 0.0)
  double load = engine->loadPercentage ();
  EXPECT_GE (load, 0.0);
  EXPECT_LE (load, 100.0);
}

TEST_F (AudioEngineTest, XRunCountReturnsValidValue)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  // Should return a valid count (initially 0)
  int xruns = engine->xRunCount ();
  EXPECT_GE (xruns, 0);
}

TEST_F (AudioEngineTest, GetGraphDispatcherReturnsValidDispatcher)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  auto &dispatcher = engine->graph_dispatcher ();

  // Should return a valid reference to the graph dispatcher
  EXPECT_EQ (&dispatcher, &engine->graph_dispatcher ());
}

TEST_F (AudioEngineTest, DestructorDeactivatesIfActive)
{
  {
    auto engine = std::make_unique<AudioEngine> (
      *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
      *tempo_map_wrapper_);

    // Activate the engine first
    engine->activate ();
    EXPECT_TRUE (engine->activated ());

    // Destroying the engine (going out of scope) should call deactivate
    // We can't easily verify this without exposing more internals,
    // but the destructor should be called without crashing
  }
}

TEST_F (AudioEngineTest, WithPausedProcessingResumesOnThrow)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->activate ();
  engine->set_running (true);

  // The exception propagates to the caller...
  EXPECT_THROW (
    engine->with_paused_processing ([] () {
      throw std::runtime_error ("boom");
    }),
    std::runtime_error);

  // ...but the engine must be resumed regardless
  EXPECT_TRUE (engine->running ());
}

TEST_F (AudioEngineTest, OfflineRenderSessionBlocksStateEditsWhileActive)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  const auto render_session = engine->create_offline_render_session ();
  EXPECT_TRUE (engine->offline_render_active ());

  auto func_ran = false;
  engine->with_paused_processing ([&func_ran] () { func_ran = true; });
  EXPECT_FALSE (func_ran);

  render_session.lock ()->finish ();
}

// A function that must run before a graph rebuild is dropped while an
// offline render owns processing, and nothing is rebuilt
TEST_F (AudioEngineTest, RunThenRebuildGraphIsRefusedDuringAnOfflineRender)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  const auto render_session = engine->create_offline_render_session ();
  EXPECT_TRUE (engine->offline_render_active ());

  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_)).Times (0);
  auto func_ran = false;
  engine->run_then_rebuild_graph ([&func_ran] () { func_ran = true; });
  EXPECT_FALSE (func_ran);
  // Checked before the session ends: its end builds the graph again
  ASSERT_TRUE (testing::Mock::VerifyAndClearExpectations (mock_graph_builder_));

  render_session.lock ()->finish ();
}

// A function that must run before a graph rebuild runs while processing
// keeps running, then the graph is published once, and nothing is
// prepared again
TEST_F (AudioEngineTest, RunThenRebuildGraphPublishesWithoutPreparingAgain)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);
  engine->activate ();
  engine->set_running (true);

  EXPECT_CALL (*processable_, prepare_for_processing_impl (_, _)).Times (0);
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_)).Times (1);
  auto func_ran = false;
  engine->run_then_rebuild_graph ([&func_ran] () { func_ran = true; });
  EXPECT_TRUE (func_ran);
  EXPECT_TRUE (engine->running ());
}

// A function that throws ends the call with the graph unchanged
TEST_F (AudioEngineTest, RunThenRebuildGraphBuildsNothingWhenTheFunctionThrows)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);
  engine->activate ();
  engine->set_running (true);

  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_)).Times (0);
  EXPECT_THROW (
    engine->run_then_rebuild_graph ([] () {
      throw std::runtime_error ("boom");
    }),
    std::runtime_error);
  EXPECT_TRUE (engine->running ());
}

// Deactivation would tear the engine down under the render thread's
// feet, so an active session refuses it
TEST_F (AudioEngineTest, OfflineRenderSessionRefusesEngineDeactivation)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->activate ();
  EXPECT_TRUE (engine->activated ());

  const auto render_session = engine->create_offline_render_session ();
  engine->deactivate ();
  EXPECT_TRUE (engine->activated ());

  render_session.lock ()->finish ();
  engine->deactivate ();
  EXPECT_FALSE (engine->activated ());
}

TEST_F (AudioEngineTest, OfflineRenderSessionFinishAllowsStateEditsAgain)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  const auto render_session = engine->create_offline_render_session ().lock ();
  render_session->finish ();
  // A second finish must be a no-op
  render_session->finish ();
  EXPECT_FALSE (engine->offline_render_active ());

  auto func_ran = false;
  engine->with_paused_processing ([&func_ran] () { func_ran = true; });
  EXPECT_TRUE (func_ran);
}

// A session whose completion callbacks never ran is finished when the
// engine is destroyed
TEST_F (AudioEngineTest, AudioEngineDestructorFinishesAbandonedRenderSession)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  const auto render_session = engine->create_offline_render_session ();
  EXPECT_TRUE (engine->offline_render_active ());

  // The session's finish() rebuilds the graph: the builder survives
  // the engine, so this expectation proves the backstop ran it
  EXPECT_CALL (*mock_graph_builder_, build_graph_impl (_)).Times (1);
  engine.reset ();

  EXPECT_TRUE (render_session.expired ());
}

// A finished session stays parked until a new render replaces it
TEST_F (AudioEngineTest, OfflineRenderSessionHandleExpiresWhenReplaced)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  auto first_session = engine->create_offline_render_session ();
  first_session.lock ()->finish ();

  auto second_session = engine->create_offline_render_session ();
  EXPECT_TRUE (first_session.expired ());
  EXPECT_TRUE (engine->offline_render_active ());

  second_session.lock ()->finish ();
  EXPECT_FALSE (engine->offline_render_active ());
}

// A second render while one owns processing is refused
TEST_F (AudioEngineTest, OfflineRenderSessionRefusesSecondRenderWhileActive)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  const auto first_session = engine->create_offline_render_session ();
  EXPECT_TRUE (engine->offline_render_active ());

  const auto second_session = engine->create_offline_render_session ();
  EXPECT_TRUE (second_session.expired ());
  EXPECT_TRUE (engine->offline_render_active ());

  first_session.lock ()->finish ();
}

// Only the outermost pause scope of a nesting chain pauses and resumes
TEST_F (AudioEngineTest, NestedPauseScopesResumeOnlyOnOutermostDestruction)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->set_running (true);
  transport_->set_play_state (dsp::ITransport::PlayState::Rolling);

  {
    AudioEngine::ProcessingPauseScope outer (
      *engine, { .hard_transport_pause = true });
    EXPECT_FALSE (engine->running ());

    {
      AudioEngine::ProcessingPauseScope inner (*engine);
      EXPECT_FALSE (engine->running ());
      EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Paused);
    }

    // The inner scope's destruction must not resume anything
    EXPECT_FALSE (engine->running ());
    EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Paused);
  }

  EXPECT_TRUE (engine->running ());
  EXPECT_EQ (
    transport_->playState (), dsp::ITransport::PlayState::RollRequested);
}

// A transport call that throws during the pause leaves the nesting depth
// balanced: a later scope must still pause and resume the engine
TEST_F (
  AudioEngineTest,
  PauseScopeThrowingTransportPauseKeepsLaterScopesEffective)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->set_running (true);
  transport_->set_play_state (dsp::ITransport::PlayState::Rolling);

  {
    // The connection lives only for the failing pause; destroying the
    // context object breaks it
    QObject throw_context;
    QObject::connect (
      transport_.get (), &Transport::playStateChanged, &throw_context,
      [] (dsp::ITransport::PlayState) { throw std::runtime_error ("boom"); });
    EXPECT_THROW (
      AudioEngine::ProcessingPauseScope (
        *engine, { .hard_transport_pause = true }),
      std::runtime_error);
  }

  {
    AudioEngine::ProcessingPauseScope pause (*engine);
    EXPECT_FALSE (engine->running ());
  }
  EXPECT_TRUE (engine->running ());
}

TEST_F (AudioEngineTest, WithPausedProcessingThrowingBodyRestoresTransport)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->set_running (true);
  transport_->set_play_state (dsp::ITransport::PlayState::Rolling);

  EXPECT_THROW (
    engine->with_paused_processing ([] () {
      throw std::runtime_error ("boom");
    }),
    std::runtime_error);

  EXPECT_TRUE (engine->running ());
  EXPECT_EQ (
    transport_->playState (), dsp::ITransport::PlayState::RollRequested);
}

TEST_F (AudioEngineTest, KeepPausedLeavesEnginePausedAfterScopeDestruction)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->set_running (true);

  {
    AudioEngine::ProcessingPauseScope pause (*engine);
    pause.keep_paused ();
  }

  EXPECT_FALSE (engine->running ());
}

TEST_F (AudioEngineTest, DeactivateKeepsEnginePausedAndReactivateIsIdempotent)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->activate ();
  engine->set_running (true);

  engine->deactivate ();
  EXPECT_FALSE (engine->activated ());
  EXPECT_FALSE (engine->running ());

  engine->activate ();
  engine->activate ();
  EXPECT_TRUE (engine->activated ());
}

TEST_F (AudioEngineTest, OfflineRenderSessionFinishResumesEngineExactlyOnce)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->set_running (true);

  const auto render_session = engine->create_offline_render_session ().lock ();
  EXPECT_FALSE (engine->running ());

  render_session->finish ();
  EXPECT_TRUE (engine->running ());
  EXPECT_FALSE (engine->offline_render_active ());

  // A second finish must not touch the engine again
  render_session->finish ();
  EXPECT_TRUE (engine->running ());
}

TEST_F (AudioEngineTest, RunWithProcessingSuspendedRestoresRunningOnReturn)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->set_running (true);

  auto body_saw_running = true;
  engine->run_with_processing_suspended ([&engine, &body_saw_running] () {
    body_saw_running = engine->running ();
  });

  EXPECT_FALSE (body_saw_running);
  EXPECT_TRUE (engine->running ());
}

TEST_F (AudioEngineTest, RunWithProcessingSuspendedRestoresRunningOnThrow)
{
  auto engine = std::make_unique<AudioEngine> (
    *transport_, *hw_interface_, midi_interface_, *graph_dispatcher_,
    *tempo_map_wrapper_);

  engine->set_running (true);

  EXPECT_THROW (
    engine->run_with_processing_suspended ([] () {
      throw std::runtime_error ("boom");
    }),
    std::runtime_error);

  EXPECT_TRUE (engine->running ());
}

} // namespace zrythm::dsp
