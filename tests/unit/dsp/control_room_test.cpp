// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <ranges>

#include "dsp/control_room.h"
#include "dsp/fader.h"
#include "dsp/parameter.h"
#include "utils/object_registry.h"
#include "utils/qt.h"
#include "utils/utf8_string.h"

#include "helpers/graph_wiring.h"
#include "helpers/scoped_juce_qapplication.h"

#include "unit/dsp/graph_helpers.h"
#include <gtest/gtest.h>

namespace zrythm::dsp
{

namespace
{
/// Sets the amplitude of a gain parameter.
void
set_amplitude (dsp::ProcessorParameter &parameter, float amplitude)
{
  parameter.setBaseValue (parameter.range ().convertTo0To1 (amplitude));
}
} // namespace

class ControlRoomTest
    : public ::testing::Test,
      public test_helpers::ScopedJuceQApplication
{
protected:
  /// An audio channel fader and the constant level on its input.
  struct ChannelFader
  {
    utils::QObjectUniquePtr<dsp::Fader> fader;
    float                               input_level{};
  };

  void SetUp () override
  {
    // The metronome samples are empty: the tests below only exercise the
    // monitor fader, which does not process the metronome.
    control_room_ = std::make_unique<ControlRoom> (
      registry_, juce::AudioSampleBuffer (), juce::AudioSampleBuffer ());
    mock_transport_ = std::make_unique<dsp::graph_test::MockTransport> ();
    tempo_map_ = std::make_unique<dsp::TempoMap> (units::sample_rate (48000.0));

    monitor_fader ().prepare_for_processing (sample_rate_, max_block_length_);
    monitor_graph_ = make_monitor_graph ();
    monitor_fader ().gain ()->setBaseValue (
      monitor_fader ().gain ()->range ().convertTo0To1 (1.0f));
  }

  void TearDown () override
  {
    if (control_room_ != nullptr)
      {
        monitor_fader ().release_resources ();
      }
    for (auto &channel_fader : channel_faders_)
      {
        channel_fader.fader->release_resources ();
      }
  }

  dsp::Fader &monitor_fader () const { return *control_room_->monitorFader (); }

  /// The wiring of the monitor fader's node.
  const dsp::graph::NodeWiring &monitor_wiring () const
  {
    return test_helpers::wiring_of (monitor_graph_, monitor_fader ());
  }

  /// A graph with the monitor fader and the channel faders. The monitor
  /// node lists the channel faders.
  dsp::graph::FinalizedGraph make_monitor_graph () const
  {
    return test_helpers::make_processor_graph (
      monitor_fader (), {}, [&] (dsp::graph::Graph &graph) {
        for (const auto &channel_fader : channel_faders_)
          {
            auto &fader = *channel_fader.fader;
            dsp::ProcessorGraphBuilder::add_nodes (graph, fader);
            dsp::ProcessorGraphBuilder::add_connections (graph, fader);
            EXPECT_TRUE (graph.add_listen_candidate (monitor_fader (), fader));
          }
      });
  }

  /// Adds a channel fader that the control room scans, prepared for
  /// processing and with Listen on or off.
  dsp::Fader &add_channel_fader (float input_level, bool listened)
  {
    auto fader = utils::make_qobject_unique<dsp::Fader> (
      registry_, dsp::PortType::Audio, u8"Test Channel", dsp::Fader::Options{});
    fader->prepare_for_processing (sample_rate_, max_block_length_);
    fader->listen ()->setBaseValue (listened ? 1.0f : 0.0f);
    auto &fader_ref = *fader;
    channel_faders_.push_back (
      { .fader = std::move (fader), .input_level = input_level });
    // The monitor node of a graph built now lists the new fader
    monitor_graph_ = make_monitor_graph ();
    return fader_ref;
  }

  /// Processes every channel fader for one block with its input level.
  void process_channel_faders ()
  {
    const auto time_nfo = dsp::graph::ProcessBlockInfo::
      from_position_and_nframes (units::samples (0), block_length_);
    for (auto &channel_fader : channel_faders_)
      {
        auto &stereo_in = channel_fader.fader->get_stereo_in_port ();
        for (
          const auto sample_index :
          std::views::iota (0, block_length_.in<int> (units::samples)))
          {
            stereo_in.buffers ()->setSample (
              0, sample_index, channel_fader.input_level);
            stereo_in.buffers ()->setSample (
              1, sample_index, channel_fader.input_level);
          }
        channel_fader.fader->process_block (
          test_helpers::wiring_of (monitor_graph_, *channel_fader.fader),
          time_nfo, *mock_transport_, *tempo_map_);
      }
  }

  /// Sets a constant input level, processes enough blocks for the gain
  /// smoother to settle, and returns the first output sample of the left
  /// channel.
  float settled_output_for_constant_input (float input_level)
  {
    auto &stereo_in = monitor_fader ().get_stereo_in_port ();
    auto &stereo_out = monitor_fader ().get_stereo_out_port ();

    const auto time_nfo = dsp::graph::ProcessBlockInfo::
      from_position_and_nframes (units::samples (0), block_length_);

    for (const auto _ : std::views::iota (0, 10))
      {
        for (
          const auto sample_index :
          std::views::iota (0, block_length_.in<int> (units::samples)))
          {
            stereo_in.buffers ()->setSample (0, sample_index, input_level);
            stereo_in.buffers ()->setSample (1, sample_index, input_level);
          }
        process_channel_faders ();
        monitor_fader ().process_block (
          monitor_wiring (), time_nfo, *mock_transport_, *tempo_map_);
      }

    return stereo_out.buffers ()->getSample (0, 0);
  }

  utils::ObjectRegistry                           registry_;
  std::unique_ptr<ControlRoom>                    control_room_;
  dsp::graph::FinalizedGraph                      monitor_graph_;
  std::vector<ChannelFader>                       channel_faders_;
  std::unique_ptr<dsp::graph_test::MockTransport> mock_transport_;
  std::unique_ptr<dsp::TempoMap>                  tempo_map_;
  units::sample_rate_t sample_rate_{ units::sample_rate (48000) };
  units::sample_u32_t  max_block_length_{ units::samples (1024) };
  units::sample_u32_t  block_length_{ units::samples (512) };
};

TEST_F (ControlRoomTest, DimLevelAppliesConfiguredAmplitude)
{
  auto * dim_volume = control_room_->dimVolume ();
  dim_volume->setBaseValue (dim_volume->range ().convertTo0To1 (0.5f));
  control_room_->setDimOutput (true);

  EXPECT_NEAR (settled_output_for_constant_input (1.0f), 0.5f, 0.05f);
}

TEST_F (ControlRoomTest, MuteLevelAppliesConfiguredAmplitude)
{
  auto * mute_volume = control_room_->muteVolume ();
  mute_volume->setBaseValue (mute_volume->range ().convertTo0To1 (0.25f));
  monitor_fader ().mute ()->setBaseValue (1.0f);

  EXPECT_NEAR (settled_output_for_constant_input (1.0f), 0.25f, 0.05f);
}

TEST_F (ControlRoomTest, ListenedFadersAreAddedToTheDimmedOutput)
{
  set_amplitude (*control_room_->dimVolume (), 0.2f);
  set_amplitude (*control_room_->listenVolume (), 0.5f);
  add_channel_fader (/*input_level=*/0.5f, /*listened=*/true);
  add_channel_fader (/*input_level=*/0.9f, /*listened=*/true);
  add_channel_fader (/*input_level=*/0.3f, /*listened=*/false);

  // 0.2 * 1.0 from the dimmed input plus 0.5 * (0.5 + 0.9) from the two
  // listened faders
  EXPECT_NEAR (settled_output_for_constant_input (1.0f), 0.9f, 0.01f);
}

TEST_F (ControlRoomTest, OutputIsUnchangedWhenNoFaderIsListened)
{
  set_amplitude (*control_room_->dimVolume (), 0.2f);
  set_amplitude (*control_room_->listenVolume (), 0.5f);
  add_channel_fader (/*input_level=*/0.9f, /*listened=*/false);

  EXPECT_NEAR (settled_output_for_constant_input (1.0f), 1.0f, 0.01f);
}

// A fader that the monitor node lists already is listed once after a
// second request
TEST_F (ControlRoomTest, FaderRequestedTwiceIsListedOnce)
{
  add_channel_fader (/*input_level=*/0.5f, /*listened=*/true);
  auto &channel_fader = *channel_faders_.front ().fader;

  const auto finalized = test_helpers::make_processor_graph (
    monitor_fader (), {}, [&] (dsp::graph::Graph &graph) {
      dsp::ProcessorGraphBuilder::add_nodes (graph, channel_fader);
      EXPECT_TRUE (graph.add_listen_candidate (monitor_fader (), channel_fader));
      EXPECT_TRUE (graph.add_listen_candidate (monitor_fader (), channel_fader));
    });

  const auto &wiring = test_helpers::wiring_of (finalized, monitor_fader ());
  ASSERT_EQ (wiring.listen_candidates ().size (), 1);
  EXPECT_EQ (wiring.listen_candidates ().front (), &channel_fader);
}

TEST_F (ControlRoomTest, MonoToggleSumsBothChannels)
{
  monitor_fader ().monoToggle ()->setBaseValue (1.0f);

  auto &stereo_in = monitor_fader ().get_stereo_in_port ();
  auto &stereo_out = monitor_fader ().get_stereo_out_port ();

  const auto time_nfo = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), block_length_);

  for (const auto _ : std::views::iota (0, 10))
    {
      for (
        const auto sample_index :
        std::views::iota (0, block_length_.in<int> (units::samples)))
        {
          stereo_in.buffers ()->setSample (0, sample_index, 0.9f);
          stereo_in.buffers ()->setSample (1, sample_index, 0.1f);
        }
      monitor_fader ().process_block (
        monitor_wiring (), time_nfo, *mock_transport_, *tempo_map_);
    }

  const auto left = stereo_out.buffers ()->getSample (0, 0);
  const auto right = stereo_out.buffers ()->getSample (1, 0);
  EXPECT_NEAR (left, right, 0.01f);
}

} // namespace zrythm::dsp
