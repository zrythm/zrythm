// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/midi_event.h"
#include "dsp/passthrough_processors.h"
#include "utils/object_registry.h"
#include "utils/serialization.h"

#include <QObject>

#include "helpers/graph_wiring.h"

#include "unit/dsp/graph_helpers.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace testing;
namespace zrythm::dsp
{

class PassthroughProcessorsTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    registry_ = std::make_unique<utils::ObjectRegistry> ();
    sample_rate_ = units::sample_rate (48000);
    max_block_length_ = units::samples (1024);

    // Set up mock transport
    mock_transport_ = std::make_unique<graph_test::MockTransport> ();
    tempo_map_ = std::make_unique<dsp::TempoMap> (sample_rate_);
  }

  void TearDown () override
  {
    // Release resources after each test
    if (midi_proc_)
      midi_proc_->release_resources ();
    if (audio_proc_)
      audio_proc_->release_resources ();
  }

  /// Processes one block of @p processor with the wiring of its node.
  void process_block (
    ProcessorBase                      &processor,
    const dsp::graph::ProcessBlockInfo &time_nfo)
  {
    const auto graph = test_helpers::make_processor_graph (processor);
    processor.process_block (
      test_helpers::wiring_of (graph, processor), time_nfo, *mock_transport_,
      *tempo_map_);
  }

  std::unique_ptr<utils::ObjectRegistry>      registry_;
  units::sample_rate_t                        sample_rate_;
  units::sample_u32_t                         max_block_length_;
  std::unique_ptr<MidiPassthroughProcessor>   midi_proc_;
  std::unique_ptr<StereoPassthroughProcessor> audio_proc_;
  std::unique_ptr<graph_test::MockTransport>  mock_transport_;
  std::unique_ptr<dsp::TempoMap>              tempo_map_;
};

TEST_F (PassthroughProcessorsTest, MidiPassthroughBasic)
{
  midi_proc_ = std::make_unique<MidiPassthroughProcessor> (*registry_);
  midi_proc_->prepare_for_processing (sample_rate_, max_block_length_);

  // Get ports through public accessors
  auto &midi_in = midi_proc_->get_midi_in_port (0);
  auto &midi_out = midi_proc_->get_midi_out_port (0);

  // Create test event
  const auto test_event =
    dsp::midi_event::make_note_on (0, 0x3C, 0x7F, units::samples (3));
  midi_in.buffer_.push_back (test_event.time_, test_event.data ());

  // Process
  auto time_nfo = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (512));
  process_block (*midi_proc_, time_nfo);

  // Verify
  ASSERT_EQ (midi_out.buffer_.size (), 1);
  auto out_data = (*midi_out.buffer_.begin ()).data ();
  auto ev_data = test_event.data ();
  ASSERT_EQ (out_data.size (), ev_data.size ());
  EXPECT_TRUE (std::ranges::equal (out_data, ev_data));
}

TEST_F (PassthroughProcessorsTest, AudioPassthroughBasic)
{
  audio_proc_ = std::make_unique<StereoPassthroughProcessor> (*registry_);
  audio_proc_->prepare_for_processing (sample_rate_, max_block_length_);

  // Get ports through public accessors
  auto &in = audio_proc_->get_audio_in_port ();
  auto &out = audio_proc_->get_audio_out_port ();

  // Fill buffers with test data
  for (int i = 0; i < 512; i++)
    {
      in.buffers ()->setSample (0, i, static_cast<float> (i) * 0.01f);
      in.buffers ()->setSample (1, i, static_cast<float> (i) * -0.01f);
      EXPECT_NEAR (out.buffers ()->getSample (0, i), 0.f, 1e-6f);
      EXPECT_NEAR (out.buffers ()->getSample (1, i), 0.f, 1e-6f);
    }

  // Process
  auto time_nfo = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (512));
  process_block (*audio_proc_, time_nfo);

  // Verify
  for (int i = 0; i < 512; i++)
    {
      EXPECT_NEAR (out.buffers ()->getSample (0, i), i * 0.01f, 1e-4f);
      EXPECT_NEAR (out.buffers ()->getSample (1, i), i * -0.01f, 1e-4f);
    }
}

TEST_F (PassthroughProcessorsTest, ResourceManagement)
{
  // Test prepare/release cycle
  midi_proc_ = std::make_unique<MidiPassthroughProcessor> (*registry_);
  audio_proc_ = std::make_unique<StereoPassthroughProcessor> (*registry_);

  // Prepare resources
  midi_proc_->prepare_for_processing (sample_rate_, max_block_length_);
  audio_proc_->prepare_for_processing (sample_rate_, max_block_length_);

  // Verify buffers are allocated
  auto &audio_in = audio_proc_->get_audio_in_port ();
  EXPECT_GE (
    units::samples (audio_in.buffers ()->getNumSamples ()), max_block_length_);

  // Release resources
  midi_proc_->release_resources ();
  audio_proc_->release_resources ();

  // Should handle multiple releases safely
  midi_proc_->release_resources ();
  audio_proc_->release_resources ();
}

TEST_F (PassthroughProcessorsTest, JsonSerializationRoundtrip)
{
  // MIDI processor
  {
    MidiPassthroughProcessor orig (*registry_);
    orig.prepare_for_processing (sample_rate_, max_block_length_);

    nlohmann::json           j = orig;
    MidiPassthroughProcessor deserialized (*registry_);
    from_json (j, deserialized);

    // Reinitialize after deserialization
    deserialized.prepare_for_processing (sample_rate_, max_block_length_);

    // Verify ports
    EXPECT_EQ (
      orig.get_midi_in_port (0).get_uuid (),
      deserialized.get_midi_in_port (0).get_uuid ());
    EXPECT_EQ (
      orig.get_midi_out_port (0).get_uuid (),
      deserialized.get_midi_out_port (0).get_uuid ());
  }

  // Audio processor
  {
    StereoPassthroughProcessor orig (*registry_);
    orig.prepare_for_processing (sample_rate_, max_block_length_);

    nlohmann::json             j = orig;
    StereoPassthroughProcessor deserialized (*registry_);
    from_json (j, deserialized);

    // Reinitialize after deserialization
    deserialized.prepare_for_processing (sample_rate_, max_block_length_);

    // Verify ports
    EXPECT_EQ (
      orig.get_audio_in_port ().get_uuid (),
      deserialized.get_audio_in_port ().get_uuid ());
    EXPECT_EQ (
      orig.get_audio_out_port ().get_uuid (),
      deserialized.get_audio_out_port ().get_uuid ());
  }
}

TEST_F (PassthroughProcessorsTest, PortInitialization)
{
  midi_proc_ = std::make_unique<MidiPassthroughProcessor> (*registry_);
  audio_proc_ = std::make_unique<StereoPassthroughProcessor> (*registry_);

  midi_proc_->prepare_for_processing (sample_rate_, max_block_length_);
  audio_proc_->prepare_for_processing (sample_rate_, max_block_length_);

  // Verify MIDI ports
  auto &midi_in = midi_proc_->get_midi_in_port (0);
  auto &midi_out = midi_proc_->get_midi_out_port (0);
  EXPECT_EQ (midi_in.flow (), PortFlow::Input);
  EXPECT_EQ (midi_out.flow (), PortFlow::Output);
  EXPECT_EQ (midi_in.get_label (), u8"MIDI Passthrough In");
  EXPECT_EQ (midi_out.get_label (), u8"MIDI Passthrough Out");

  // Verify audio ports
  auto &audio_in = audio_proc_->get_audio_in_port ();
  auto &audio_out = audio_proc_->get_audio_out_port ();

  EXPECT_EQ (audio_in.flow (), PortFlow::Input);
  EXPECT_EQ (audio_out.flow (), PortFlow::Output);
  EXPECT_EQ (audio_in.get_label (), u8"Audio Passthrough In");
  EXPECT_EQ (audio_out.get_label (), u8"Audio Passthrough Out");
}

TEST_F (PassthroughProcessorsTest, ZeroFramesProcessing)
{
  midi_proc_ = std::make_unique<MidiPassthroughProcessor> (*registry_);
  audio_proc_ = std::make_unique<StereoPassthroughProcessor> (*registry_);

  midi_proc_->prepare_for_processing (sample_rate_, max_block_length_);
  audio_proc_->prepare_for_processing (sample_rate_, max_block_length_);

  auto time_nfo = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (0));

  // Should handle without crashing
  process_block (*midi_proc_, time_nfo);
  process_block (*audio_proc_, time_nfo);
}

TEST_F (PassthroughProcessorsTest, LargeBufferHandling)
{
  const int large_size = 8192;
  audio_proc_ = std::make_unique<StereoPassthroughProcessor> (*registry_);
  audio_proc_->prepare_for_processing (
    sample_rate_, units::samples (large_size));

  // Get ports
  auto &in = audio_proc_->get_audio_in_port ();
  auto &out = audio_proc_->get_audio_out_port ();

  // Fill with pattern
  for (int i = 0; i < large_size; i++)
    {
      in.buffers ()->setSample (0, i, sinf (static_cast<float> (i) * 0.1f));
      in.buffers ()->setSample (1, i, cosf (static_cast<float> (i) * 0.1f));
    }

  auto time_nfo = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (large_size));
  process_block (*audio_proc_, time_nfo);

  // Verify
  for (int i = 0; i < large_size; i++)
    {
      EXPECT_NEAR (out.buffers ()->getSample (0, i), sinf (i * 0.1f), 1e-4f);
      EXPECT_NEAR (out.buffers ()->getSample (1, i), cosf (i * 0.1f), 1e-4f);
    }
}

TEST_F (PassthroughProcessorsTest, MultipleProcessingCallsStereo)
{
  audio_proc_ = std::make_unique<StereoPassthroughProcessor> (*registry_);
  audio_proc_->prepare_for_processing (sample_rate_, max_block_length_);

  // Get ports through public accessors
  auto &in = audio_proc_->get_audio_in_port ();
  auto &out = audio_proc_->get_audio_out_port ();

  // Fill buffers with test data for first call
  for (int i = 0; i < 256; i++)
    {
      in.buffers ()->setSample (0, i, static_cast<float> (i) * 0.01f);
      in.buffers ()->setSample (1, i, static_cast<float> (i) * -0.01f);
    }

  // First process call
  auto time_nfo1 = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (256));
  process_block (*audio_proc_, time_nfo1);

  // Verify first processing
  for (int i = 0; i < 256; i++)
    {
      EXPECT_NEAR (out.buffers ()->getSample (0, i), i * 0.01f, 1e-4f);
      EXPECT_NEAR (out.buffers ()->getSample (1, i), i * -0.01f, 1e-4f);
    }

  // Clear input buffer and fill with new data for second call
  in.buffers ()->clear ();
  for (int i = 0; i < 256; i++)
    {
      in.buffers ()->setSample (0, i, static_cast<float> (i) * 0.02f);
      in.buffers ()->setSample (1, i, static_cast<float> (i) * -0.02f);
    }

  // Second process call
  auto time_nfo2 = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (256), units::samples (256));
  process_block (*audio_proc_, time_nfo2);

  // Verify second processing (should not accumulate with first)
  for (int i = 0; i < 256; i++)
    {
      EXPECT_NEAR (out.buffers ()->getSample (0, i), i * 0.02f, 1e-4f);
      EXPECT_NEAR (out.buffers ()->getSample (1, i), i * -0.02f, 1e-4f);
    }

  // Third call with different offset
  in.buffers ()->clear ();
  for (int i = 0; i < 128; i++)
    {
      in.buffers ()->setSample (0, i, static_cast<float> (i) * 0.03f);
      in.buffers ()->setSample (1, i, static_cast<float> (i) * -0.03f);
    }

  auto time_nfo3 = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (512), units::samples (128));
  process_block (*audio_proc_, time_nfo3);

  // Verify third processing
  for (int i = 0; i < 128; i++)
    {
      EXPECT_NEAR (out.buffers ()->getSample (0, i), i * 0.03f, 1e-4f);
      EXPECT_NEAR (out.buffers ()->getSample (1, i), i * -0.03f, 1e-4f);
    }

  // Verify that previous output samples are not affected (no accumulation).
  // Either values are equal to previous run, or zero, depending on the
  // implementation.
  for (int i = 128; i < 256; i++)
    {
      EXPECT_NEAR (
        out.buffers ()->getSample (0, i), static_cast<float> (i) * 0.02f, 1e-4f);
      EXPECT_NEAR (
        out.buffers ()->getSample (1, i), static_cast<float> (i) * -0.02f,
        1e-4f);
    }
}
}
