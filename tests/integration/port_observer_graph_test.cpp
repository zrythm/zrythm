// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/audio_port.h"
#include "dsp/graph.h"
#include "dsp/graph_node.h"
#include "dsp/graph_scheduler.h"
#include "dsp/itransport.h"
#include "dsp/midi_event.h"
#include "dsp/port_observation_manager.h"
#include "dsp/port_observation_token.h"
#include "dsp/port_observer.h"
#include "dsp/processable_reference.h"
#include "dsp/tempo_map.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"

#include "helpers/scoped_qcoreapplication.h"

#include "unit/dsp/graph_helpers.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace testing;

namespace zrythm::dsp
{

class MockTransportForIntegration : public zrythm::dsp::ITransport
{
public:
  MOCK_METHOD (
    (std::pair<units::sample_t, units::sample_t>),
    loop_range_positions,
    (),
    (const, noexcept, override));
  MOCK_METHOD (
    (std::pair<units::sample_t, units::sample_t>),
    punch_range_positions,
    (),
    (const, noexcept, override));
  MOCK_METHOD (PlayState, play_state, (), (const, noexcept, override));
  MOCK_METHOD (
    units::sample_t,
    playhead_position_in_audio_thread,
    (),
    (const, noexcept, override));
  MOCK_METHOD (bool, loop_enabled, (), (const, noexcept, override));
  MOCK_METHOD (bool, punch_enabled, (), (const, noexcept, override));
  MOCK_METHOD (bool, recording_enabled, (), (const, noexcept, override));
  MOCK_METHOD (
    units::sample_t,
    recording_preroll_frames_remaining,
    (),
    (const, noexcept, override));
  MOCK_METHOD (
    units::sample_t,
    metronome_countin_frames_remaining,
    (),
    (const, noexcept, override));
};

class PortObserverIntegrationTest : public ::testing::Test
{
protected:
  test_helpers::ScopedQCoreApplication app_;
  utils::ObjectRegistry                registry_;
  units::sample_rate_t        sample_rate_{ units::sample_rate (48000) };
  units::sample_u32_t         block_length_{ units::samples (256u) };
  TempoMap                    tempo_map_{ sample_rate_ };
  MockTransportForIntegration transport_;

  void SetUp () override
  {
    ON_CALL (transport_, play_state ())
      .WillByDefault (Return (ITransport::PlayState::Paused));
    ON_CALL (transport_, playhead_position_in_audio_thread ())
      .WillByDefault (Return (units::samples (0)));
    ON_CALL (transport_, loop_enabled ()).WillByDefault (Return (false));
    ON_CALL (transport_, punch_enabled ()).WillByDefault (Return (false));
    ON_CALL (transport_, recording_enabled ()).WillByDefault (Return (false));
    ON_CALL (transport_, recording_preroll_frames_remaining ())
      .WillByDefault (Return (units::samples (0)));
    ON_CALL (transport_, metronome_countin_frames_remaining ())
      .WillByDefault (Return (units::samples (0)));
    ON_CALL (transport_, loop_range_positions ())
      .WillByDefault (
        Return (std::make_pair (units::samples (0), units::samples (48000))));
    ON_CALL (transport_, punch_range_positions ())
      .WillByDefault (
        Return (std::make_pair (units::samples (0), units::samples (48000))));
  }
};

TEST_F (PortObserverIntegrationTest, ObserverCapturesDataThroughGraphCycle)
{
  auto port_ref = utils::create_object<AudioPort> (
    registry_, u8"Graph Audio", PortFlow::Output, SpeakerArrangement::mono ());
  auto * port = port_ref.get_object_as<AudioPort> ();

  auto observer = std::make_unique<PortObserver> (registry_, *port);

  graph::Graph graph;
  auto *       port_node =
    graph.add_node (std::make_unique<graph::GraphNode> (1, *port));
  auto * obs_node =
    graph.add_node (std::make_unique<graph::GraphNode> (2, *observer));
  graph.connect (*port_node, *obs_node);

  auto scheduler = std::make_unique<graph::GraphScheduler> (
    graph_test::take_no_reference (registry_),
    [] (std::function<void ()> f) { f (); }, sample_rate_, block_length_);
  scheduler->replace_generation_while_suspended (
    std::move (graph).finalize (), sample_rate_, block_length_);
  scheduler->start_threads (1);

  port->buffers ()->clear ();
  port->buffers ()->getWritePointer (0)[0] = 0.75f;

  auto time_info = graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), block_length_);

  scheduler->run_cycle (time_info, units::samples (0), transport_, tempo_map_);
  scheduler->terminate_threads ();

  EXPECT_GT (observer->audio_ring (0).read_space (), 0u);
  float sample = 0.f;
  observer->audio_ring (0).read (sample);
  EXPECT_FLOAT_EQ (sample, 0.75f);
}

TEST_F (PortObserverIntegrationTest, ObserverDrainPopulatesTokenCache)
{
  auto port_ref = utils::create_object<AudioPort> (
    registry_, u8"Drain Audio", PortFlow::Output, SpeakerArrangement::mono ());
  auto * port = port_ref.get_object_as<AudioPort> ();

  PortObservationManager manager (registry_);
  ObservationToken       token (manager, *port);
  auto *                 observer = manager.get_observer (*port);
  ASSERT_NE (observer, nullptr);

  graph::Graph graph;
  auto *       port_node =
    graph.add_node (std::make_unique<graph::GraphNode> (1, *port));
  auto * obs_node =
    graph.add_node (std::make_unique<graph::GraphNode> (2, *observer));
  graph.connect (*port_node, *obs_node);

  auto scheduler = std::make_unique<graph::GraphScheduler> (
    graph_test::take_no_reference (registry_),
    [] (std::function<void ()> f) { f (); }, sample_rate_, block_length_);
  scheduler->replace_generation_while_suspended (
    std::move (graph).finalize (), sample_rate_, block_length_);
  scheduler->start_threads (1);

  port->buffers ()->clear ();
  port->buffers ()->getWritePointer (0)[0] = 0.42f;

  auto time_info = graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), block_length_);

  scheduler->run_cycle (time_info, units::samples (0), transport_, tempo_map_);
  scheduler->terminate_threads ();

  manager.drain_all ();

  auto &cache = token.cache ();
  ASSERT_FALSE (cache.audio[0].empty ());
  EXPECT_FLOAT_EQ (cache.audio[0].front (), 0.42f);
}

// An observer whose observation ended stays alive while the installed
// generation holds it, still processes cycles, and is deleted when the
// scheduler is destroyed
TEST_F (
  PortObserverIntegrationTest,
  ObserverOfAnEndedObservationIsHeldByTheGeneration)
{
  auto port_ref = utils::create_object<AudioPort> (
    registry_, u8"Held Audio", PortFlow::Output, SpeakerArrangement::mono ());
  auto * port = port_ref.get_object_as<AudioPort> ();

  PortObserver * observer = nullptr;
  QUuid          observer_uuid;
  {
    graph::GraphScheduler scheduler (
      dsp::acquire_processable_reference,
      [] (std::function<void ()> f) { f (); }, sample_rate_, block_length_);
    {
      PortObservationManager manager (registry_);
      ObservationToken       token (manager, *port);
      observer = manager.get_observer (*port);
      ASSERT_NE (observer, nullptr);
      observer_uuid = observer->raw_uuid ();

      graph::Graph graph;
      auto *       port_node =
        graph.add_node (std::make_unique<graph::GraphNode> (1, *port));
      auto * obs_node =
        graph.add_node (std::make_unique<graph::GraphNode> (2, *observer));
      graph.connect (*port_node, *obs_node);
      scheduler.replace_generation_while_suspended (
        std::move (graph).finalize (), sample_rate_, block_length_);

      // The manager and the installed generation hold the observer
      EXPECT_EQ (registry_.ref_count (observer_uuid), 2);
    }

    // The observation ended: the generation is the only owner of the
    // observer
    EXPECT_EQ (registry_.ref_count (observer_uuid), 1);

    scheduler.start_threads (1);
    port->buffers ()->clear ();
    port->buffers ()->getWritePointer (0)[0] = 0.75f;

    auto time_info = graph::ProcessBlockInfo::from_position_and_nframes (
      units::samples (0), block_length_);

    scheduler.run_cycle (time_info, units::samples (0), transport_, tempo_map_);
    EXPECT_GT (observer->audio_ring (0).read_space (), 0u);

    scheduler.terminate_threads ();
    EXPECT_EQ (registry_.ref_count (observer_uuid), 1);
  }

  // The scheduler is destroyed: the observer is deleted
  EXPECT_FALSE (registry_.contains (observer_uuid));
}

}
