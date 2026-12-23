// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <atomic>
#include <chrono>
#include <cmath>
#include <numbers>
#include <semaphore>

#include "dsp/graph.h"
#include "dsp/graph_renderer.h"
#include "dsp/port_all.h"
#include "dsp/processable_reference.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/utf8_string.h"

#include <QEventLoop>
#include <QFuture>
#include <QFutureWatcher>
#include <QThread>

#include "helpers/scoped_qcoreapplication.h"

#include "./graph_helpers.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace testing;
using namespace zrythm::units;

namespace zrythm::dsp
{
class GraphRendererTest : public ::testing::Test
{
protected:
  class SineWaveGenerator
  {
  public:
    SineWaveGenerator (
      AudioPort          &audio_port,
      float               amplitude = 0.1f,
      float               frequency = 440.0f,
      float               sample_rate = 48000.0f,
      units::sample_u32_t latency_frames = units::samples (0))
        : audio_port_ (audio_port), amplitude_ (amplitude),
          frequency_ (frequency), sample_rate_ (sample_rate),
          original_latency_ (latency_frames), prefilled_samples_ (2, 48000)
    {
      // Prepare the samples to output (with enough samples for any test)
      for (
        int i = 0;
        i < prefilled_samples_.getNumSamples ()
              - latency_frames.in<int> (units::samples);
        ++i)
        {
          for (int ch = 0; ch < prefilled_samples_.getNumChannels (); ++ch)
            {
              const float sample =
                amplitude_
                * std::sin (
                  2.0f * std::numbers::pi_v<float>
                  * frequency_ * static_cast<float> (i) / sample_rate_);

              // Account for latency: only generate samples after
              // latency frames
              prefilled_samples_.setSample (
                ch, latency_frames.in<int> (units::samples) + i,
                sample * static_cast<float> (ch + 1));
            }
        }

      // Fill the latency samples with silence
      if (latency_frames > units::samples (0))
        {
          prefilled_samples_.clear (0, latency_frames.in<int> (units::samples));
        }
    }

    void process_block (
      const dsp::graph::ProcessBlockInfo &time_nfo,
      const ITransport                   &transport)
    {
      const auto &buffers = audio_port_.buffers ();
      if (buffers && buffers->getNumChannels () > 0)
        {
          // Copy from prefilled frames
          for (int ch = 0; ch < buffers->getNumChannels (); ++ch)
            {
              buffers->copyFrom (
                ch, time_nfo.buffer_offset_.in<int> (units::samples),
                prefilled_samples_, ch,
                time_nfo.transport_position_.in<int> (units::samples),
                time_nfo.nframes_.in<int> (units::samples));
            }
        }
    }

  private:
    AudioPort                                 &audio_port_;
    float                                      amplitude_ = 0.1f;
    float                                      frequency_ = 440.0f;
    float                                      sample_rate_ = 48000.0f;
    [[maybe_unused]] const units::sample_u32_t original_latency_;
    juce::AudioSampleBuffer                    prefilled_samples_;
  };

  using MockProcessable = zrythm::dsp::graph_test::MockProcessable;

  void SetUp () override
  {
    application_ = std::make_unique<test_helpers::ScopedQCoreApplication> ();

    // Setup default render options
    options_ = GraphRenderer::RenderOptions{
      .sample_rate_ = units::sample_rate (48000),
      .block_length_ = units::samples (256),
      .num_threads_ = 2
    };

    // Create audio ports for testing
    audio_port_ = std::make_unique<AudioPort> (
      u8"TestAudioOut", PortFlow::Output, SpeakerArrangement::stereo ());
    extra_audio_port_ = std::make_unique<AudioPort> (
      u8"TestAudioOut2", PortFlow::Output, SpeakerArrangement::stereo ());
    extra_audio_port_for_summing_ = std::make_unique<AudioPort> (
      u8"TestAudioInForSumming", PortFlow::Input, SpeakerArrangement::stereo ());

    // Create mock processable with default behavior
    processable_ = std::make_unique<MockProcessable> ();
    sine_generator_ = std::make_unique<SineWaveGenerator> (*audio_port_);

    ON_CALL (*processable_, get_node_name ())
      .WillByDefault (Return (u8"test_node"));
    ON_CALL (*processable_, get_single_playback_latency ())
      .WillByDefault (Return (units::samples (0)));
    ON_CALL (*processable_, prepare_for_processing_impl (_, _))
      .WillByDefault (Return ());
    ON_CALL (*processable_, release_resources ()).WillByDefault (Return ());
    ON_CALL (*processable_, process_block (_, _, _, _))
      .WillByDefault (
        [this] (const auto &, auto time_nfo, const auto &transport, const auto &) {
          return sine_generator_->process_block (time_nfo, transport);
        });

    tempo_map_ = std::make_unique<TempoMap> (options_.sample_rate_);
  }

  graph::FinalizedGraph create_simple_test_collection ()
  {
    graph::Graph graph;

    // Create a graph with mock processable as first node connected to audio
    // port
    auto * mock_node =
      graph.add_node (std::make_unique<graph::GraphNode> (1, *processable_));
    auto * audio_port_node =
      graph.add_node (std::make_unique<graph::GraphNode> (2, *audio_port_));

    graph.connect (*mock_node, *audio_port_node);

    return std::move (graph).finalize ();
  }

  auto create_mixed_latency_test_collection (const auto latency)
  {
    graph::Graph graph;

    // Create two mock processables - one with latency, one without
    auto processable_no_latency = std::make_unique<MockProcessable> ();
    auto processable_with_latency = std::make_unique<MockProcessable> ();

    // Setup mock without latency
    ON_CALL (*processable_no_latency, get_node_name ())
      .WillByDefault (Return (u8"no_latency_node"));
    ON_CALL (*processable_no_latency, get_single_playback_latency ())
      .WillByDefault (Return (units::samples (0)));
    ON_CALL (*processable_no_latency, prepare_for_processing_impl (_, _))
      .WillByDefault (Return ());
    ON_CALL (*processable_no_latency, release_resources ())
      .WillByDefault (Return ());
    auto no_latency_generator = std::make_unique<SineWaveGenerator> (
      *audio_port_, 0.05f, 440.0f, 48000.0f, units::samples (0));
    auto * no_latency_generator_ptr = no_latency_generator.get ();
    ON_CALL (*processable_no_latency, process_block (_, _, _, _))
      .WillByDefault (
        [no_latency_generator_ptr] (
          const auto &, auto time_nfo, const auto &transport, const auto &) {
          no_latency_generator_ptr->process_block (time_nfo, transport);
        });

    // Setup mock with latency
    ON_CALL (*processable_with_latency, get_node_name ())
      .WillByDefault (Return (u8"latency_node"));
    ON_CALL (*processable_with_latency, get_single_playback_latency ())
      .WillByDefault (Return (latency));
    ON_CALL (*processable_with_latency, prepare_for_processing_impl (_, _))
      .WillByDefault (Return ());
    ON_CALL (*processable_with_latency, release_resources ())
      .WillByDefault (Return ());
    auto latency_generator = std::make_unique<SineWaveGenerator> (
      *extra_audio_port_, 0.05f, 660.0f, 48000.0f, latency);
    auto * latency_generator_ptr = latency_generator.get ();
    ON_CALL (*processable_with_latency, process_block (_, _, _, _))
      .WillByDefault (
        [latency_generator_ptr] (
          const auto &, auto time_nfo, const auto &transport, const auto &) {
          latency_generator_ptr->process_block (time_nfo, transport);
        });

    // Create graph nodes
    auto * no_latency_node = graph.add_node (
      std::make_unique<graph::GraphNode> (1, *processable_no_latency));
    auto * latency_node = graph.add_node (
      std::make_unique<graph::GraphNode> (2, *processable_with_latency));
    auto * no_latency_audio_port_node =
      graph.add_node (std::make_unique<graph::GraphNode> (3, *audio_port_));
    auto * latency_audio_port_node = graph.add_node (
      std::make_unique<graph::GraphNode> (4, *extra_audio_port_));
    auto * dummy_final_node = graph.add_node (
      std::make_unique<graph::GraphNode> (5, *extra_audio_port_for_summing_));

    // Create the connections
    graph.connect (*no_latency_node, *no_latency_audio_port_node);
    graph.connect (*latency_node, *latency_audio_port_node);
    graph.connect (*no_latency_audio_port_node, *dummy_final_node);
    graph.connect (*latency_audio_port_node, *dummy_final_node);

    // Store the mock processables so they don't get destroyed
    mixed_latency_processables_.push_back (std::move (processable_no_latency));
    mixed_latency_processables_.push_back (std::move (processable_with_latency));

    return std::make_tuple (
      std::move (graph).finalize (), std::move (no_latency_generator),
      std::move (latency_generator));
  }

  auto create_test_range (const auto start, const auto end)
  {
    return std::make_pair (units::samples (start), units::samples (end));
  }
  static void verify_sine_wave_samples (
    const juce::AudioSampleBuffer &result,
    float                          sample_rate = 48000.0f,
    float                          frequency = 440.0f,
    float                          amplitude = 0.1f,
    int                            start_sample = 0,
    int                            num_samples_to_check = -1)
  {
    const auto samples_to_check =
      (num_samples_to_check == -1)
        ? result.getNumSamples ()
        : std::min (num_samples_to_check, result.getNumSamples ());

    for (int ch = 0; ch < result.getNumChannels (); ++ch)
      {
        const auto channel_multiplier = static_cast<float> (ch + 1);

        for (int i = 0; i < samples_to_check; ++i)
          {
            const auto expected_sample =
              amplitude * channel_multiplier
              * std::sin (
                2.0f * std::numbers::pi_v<float>
                * frequency * static_cast<float> (i) / sample_rate);

            const auto actual_sample = result.getSample (ch, i + start_sample);

            // Allow for small floating-point differences
            EXPECT_NEAR (actual_sample, expected_sample, 1e-6f)
              << "Channel " << ch << ", Sample " << i + start_sample
              << ": expected " << expected_sample << ", got " << actual_sample;
          }
      }
  }

  static void verify_samples_are_zero (
    const juce::AudioSampleBuffer &result,
    int                            start_sample = 0,
    int                            num_samples = -1)
  {
    const auto samples_to_check =
      (num_samples == -1)
        ? result.getNumSamples ()
        : std::min (num_samples, result.getNumSamples () - start_sample);

    for (int ch = 0; ch < result.getNumChannels (); ++ch)
      {
        for (int i = start_sample; i < start_sample + samples_to_check; ++i)
          {
            EXPECT_FLOAT_EQ (result.getSample (ch, i), 0.0f)
              << "Channel " << ch << ", Sample " << i << " should be zero";
          }
      }
  }

  /** Outlives the take functions the tests pass to the renderer. */
  utils::ObjectRegistry                                 registry_;
  std::unique_ptr<test_helpers::ScopedQCoreApplication> application_;
  GraphRenderer::RenderOptions                          options_;
  std::unique_ptr<MockProcessable>                      processable_;
  std::unique_ptr<AudioPort>                            audio_port_;
  std::unique_ptr<AudioPort>                            extra_audio_port_;
  std::unique_ptr<AudioPort>                    extra_audio_port_for_summing_;
  std::vector<std::unique_ptr<MockProcessable>> mixed_latency_processables_;
  std::unique_ptr<SineWaveGenerator>            sine_generator_;
  std::unique_ptr<TempoMap>                     tempo_map_;
};

TEST_F (GraphRendererTest, RenderEmptyRange)
{
  auto collection = create_simple_test_collection ();
  auto range = create_test_range (0, 0);

  bool fail_handler_called{};
  auto future =
    GraphRenderer::render_async (
      options_, std::move (collection), [] (auto func) { func (); },
      graph_test::take_no_reference (registry_), range, *tempo_map_)
      .onFailed ([&fail_handler_called] () {
        fail_handler_called = true;
        return juce::AudioSampleBuffer{};
      });

  future.waitForFinished ();
  EXPECT_TRUE (future.isFinished ());
  EXPECT_TRUE (fail_handler_called);
}

TEST_F (GraphRendererTest, RenderSingleBlock)
{
  auto collection = create_simple_test_collection ();
  auto range = create_test_range (0, 256);

  // Expect processing to be called once
  EXPECT_CALL (*processable_, process_block (_, _, _, _)).Times (1);

  auto future = GraphRenderer::render_async (
    options_, std::move (collection),
    [] (std::function<void ()> func) { func (); },
    graph_test::take_no_reference (registry_), range, *tempo_map_);

  auto result = future.result ();
  future.waitForFinished ();

  EXPECT_EQ (result.getNumChannels (), 2);
  EXPECT_EQ (result.getNumSamples (), 256);

  // Verify the sine wave samples are correct
  verify_sine_wave_samples (result);
}

// The render keeps the tempo map as it is when the render starts: a
// change of the caller's map after the first cycle began does not reach
// that cycle
TEST_F (GraphRendererTest, RenderKeepsTheTempoMapOfTheStart)
{
  auto collection = create_simple_test_collection ();
  auto range = create_test_range (0, 512);

  std::binary_semaphore first_cycle_started{ 0 };
  std::binary_semaphore map_changed{ 0 };
  std::atomic<double>   base_bpm_of_first_cycle{ 0.0 };
  std::atomic<int>      cycle_count{ 0 };
  ON_CALL (*processable_, process_block (_, _, _, _))
    .WillByDefault (
      [&] (const auto &, auto time_nfo, const auto &transport, const auto &map) {
        if (cycle_count.fetch_add (1) == 0)
          {
            first_cycle_started.release ();
            map_changed.acquire ();
            base_bpm_of_first_cycle.store (map.base_bpm ().in (units::bpm));
          }
        return sine_generator_->process_block (time_nfo, transport);
      });

  auto future = GraphRenderer::render_async (
    options_, std::move (collection),
    [] (std::function<void ()> func) { func (); },
    graph_test::take_no_reference (registry_), range, *tempo_map_);
  ASSERT_TRUE (first_cycle_started.try_acquire_for (std::chrono::seconds{ 10 }));
  tempo_map_->set_base_bpm (units::bpm (180.0));
  map_changed.release ();
  future.waitForFinished ();
  EXPECT_TRUE (future.isFinished ());
  EXPECT_DOUBLE_EQ (base_bpm_of_first_cycle.load (), 120.0);
}

TEST_F (GraphRendererTest, RenderMultipleBlocks)
{
  auto collection = create_simple_test_collection ();
  auto range = create_test_range (0, 512); // 2 blocks

  // Expect processing to be called twice
  EXPECT_CALL (*processable_, process_block (_, _, _, _)).Times (2);

  auto future = GraphRenderer::render_async (
    options_, std::move (collection),
    [] (std::function<void ()> func) { func (); },
    graph_test::take_no_reference (registry_), range, *tempo_map_);

  auto result = future.result ();
  future.waitForFinished ();

  EXPECT_EQ (result.getNumChannels (), 2);
  EXPECT_EQ (result.getNumSamples (), 512);

  // Verify the sine wave samples are correct across multiple blocks
  verify_sine_wave_samples (result);
}

TEST_F (GraphRendererTest, RenderWithLatency)
{
  // Setup processable with latency
  ON_CALL (*processable_, get_single_playback_latency ())
    .WillByDefault (Return (units::samples (128)));

  auto collection = create_simple_test_collection ();
  auto range = create_test_range (0, 256);

  // Expect processing with latency compensation
  SineWaveGenerator generator{
    *audio_port_, 0.1f, 440.0f, 48000.0f, units::samples (128)
  };
  ON_CALL (*processable_, process_block (_, _, _, _))
    .WillByDefault (
      [&generator] (
        const auto &, auto time_nfo, const auto &transport, const auto &) {
        generator.process_block (time_nfo, transport);
      });
  EXPECT_CALL (*processable_, process_block (_, _, _, _)).Times (2);

  auto future = GraphRenderer::render_async (
    options_, std::move (collection),
    [] (std::function<void ()> func) { func (); },
    graph_test::take_no_reference (registry_), range, *tempo_map_);

  auto result = future.result ();
  future.waitForFinished ();

  // With latency compensation, max latency (128) should be added to range
  // So expected samples should be 256 + 128 = 384
  EXPECT_EQ (result.getNumChannels (), 2);
  ASSERT_EQ (result.getNumSamples (), 384);

  // With latency compensation, first 128 samples should be silent
  // (latency preroll), then sine wave should start from sample 128
  verify_samples_are_zero (result, 0, 128);

  // Verify sine wave starts after latency compensation (from sample 128
  // onwards) The sine wave should start at the correct phase, accounting for
  // latency offset
  verify_sine_wave_samples (result, 48000.0f, 440.0f, 0.1f, 128, 256);
}

TEST_F (GraphRendererTest, RenderWithMixedLatency)
{
  constexpr auto latency = units::samples (64);
  auto [collection, no_latency_generator, latency_generator] =
    create_mixed_latency_test_collection (latency);
  auto range = create_test_range (0, 256);

  // Expect processing for both nodes
  EXPECT_CALL (*mixed_latency_processables_[0], process_block (_, _, _, _))
    .Times (1);
  EXPECT_CALL (*mixed_latency_processables_[1], process_block (_, _, _, _))
    .Times (2);

  auto future = GraphRenderer::render_async (
    options_, std::move (collection),
    [] (std::function<void ()> func) { func (); },
    graph_test::take_no_reference (registry_), range, *tempo_map_);

  auto result = future.result ();
  future.waitForFinished ();

  // With mixed latency, max latency (64) should be added to range
  // So expected samples should be 256 + 64 = 320
  EXPECT_EQ (result.getNumChannels (), 2);
  EXPECT_EQ (result.getNumSamples (), 320);

  // With mixed latency, max latency (64) should be compensated for
  // First 64 samples should be silent (latency preroll)
  verify_samples_are_zero (result, 0, latency.in<int> (units::samples));

  // After latency compensation, both signals should be present
  // The no-latency signal should start at sample 64 with 660Hz frequency
  // The latency signal should also start at sample 64 with 440Hz frequency
  // Combined amplitude should be 0.1f (0.05f + 0.05f)
  for (int ch = 0; ch < result.getNumChannels (); ++ch)
    {
      const auto channel_multiplier = static_cast<float> (ch + 1);

      const auto latency_int = latency.in<int> (units::samples);
      for (int i = latency_int; i < result.getNumSamples (); ++i)
        {
          // Expected combined signal: both sine waves at half amplitude each
          const auto sample_440 =
            0.05f * channel_multiplier
            * std::sin (
              2.0f * std::numbers::pi_v<float>
              * 440.0f * static_cast<float> (i - latency_int) / 48000.0f);
          const auto sample_660 =
            0.05f * channel_multiplier
            * std::sin (
              2.0f * std::numbers::pi_v<float>
              * 660.0f * static_cast<float> (i - latency_int) / 48000.0f);
          const auto expected_sample = sample_440 + sample_660;

          const auto actual_sample = result.getSample (ch, i);

          EXPECT_NEAR (actual_sample, expected_sample, 1e-5f)
            << "Channel " << ch << ", Sample " << i
            << ": expected combined signal " << expected_sample << ", got "
            << actual_sample;
        }
    }
}

TEST_F (GraphRendererTest, RenderDifferentBlockLengths)
{
  auto block_options = options_;
  block_options.block_length_ = units::samples (128);

  auto collection = create_simple_test_collection ();
  auto range = create_test_range (0, 256); // 2 blocks of 128

  EXPECT_CALL (*processable_, process_block (_, _, _, _)).Times (2);

  auto future = GraphRenderer::render_async (
    block_options, std::move (collection),
    [] (std::function<void ()> func) { func (); },
    graph_test::take_no_reference (registry_), range, *tempo_map_);

  auto result = future.result ();
  future.waitForFinished ();

  EXPECT_EQ (result.getNumChannels (), 2);
  EXPECT_EQ (result.getNumSamples (), 256);

  // Verify the sine wave samples are correct with different block lengths
  verify_sine_wave_samples (result);
}

TEST_F (GraphRendererTest, ResourceManagement)
{
  auto collection = create_simple_test_collection ();
  auto range = create_test_range (0, 256);

  // Expect resource management calls
  EXPECT_CALL (
    *processable_,
    prepare_for_processing_impl (
      units::sample_rate (48000), units::samples (256u)))
    .Times (1);
  EXPECT_CALL (*processable_, release_resources ()).Times (1);

  auto future = GraphRenderer::render_async (
    options_, std::move (collection),
    [] (std::function<void ()> func) { func (); },
    graph_test::take_no_reference (registry_), range, *tempo_map_);

  auto result = future.result ();
  future.waitForFinished ();

  EXPECT_EQ (result.getNumChannels (), 2);
  EXPECT_EQ (result.getNumSamples (), 256);

  // Verify the sine wave samples are correct
  verify_sine_wave_samples (result);
}

TEST_F (GraphRendererTest, AudioPortCollection)
{
  auto collection = create_simple_test_collection ();
  auto range = create_test_range (0, 256);

  EXPECT_CALL (*processable_, process_block (_, _, _, _)).Times (1);

  auto future = GraphRenderer::render_async (
    options_, std::move (collection),
    [] (std::function<void ()> func) { func (); },
    graph_test::take_no_reference (registry_), range, *tempo_map_);

  auto result = future.result ();
  future.waitForFinished ();

  EXPECT_EQ (result.getNumChannels (), 2);
  EXPECT_EQ (result.getNumSamples (), 256);

  // Verify the actual sine wave samples using the helper method
  verify_sine_wave_samples (result);
}

TEST_F (GraphRendererTest, LargeRangeRendering)
{
  auto collection = create_simple_test_collection ();
  auto range = create_test_range (0, 48000); // 1 second at 48kHz

  // Should process in multiple blocks
  EXPECT_CALL (*processable_, process_block (_, _, _, _))
    .Times (static_cast<int> (std::ceil (48000.0 / 256.0))); // 188 blocks

  auto future = GraphRenderer::render_async (
    options_, std::move (collection),
    [] (std::function<void ()> func) { func (); },
    graph_test::take_no_reference (registry_), range, *tempo_map_);

  auto result = future.result ();
  future.waitForFinished ();

  EXPECT_EQ (result.getNumChannels (), 2);
  EXPECT_EQ (result.getNumSamples (), 48000);

  // Verify a few samples from the beginning to ensure correctness
  verify_sine_wave_samples (result, 48000.0f, 440.0f, 0.1f, 0, 16);
}

TEST_F (GraphRendererTest, RenderWithCancellation)
{
  auto collection = create_simple_test_collection ();
  auto range = create_test_range (0, 512); // Multiple blocks

  auto future = GraphRenderer::render_async (
    options_, std::move (collection),
    [] (std::function<void ()> func) { func (); },
    graph_test::take_no_reference (registry_), range, *tempo_map_);

  // Cancel immediately
  future.cancel ();
  future.waitForFinished ();

  // Should be canceled
  EXPECT_TRUE (future.isCanceled ());
  EXPECT_FALSE (future.isValid ());
}

TEST_F (GraphRendererTest, RenderWithProgressReporting)
{
  auto collection = create_simple_test_collection ();
  auto range = create_test_range (0, 512); // Multiple blocks

  EXPECT_CALL (*processable_, process_block (_, _, _, _)).Times (2);

  auto future = GraphRenderer::render_async (
    options_, std::move (collection),
    [] (std::function<void ()> func) { func (); },
    graph_test::take_no_reference (registry_), range, *tempo_map_);

  // No progress yet
  EXPECT_EQ (future.progressValue (), 0);

  // Wait for completion
  auto result = future.result ();
  future.waitForFinished ();

  EXPECT_EQ (result.getNumChannels (), 2);
  EXPECT_EQ (result.getNumSamples (), 512);
  EXPECT_EQ (future.progressValue (), 512);

  // Verify the sine wave samples are correct
  verify_sine_wave_samples (result);
}

// A render takes a reference on each registered processable of its graph
// on the main thread, and releases it when the render ended
TEST_F (GraphRendererTest, RenderHoldsRegisteredProcessablesWhileItRenders)
{
  auto reference =
    utils::create_object<graph_test::RegisteredProcessable> (registry_);
  const auto       uuid = reference.get_object_base ()->raw_uuid ();
  std::atomic<int> ref_count_while_rendering{ 0 };
  graph_test::get_registered_processable (reference).on_process_ = [&] {
    ref_count_while_rendering.store (registry_.ref_count (uuid));
  };

  graph::Graph graph;
  graph.add_node (
    std::make_unique<graph::GraphNode> (
      1, graph_test::get_registered_processable (reference)));

  // The scheduler of the render asks the main thread with blocking
  // requests, as the scheduler of an export does
  QThread * thread_of_requests = nullptr;
  auto      run_on_main_thread = [&] (std::function<void ()> func) {
    QMetaObject::invokeMethod (
      QCoreApplication::instance (),
      [function = std::move (func), &thread_of_requests] {
        thread_of_requests = QThread::currentThread ();
        function ();
      },
      Qt::BlockingQueuedConnection);
  };

  QFutureWatcher<juce::AudioSampleBuffer> watcher;
  QEventLoop                              event_loop;
  QObject::connect (
    &watcher, &QFutureWatcherBase::finished, &event_loop, &QEventLoop::quit);
  QObject::connect (
    &watcher, &QFutureWatcherBase::canceled, &event_loop, &QEventLoop::quit);
  watcher.setFuture (
    GraphRenderer::render_async (
      options_, std::move (graph).finalize (), run_on_main_thread,
      dsp::acquire_processable_reference, create_test_range (0, 256),
      *tempo_map_));
  event_loop.exec ();

  EXPECT_TRUE (watcher.isFinished ());
  EXPECT_FALSE (watcher.isCanceled ());
  EXPECT_EQ (thread_of_requests, QCoreApplication::instance ()->thread ());

  // The test and the generation of the render hold the processable
  EXPECT_EQ (ref_count_while_rendering.load (), 2);
  EXPECT_EQ (registry_.ref_count (uuid), 1);
}
} // namespace zrythm::dsp
