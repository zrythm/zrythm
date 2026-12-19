// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <ranges>
#include <utility>
#include <vector>

#include "dsp/midi_event.h"
#include "plugins/plugin_catalog.h"
#include "plugins/plugin_configuration.h"
#include "plugins/plugin_descriptor.h"
#include "plugins/vst3_plugin.h"
#include "plugins/vst3_plugin_format.h"
#include "utils/audio.h"
#include "utils/icloneable.h"
#include "utils/object_registry.h"
#include "utils/views.h"

#include <QSignalSpy>
#include <QTest>

#include "helpers/graph_wiring.h"
#include "helpers/mock_plugin_host_window.h"
#include "helpers/scoped_juce_qapplication.h"
#include "helpers/test_plugin_finder.h"

#include "unit/dsp/graph_helpers.h"
#include <base/source/fstreamer.h>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <pluginterfaces/vst/ivstprocesscontext.h>
#include <public.sdk/source/vst/hosting/module.h>
#include <public.sdk/source/vst/hosting/plugprovider.h>
#include <public.sdk/source/vst/utility/memoryibstream.h>
#include <public.sdk/source/vst/vstpresetfile.h>

namespace zrythm::plugins
{

namespace
{
/**
 * @brief Reads the plugin's controller state chunk and parses it as JSON
 * (empty object if unavailable).
 */
nlohmann::json
read_controller_state_json (Vst3Plugin &plugin)
{
  const auto state = plugin.save_state ();
  if (state.empty ())
    return {};
  auto raw = QByteArray::fromBase64 (QByteArray::fromStdString (state));
  Steinberg::ResizableMemoryIBStream stream;
  stream.write (
    raw.data (), static_cast<Steinberg::int32> (raw.size ()), nullptr);
  stream.rewind ();
  Steinberg::Vst::PresetFile preset (&stream);
  if (!preset.readChunkList () || !preset.seekToControllerState ())
    return {};
  Steinberg::IBStreamer streamer (&stream, kLittleEndian);
  Steinberg::int32      length = 0;
  if (!streamer.readInt32 (length) || length <= 0)
    return {};
  std::string json_text (static_cast<size_t> (length), '\0');
  if (streamer.readRaw (json_text.data (), length) != length)
    return {};
  return nlohmann::json::parse (json_text, nullptr, false);
}
} // namespace

class Vst3PluginTest
    : public ::testing::Test,
      public test_helpers::ScopedJuceQApplication
{
protected:
  void SetUp () override
  {
    registry_ = std::make_unique<utils::ObjectRegistry> ();
    mock_transport_ =
      std::make_unique<::testing::NiceMock<dsp::graph_test::MockTransport>> ();
    // Plugins query the transport every process block: NiceMock keeps the
    // logs clean, and these give the queries paused defaults
    ON_CALL (*mock_transport_, play_state ())
      .WillByDefault (::testing::Return (dsp::ITransport::PlayState::Paused));
    ON_CALL (*mock_transport_, recording_enabled ())
      .WillByDefault (::testing::Return (false));
    ON_CALL (*mock_transport_, recording_preroll_frames_remaining ())
      .WillByDefault (::testing::Return (units::samples (0)));
    ON_CALL (*mock_transport_, loop_enabled ())
      .WillByDefault (::testing::Return (false));
    ON_CALL (*mock_transport_, loop_range_positions ())
      .WillByDefault (
        ::testing::Return (
          std::make_pair (units::samples (0), units::samples (0))));
    tempo_map_ = std::make_unique<dsp::TempoMap> (units::sample_rate (48000));
    dispatcher_context_ = std::make_unique<QObject> ();
    main_dispatcher_ = std::make_unique<utils::MainThreadClosureDispatcher> (
      *dispatcher_context_, std::chrono::milliseconds{ 10 });
    plugin_catalog_ = std::make_unique<discovery::PluginCatalog> ();
  }

  void TearDown () override
  {
    if (plugin_ != nullptr)
      {
        plugin_->release_resources ();
      }
    plugin_.reset ();
    main_dispatcher_.reset ();
    dispatcher_context_.reset ();
    registry_.reset ();
  }

  void load_test_plugin (const juce::String &name)
  {
    auto descriptor = test_helpers::find_test_vst3_plugin_by_name (name);
    ASSERT_NE (descriptor, nullptr)
      << "Test VST3 plugin '" << name << "' not found";

    auto config = std::make_unique<PluginConfiguration> ();
    plugin_catalog_->add_descriptor (utils::clone_unique (*descriptor));
    config->descr_ = std::move (descriptor);
    ASSERT_NE (config->descr_, nullptr);

    window_state_ = std::make_shared<test_helpers::MockPluginHostWindowState> ();
    plugin_ = std::make_unique<Vst3Plugin> (
      *registry_,
      test_helpers::make_mock_plugin_host_window_factory (window_state_));
    plugin_->set_main_thread_services (*main_dispatcher_, {});
    plugin_->set_configuration (*config);
    ASSERT_FALSE (plugin_->get_all_output_ports ().empty ())
      << "Plugin failed to load";

    plugin_->prepare_for_processing (
      units::sample_rate (48000), units::samples (256));
    rebuild_graph ();
  }

  /**
   * @brief Rebuilds the graph of the plugin, like a graph recalculation
   * does after preparing the nodes.
   */
  void rebuild_graph ()
  {
    graph_ = test_helpers::make_processor_graph (*plugin_);
  }

  dsp::AudioPort * find_audio_port (bool input)
  {
    const auto &port_refs =
      input ? plugin_->get_all_input_ports () : plugin_->get_all_output_ports ();
    for (const auto &port_ref : port_refs)
      {
        if (auto * port = port_ref.get_object_as<dsp::AudioPort> ())
          return port;
      }
    return nullptr;
  }

  /** Runs paused-processing requests synchronously, counting them. */
  void install_direct_paused_processing ()
  {
    PluginHostMainThreadCallbacks callbacks{};
    callbacks
      .with_paused_processing_ = [this] (const std::function<void ()> &fn) {
      ++paused_processing_calls_;
      fn ();
    };
    plugin_->set_main_thread_services (*main_dispatcher_, callbacks);
  }

  dsp::ProcessorParameter * find_param_by_label (std::string_view label)
  {
    for (const auto &param_ref : plugin_->get_parameters ())
      {
        auto * p = param_ref.get_object_as<dsp::ProcessorParameter> ();
        if (p->label () == label)
          return p;
      }
    return nullptr;
  }
  std::vector<dsp::AudioPort *> all_audio_ports (bool input)
  {
    auto port_refs =
      input ? plugin_->get_all_input_ports () : plugin_->get_all_output_ports ();
    return port_refs | std::views::transform (&dsp::PortUuidReference::get)
           | utils::views::qobject_cast_and_filter<dsp::AudioPort>
           | std::ranges::to<std::vector> ();
  }

  std::vector<dsp::AudioPort *> attached_audio_ports (bool input)
  {
    auto port_refs =
      input ? plugin_->get_attached_input_ports ()
            : plugin_->get_attached_output_ports ();
    return port_refs | std::views::transform (&dsp::PortUuidReference::get)
           | utils::views::qobject_cast_and_filter<dsp::AudioPort>
           | std::ranges::to<std::vector> ();
  }
  void process_blocks (int num_blocks)
  {
    const dsp::graph::ProcessBlockInfo time_nfo{
      .transport_position_ = units::samples (0),
      .buffer_offset_ = units::samples (0),
      .nframes_ = units::samples (256),
    };
    for (int i = 0; i < num_blocks; ++i)
      plugin_->process_block (
        test_helpers::wiring_of (graph_, *plugin_), time_nfo, *mock_transport_,
        *tempo_map_);
  }

  std::unique_ptr<utils::ObjectRegistry> registry_;
  std::unique_ptr<::testing::NiceMock<dsp::graph_test::MockTransport>>
                                                           mock_transport_;
  std::unique_ptr<dsp::TempoMap>                           tempo_map_;
  std::unique_ptr<QObject>                                 dispatcher_context_;
  std::unique_ptr<utils::MainThreadClosureDispatcher>      main_dispatcher_;
  std::unique_ptr<discovery::PluginCatalog>                plugin_catalog_;
  std::unique_ptr<Vst3Plugin>                              plugin_;
  std::shared_ptr<test_helpers::MockPluginHostWindowState> window_state_;
  dsp::graph::FinalizedGraph                               graph_;
  int paused_processing_calls_ = 0;
};

TEST_F (Vst3PluginTest, HasNativeUiFalseForViewlessPlugin)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));
  EXPECT_FALSE (plugin_->hasNativeUi ());
}

TEST_F (Vst3PluginTest, ViewlessPluginStaysUiVisibleForGenericUi)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));
  ASSERT_FALSE (plugin_->hasNativeUi ());

  plugin_->setUiVisible (true);

  // The generic UI keys on uiVisible && !hasPresentableNativeUi, so a
  // plugin without a native editor stays UI-visible when shown, and no
  // native window is created
  EXPECT_TRUE (plugin_->uiVisible ());
  EXPECT_FALSE (window_state_->visible);
}

TEST_F (Vst3PluginTest, HasNativeUiTrueForPluginWithView)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test GUI"));
  EXPECT_TRUE (plugin_->hasNativeUi ());
}

TEST_F (Vst3PluginTest, EditorShowHide)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test GUI"));

  plugin_->setUiVisible (true);
  EXPECT_TRUE (window_state_->visible);
  // The fixture view starts at 320x240 and requests 640x480 via
  // IPlugFrame::resizeView when attached
  EXPECT_EQ (window_state_->width, 640);
  EXPECT_EQ (window_state_->height, 480);
  // The fixture view reports it cannot be resized
  EXPECT_FALSE (window_state_->resizable);
  // Showing runs the native-embedding handshake
  EXPECT_EQ (window_state_->complete_native_embedding_calls, 1);

  // Hiding keeps the native GUI alive: the host window is only unmapped
  plugin_->setUiVisible (false);
  EXPECT_FALSE (window_state_->visible);
  EXPECT_FALSE (window_state_->destroyed);

  // Re-showing reuses the same view and host window
  plugin_->setUiVisible (true);
  EXPECT_TRUE (window_state_->visible);
  EXPECT_FALSE (window_state_->destroyed);
}

TEST_F (Vst3PluginTest, ScaleFactorFedAndSizesConverted)
{
#ifdef Q_OS_MACOS
  // Cocoa has no host-side logical/physical size conversion (sizes are
  // passed through), so the 640x480 expectations below do not apply
  GTEST_SKIP ();
#endif
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test GUI"));
  // Set the scale before the factory creates the window (windows are
  // created inside setUiVisible)
  window_state_->content_scale_factor = 2.f;

  plugin_->setUiVisible (true);
  ASSERT_TRUE (window_state_->visible);
  // attached() resize: 1280x960 physical at scale 2 -> 640x480 logical
  EXPECT_EQ (window_state_->width, 640);
  EXPECT_EQ (window_state_->height, 480);
}

TEST_F (Vst3PluginTest, ScaleChangeIsReFedToPlugin)
{
#ifdef Q_OS_MACOS
  // Cocoa has no host-side logical/physical size conversion (sizes are
  // passed through), so the 640x480 expectations below do not apply
  GTEST_SKIP ();
#endif
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test GUI"));
  plugin_->setUiVisible (true);
  ASSERT_TRUE (window_state_->visible);
  ASSERT_EQ (window_state_->width, 640);

  const auto calls_before = window_state_->set_size_calls;
  window_state_->window->set_content_scale_factor_for_test (2.f);
  // setContentScaleFactor -> fixture resizeView(1280x960) -> same
  // logical 640x480 re-applied
  EXPECT_GT (window_state_->set_size_calls, calls_before);
  EXPECT_EQ (window_state_->width, 640);
  EXPECT_EQ (window_state_->height, 480);
}

TEST_F (Vst3PluginTest, AbSwitchRestoresPluginState)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  auto * gain_param = find_param_by_label ("Level");
  ASSERT_NE (gain_param, nullptr);

  constexpr float kValueA = 0.25f;
  constexpr float kValueB = 0.75f;

  EXPECT_FALSE (plugin_->abActive ());

  // Save state A with the initial value
  gain_param->setBaseValue (kValueA);
  process_blocks (5);
  plugin_->switchAbState (); // -> B active (initialized as copy of A)
  EXPECT_TRUE (plugin_->abActive ());

  // Change the value while in slot B, then switch back to A
  gain_param->setBaseValue (kValueB);
  process_blocks (5);
  plugin_->switchAbState (); // saves B, restores A
  EXPECT_FALSE (plugin_->abActive ());
  EXPECT_NEAR (gain_param->baseValue (), kValueA, 0.01f);

  // Switching to B restores the B value
  plugin_->switchAbState ();
  EXPECT_TRUE (plugin_->abActive ());
  EXPECT_NEAR (gain_param->baseValue (), kValueB, 0.01f);
}

// MIDI-CC-mapped params (IMidiMapping) must not be exposed as Zrythm
// parameters; other params must still appear
TEST_F (Vst3PluginTest, MidiCcMappedParamsAreNotExposed)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test MIDI CC"));

  EXPECT_NE (find_param_by_label ("Level"), nullptr);
  EXPECT_EQ (find_param_by_label ("CC Level"), nullptr)
    << "CC-mapped param should be filtered out";
}

// A MIDI CC message must reach the plugin as a parameter change (via the
// IMidiMapping table) and affect processing
TEST_F (Vst3PluginTest, MidiCcReachesPluginAsParamChange)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test MIDI CC"));

  dsp::MidiPort * midi_in = nullptr;
  for (const auto &port_ref : plugin_->get_all_input_ports ())
    {
      midi_in = port_ref.get_object_as<dsp::MidiPort> ();
      if (midi_in != nullptr)
        break;
    }
  ASSERT_NE (midi_in, nullptr);

  auto * audio_in = find_audio_port (true);
  ASSERT_NE (audio_in, nullptr);
  ASSERT_GE (audio_in->buffers ()->getNumChannels (), 2);
  for (const auto ch : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, 256))
        {
          audio_in->buffers ()->setSample (ch, i, 1.f);
        }
    }

  // CC 20 (the fixture's mapped controller) at half value; with Level at its
  // default of 1.0, the output should be scaled by 64/127
  const auto cc =
    dsp::midi_event::make_control_change (0, 20, 64, units::samples (0u));
  midi_in->buffer_.push_back (cc.time_, cc.data ());

  const dsp::graph::ProcessBlockInfo time_nfo{
    .transport_position_ = units::samples (0),
    .buffer_offset_ = units::samples (0),
    .nframes_ = units::samples (256),
  };
  plugin_->process_block (
    test_helpers::wiring_of (graph_, *plugin_), time_nfo, *mock_transport_,
    *tempo_map_);

  auto * audio_out = find_audio_port (false);
  ASSERT_NE (audio_out, nullptr);
  EXPECT_NEAR (audio_out->buffers ()->getSample (0, 255), 64.f / 127.f, 0.01f);
}

// A note-on sent to the plugin's MIDI input must produce audio on the
// plugin's audio outputs
TEST_F (Vst3PluginTest, NoteOnProducesAudio)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Synth"));

  dsp::MidiPort * midi_in = nullptr;
  for (const auto &port_ref : plugin_->get_all_input_ports ())
    {
      midi_in = port_ref.get_object_as<dsp::MidiPort> ();
      if (midi_in != nullptr)
        break;
    }
  ASSERT_NE (midi_in, nullptr);

  const auto note_on =
    dsp::midi_event::make_note_on (0, 60, 100, units::samples (0u));
  midi_in->buffer_.push_back (note_on.time_, note_on.data ());

  const dsp::graph::ProcessBlockInfo time_nfo{
    .transport_position_ = units::samples (0),
    .buffer_offset_ = units::samples (0),
    .nframes_ = units::samples (256),
  };
  for (int i = 0; i < 5; ++i)
    plugin_->process_block (
      test_helpers::wiring_of (graph_, *plugin_), time_nfo, *mock_transport_,
      *tempo_map_);

  auto * audio_out = find_audio_port (false);
  ASSERT_NE (audio_out, nullptr);
  EXPECT_TRUE (utils::audio::buffer_has_audio (*audio_out->buffers (), 0, 256))
    << "Plugin produced silent output for note-on";
}

// A note-off's velocity must reach the plugin verbatim (not replaced with a
// fixed default): the fixture outputs the received velocity as a DC offset
TEST_F (Vst3PluginTest, NoteOffVelocityReachesPlugin)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Synth"));

  dsp::MidiPort * midi_in = nullptr;
  for (const auto &port_ref : plugin_->get_all_input_ports ())
    {
      midi_in = port_ref.get_object_as<dsp::MidiPort> ();
      if (midi_in != nullptr)
        break;
    }
  ASSERT_NE (midi_in, nullptr);

  const auto note_off =
    dsp::midi_event::make_note_off (0, 60, 100, units::samples (0u));
  midi_in->buffer_.push_back (note_off.time_, note_off.data ());

  const dsp::graph::ProcessBlockInfo time_nfo{
    .transport_position_ = units::samples (0),
    .buffer_offset_ = units::samples (0),
    .nframes_ = units::samples (256),
  };
  plugin_->process_block (
    test_helpers::wiring_of (graph_, *plugin_), time_nfo, *mock_transport_,
    *tempo_map_);

  auto * audio_out = find_audio_port (false);
  ASSERT_NE (audio_out, nullptr);
  EXPECT_NEAR (audio_out->buffers ()->getSample (0, 255), 100.f / 127.f, 0.01f);
}

// The process context must carry the host transport (play state, tempo,
// musical position, time signature, loop range) so tempo-synced plugins can
// follow it. The fixture reports the last received ProcessContext in its
// state chunk.
TEST_F (Vst3PluginTest, TransportContextCarriesHostTransport)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Synth"));

  ON_CALL (*mock_transport_, play_state ())
    .WillByDefault (::testing::Return (dsp::ITransport::PlayState::Rolling));
  ON_CALL (*mock_transport_, recording_enabled ())
    .WillByDefault (::testing::Return (false));
  ON_CALL (*mock_transport_, loop_enabled ())
    .WillByDefault (::testing::Return (true));
  ON_CALL (*mock_transport_, loop_range_positions ())
    .WillByDefault (
      ::testing::Return (
        std::make_pair (units::samples (96000), units::samples (192000))));

  // 240000 samples at 48kHz = 5s = 10 quarter notes at the default 120 BPM
  const dsp::graph::ProcessBlockInfo time_nfo{
    .transport_position_ = units::samples (240000),
    .buffer_offset_ = units::samples (0),
    .nframes_ = units::samples (256),
  };
  plugin_->process_block (
    test_helpers::wiring_of (graph_, *plugin_), time_nfo, *mock_transport_,
    *tempo_map_);

  const auto state = read_controller_state_json (*plugin_);
  ASSERT_TRUE (state.contains ("transport"));
  const auto &transport = state["transport"];
  ASSERT_TRUE (transport["present"].get<bool> ());

  using VstContext = Steinberg::Vst::ProcessContext;
  const auto flags = transport["state"].get<uint32_t> ();
  EXPECT_TRUE (flags & VstContext::kPlaying);
  EXPECT_TRUE (flags & VstContext::kCycleActive);
  EXPECT_TRUE (flags & VstContext::kProjectTimeMusicValid);
  EXPECT_TRUE (flags & VstContext::kTempoValid);
  EXPECT_TRUE (flags & VstContext::kBarPositionValid);
  EXPECT_TRUE (flags & VstContext::kCycleValid);
  EXPECT_TRUE (flags & VstContext::kTimeSigValid);

  // Default tempo map: 120 BPM, 4/4 - 5s is quarter 10, inside bar 3
  // (0-based bar 2) which starts at quarter 8
  EXPECT_DOUBLE_EQ (transport["tempo"].get<double> (), 120.0);
  EXPECT_DOUBLE_EQ (transport["projectTimeMusic"].get<double> (), 10.0);
  EXPECT_DOUBLE_EQ (transport["barPositionMusic"].get<double> (), 8.0);
  EXPECT_EQ (transport["timeSigNumerator"].get<int> (), 4);
  EXPECT_EQ (transport["timeSigDenominator"].get<int> (), 4);

  // Loop at 96000..192000 samples = quarters 4..8
  EXPECT_DOUBLE_EQ (transport["cycleStartMusic"].get<double> (), 4.0);
  EXPECT_DOUBLE_EQ (transport["cycleEndMusic"].get<double> (), 8.0);

  // The recording state must also reach the plugin (VST3 has no preroll
  // concept; that flag is covered in the CLAP transport test)
  ON_CALL (*mock_transport_, recording_enabled ())
    .WillByDefault (::testing::Return (true));
  plugin_->process_block (
    test_helpers::wiring_of (graph_, *plugin_), time_nfo, *mock_transport_,
    *tempo_map_);
  const auto recording_state = read_controller_state_json (*plugin_);
  const auto recording_flags =
    recording_state["transport"]["state"].get<uint32_t> ();
  EXPECT_TRUE (recording_flags & VstContext::kRecording);
}

// Note events emitted on the plugin's event output bus must be forwarded
// to the host's MIDI output port with their velocity preserved (the
// fixture echoes incoming notes)
TEST_F (Vst3PluginTest, NoteOutputIsForwardedToMidiOut)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Synth"));

  dsp::MidiPort * midi_in = nullptr;
  for (const auto &port_ref : plugin_->get_all_input_ports ())
    {
      midi_in = port_ref.get_object_as<dsp::MidiPort> ();
      if (midi_in != nullptr)
        break;
    }
  dsp::MidiPort * midi_out = nullptr;
  for (const auto &port_ref : plugin_->get_all_output_ports ())
    {
      midi_out = port_ref.get_object_as<dsp::MidiPort> ();
      if (midi_out != nullptr)
        break;
    }
  ASSERT_NE (midi_in, nullptr);
  ASSERT_NE (midi_out, nullptr);

  const auto note_on =
    dsp::midi_event::make_note_on (0, 60, 100, units::samples (0u));
  const auto note_off =
    dsp::midi_event::make_note_off (0, 60, 33, units::samples (0u));
  midi_in->buffer_.push_back (note_on.time_, note_on.data ());
  midi_in->buffer_.push_back (note_off.time_, note_off.data ());

  const dsp::graph::ProcessBlockInfo time_nfo{
    .transport_position_ = units::samples (0),
    .buffer_offset_ = units::samples (0),
    .nframes_ = units::samples (256),
  };
  plugin_->process_block (
    test_helpers::wiring_of (graph_, *plugin_), time_nfo, *mock_transport_,
    *tempo_map_);

  // Velocities round-trip verbatim (nearest-int through the VST3 0..1
  // float domain)
  const std::array<int, 3> expected_note_on{ 0x90, 60, 100 };
  const std::array<int, 3> expected_note_off{ 0x80, 60, 33 };

  std::vector<std::array<int, 3>> received;
  for (const auto &ev : midi_out->buffer_)
    {
      const auto data = ev.data ();
      if (data.size () >= 3)
        received.push_back ({ data[0], data[1], data[2] });
    }
  EXPECT_THAT (
    received,
    ::testing::UnorderedElementsAre (expected_note_on, expected_note_off));
}

// With the default gain of 1.0, input audio must pass through unchanged
TEST_F (Vst3PluginTest, GainAppliedToAudio)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  auto * audio_in = find_audio_port (true);
  ASSERT_NE (audio_in, nullptr);
  ASSERT_GE (audio_in->buffers ()->getNumChannels (), 2);
  for (const auto ch : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, 256))
        {
          audio_in->buffers ()->setSample (ch, i, 0.5f);
        }
    }

  const dsp::graph::ProcessBlockInfo time_nfo{
    .transport_position_ = units::samples (0),
    .buffer_offset_ = units::samples (0),
    .nframes_ = units::samples (256),
  };
  plugin_->process_block (
    test_helpers::wiring_of (graph_, *plugin_), time_nfo, *mock_transport_,
    *tempo_map_);

  auto * audio_out = find_audio_port (false);
  ASSERT_NE (audio_out, nullptr);
  for (const auto ch : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, 256))
        {
          EXPECT_FLOAT_EQ (audio_out->buffers ()->getSample (ch, i), 0.5f)
            << "ch " << ch << " sample " << i;
        }
    }
}

// A second prepare cycle must not crash or leak, and processing must still
// produce output (release + re-prepare)
TEST_F (Vst3PluginTest, ReprepareForProcessing)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));
  plugin_->release_resources ();
  plugin_->prepare_for_processing (
    units::sample_rate (44100), units::samples (512));
  rebuild_graph ();

  auto * audio_in = find_audio_port (true);
  ASSERT_NE (audio_in, nullptr);
  ASSERT_GE (audio_in->buffers ()->getNumChannels (), 2);
  for (const auto ch : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, 512))
        {
          audio_in->buffers ()->setSample (ch, i, 0.5f);
        }
    }

  const dsp::graph::ProcessBlockInfo time_nfo{
    .transport_position_ = units::samples (0),
    .buffer_offset_ = units::samples (0),
    .nframes_ = units::samples (512),
  };
  plugin_->process_block (
    test_helpers::wiring_of (graph_, *plugin_), time_nfo, *mock_transport_,
    *tempo_map_);

  auto * audio_out = find_audio_port (false);
  ASSERT_NE (audio_out, nullptr);
  EXPECT_FLOAT_EQ (audio_out->buffers ()->getSample (0, 511), 0.5f);
  EXPECT_FLOAT_EQ (audio_out->buffers ()->getSample (1, 511), 0.5f);
}

TEST_F (Vst3PluginTest, LatencyIsReported)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));
  // Test Gain has no latency, but the getter must be wired up
  EXPECT_EQ (plugin_->get_single_playback_latency ().in (units::samples), 0u);
}

TEST_F (Vst3PluginTest, ParametersAreExposed)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  auto * level_param = find_param_by_label ("Level");
  ASSERT_NE (level_param, nullptr);
  EXPECT_TRUE (level_param->automatable ());
  // Test Gain defaults to unity gain
  EXPECT_FLOAT_EQ (level_param->baseValue (), 1.f);
}

TEST_F (Vst3PluginTest, ParameterChangeAffectsAudio)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  auto * level_param = find_param_by_label ("Level");
  ASSERT_NE (level_param, nullptr);
  level_param->setBaseValue (0.5f);

  auto * audio_in = find_audio_port (true);
  ASSERT_NE (audio_in, nullptr);
  for (const auto ch : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, 256))
        {
          audio_in->buffers ()->setSample (ch, i, 1.f);
        }
    }

  const dsp::graph::ProcessBlockInfo time_nfo{
    .transport_position_ = units::samples (0),
    .buffer_offset_ = units::samples (0),
    .nframes_ = units::samples (256),
  };
  plugin_->process_block (
    test_helpers::wiring_of (graph_, *plugin_), time_nfo, *mock_transport_,
    *tempo_map_);

  auto * audio_out = find_audio_port (false);
  ASSERT_NE (audio_out, nullptr);
  for (const auto ch : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, 256))
        {
          EXPECT_NEAR (audio_out->buffers ()->getSample (ch, i), 0.5f, 0.001f)
            << "ch " << ch << " sample " << i;
        }
    }
}

TEST_F (Vst3PluginTest, StateSaveLoadRoundtrip)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  auto * level_param = find_param_by_label ("Level");
  ASSERT_NE (level_param, nullptr);
  level_param->setBaseValue (0.25f);

  const dsp::graph::ProcessBlockInfo time_nfo{
    .transport_position_ = units::samples (0),
    .buffer_offset_ = units::samples (0),
    .nframes_ = units::samples (256),
  };
  plugin_->process_block (
    test_helpers::wiring_of (graph_, *plugin_), time_nfo, *mock_transport_,
    *tempo_map_);

  const auto saved_state = plugin_->save_state ();
  ASSERT_FALSE (saved_state.empty ());

  // Load the state into a fresh instance
  auto       registry2 = std::make_unique<utils::ObjectRegistry> ();
  const auto descriptor =
    test_helpers::find_test_vst3_plugin_by_name ("Test Gain");
  ASSERT_NE (descriptor, nullptr);
  auto config2 = std::make_unique<PluginConfiguration> ();
  config2->descr_ = utils::clone_unique (*descriptor);
  auto plugin2 = std::make_unique<Vst3Plugin> (
    *registry2,
    test_helpers::make_mock_plugin_host_window_factory (window_state_));
  plugin2->load_state (saved_state);
  plugin2->set_configuration (*config2);
  ASSERT_FALSE (plugin2->get_all_output_ports ().empty ());

  // The loaded state must be reflected in the parameter
  dsp::ProcessorParameter * level_param2 = nullptr;
  for (const auto &param_ref : plugin2->get_parameters ())
    {
      auto * p = param_ref.get_object_as<dsp::ProcessorParameter> ();
      if (p->label () == "Level")
        {
          level_param2 = p;
          break;
        }
    }
  ASSERT_NE (level_param2, nullptr);
  EXPECT_NEAR (level_param2->baseValue (), 0.25f, 0.001f);

  plugin2->release_resources ();
}

TEST_F (Vst3PluginTest, SavedStateIsKeptBeforeInstantiation)
{
  auto window_state =
    std::make_shared<test_helpers::MockPluginHostWindowState> ();
  auto plugin = std::make_unique<Vst3Plugin> (
    *registry_,
    test_helpers::make_mock_plugin_host_window_factory (window_state));
  const auto saved_state =
    QByteArray ("state saved before instantiation").toBase64 ().toStdString ();

  ASSERT_TRUE (plugin->load_state (saved_state));
  EXPECT_EQ (plugin->save_state (), saved_state);
}

TEST_F (Vst3PluginTest, LatencyIsQueriedOnPrepare)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Latency"));
  EXPECT_EQ (plugin_->get_single_playback_latency (), units::samples (256u));
}

// The plugin context factory is a process-wide singleton (SDK design), so
// each instance must claim it before view-lifecycle calls and clear it at
// teardown — but only when it is still the current claimant
TEST_F (Vst3PluginTest, PluginContextTracksInstanceLifetime)
{
  auto &context_factory = Steinberg::Vst::PluginContextFactory::instance ();

  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));
  auto * const first_context = context_factory.getPluginContext ();
  ASSERT_NE (first_context, nullptr);

  // A second instance claims the context for itself on load
  auto       registry2 = std::make_unique<utils::ObjectRegistry> ();
  const auto descriptor =
    test_helpers::find_test_vst3_plugin_by_name ("Test Gain");
  ASSERT_NE (descriptor, nullptr);
  auto config2 = std::make_unique<PluginConfiguration> ();
  config2->descr_ = utils::clone_unique (*descriptor);
  ASSERT_NE (config2->descr_, nullptr);
  auto plugin2 = std::make_unique<Vst3Plugin> (
    *registry2,
    test_helpers::make_mock_plugin_host_window_factory (window_state_));
  plugin2->set_configuration (*config2);
  auto * const second_context = context_factory.getPluginContext ();
  ASSERT_NE (second_context, nullptr);
  EXPECT_NE (first_context, second_context);

  // View-lifecycle calls re-claim the context for the calling instance
  // (hasNativeUi() lazily creates the view, which is when plugins query
  // the context)
  plugin_->hasNativeUi ();
  EXPECT_EQ (context_factory.getPluginContext (), first_context);

  // Destroying a non-current instance must not disturb the current claim
  plugin2.reset ();
  EXPECT_EQ (context_factory.getPluginContext (), first_context);

  // Destroying the current claimant clears the context, so later
  // getPluginContext() calls never observe freed memory
  plugin_.reset ();
  EXPECT_EQ (context_factory.getPluginContext (), nullptr);
}

// Host-initiated parameter changes must reach the edit controller (via
// beginEdit/setParamNormalized/endEdit on the main thread), not just the
// processor-side queues, or the plugin's own UI never learns about them.
// The fixture counts controller-side setParamNormalized calls and exposes
// the count in its structured (JSON) state
TEST_F (Vst3PluginTest, HostParamChangesReachEditController)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  auto * level_param = find_param_by_label ("Level");
  ASSERT_NE (level_param, nullptr);
  level_param->setBaseValue (0.5f);
  process_blocks (1);

  const auto read_edit_count = [this] () -> int {
    const auto state = read_controller_state_json (*plugin_);
    return state.value ("controllerEditCount", 0);
  };
  ASSERT_TRUE (QTest::qWaitFor ([&] { return read_edit_count () >= 1; }));
}

// A plugin that changes a parameter from within process() reports it
// through the output parameter queue; the host must apply it to the
// parameter model (pending value + flush) without feeding it back to the
// plugin on the next block. The fixture reports a fixed normalized Level
// value on every block while its "Auto Report" toggle is on
TEST_F (Vst3PluginTest, ProcessingTimeParamChangesReachHost)
{
  // Must stay in sync with kReportedLevel in test_gain_vst3.cpp
  constexpr float reported_level = 0.25f;

  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  auto * level_param = find_param_by_label ("Level");
  ASSERT_NE (level_param, nullptr);
  auto * auto_report = find_param_by_label ("Auto Report");
  ASSERT_NE (auto_report, nullptr);

  // Baseline: host-set values stay as they are while nothing is reported
  level_param->setBaseValue (0.5f);
  process_blocks (1);
  plugin_->flush_plugin_values ();
  EXPECT_NEAR (level_param->baseValue (), 0.5f, 1e-6f);

  // Arming the toggle reaches the plugin through the normal input path;
  // from the next block on, the reported value becomes the base value
  auto_report->setBaseValue (1.0f);
  process_blocks (2);
  plugin_->flush_plugin_values ();
  EXPECT_NEAR (level_param->baseValue (), reported_level, 1e-6f);

  // The host must not send the applied value back to the plugin as a
  // host-initiated change. The fixture counts Level points received
  // through the input queue; while the feedback guard holds, that count
  // stays constant after the value is applied
  const auto read_input_count = [this] () -> int {
    const auto state = read_controller_state_json (*plugin_);
    return state.value ("levelInputCount", 0);
  };
  const auto count_after_apply = read_input_count ();
  process_blocks (2);
  plugin_->flush_plugin_values ();
  EXPECT_NEAR (level_param->baseValue (), reported_level, 1e-6f);
  EXPECT_EQ (read_input_count (), count_after_apply);
}

// Parameter edits reported by the plugin's own UI (beginEdit/performEdit/
// endEdit on the component handler) are user edits: the value applies
// through the user-edit path (user-edit listeners, gesture begin/end)
// without echoing the applied value back to the plugin. The fixture
// reports a full UI edit of Level when its "UI Edit Mode" param is set
// to step 1
TEST_F (Vst3PluginTest, PluginUiEditsAreAttributedAsUserEdits)
{
  // Must stay in sync with kUiEditedLevel in test_gain_vst3.cpp
  constexpr float ui_edited_level = 0.75f;

  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  auto * level_param = find_param_by_label ("Level");
  ASSERT_NE (level_param, nullptr);
  auto * mode_param = find_param_by_label ("UI Edit Mode");
  ASSERT_NE (mode_param, nullptr);

  QSignalSpy edited_spy (
    level_param, &dsp::ProcessorParameter::baseValueEditedByUser);
  QSignalSpy gesture_started_spy (
    level_param, &dsp::ProcessorParameter::userGestureStarted);
  QSignalSpy gesture_finished_spy (
    level_param, &dsp::ProcessorParameter::userGestureFinished);

  // Baseline: host-set values stay as they are while no UI edit is
  // reported
  level_param->setBaseValue (0.5f);
  process_blocks (1);
  plugin_->flush_plugin_values ();
  EXPECT_NEAR (level_param->baseValue (), 0.5f, 1e-6f);
  EXPECT_EQ (edited_spy.count (), 0);
  EXPECT_EQ (gesture_started_spy.count (), 0);
  EXPECT_EQ (gesture_finished_spy.count (), 0);

  // Step 1: the fixture's edit controller reports beginEdit, a Level
  // edit to 0.75, and endEdit; the value applies as a user edit at the
  // next flush
  mode_param->setBaseValue (0.5f);
  process_blocks (1);
  ASSERT_TRUE (QTest::qWaitFor ([&] {
    return gesture_started_spy.count () >= 1 && gesture_finished_spy.count () >= 1;
  }));
  plugin_->flush_plugin_values ();

  EXPECT_NEAR (level_param->baseValue (), ui_edited_level, 1e-6f);
  EXPECT_GE (edited_spy.count (), 1);
  EXPECT_GE (gesture_started_spy.count (), 1);
  EXPECT_GE (gesture_finished_spy.count (), 1);

  // The host must not send the applied value back to the plugin as a
  // host-initiated change. The fixture counts Level points received
  // through the input queue; while the feedback guard holds, that count
  // stays constant after the value is applied
  const auto read_input_count = [this] () -> int {
    const auto state = read_controller_state_json (*plugin_);
    return state.value ("levelInputCount", 0);
  };
  const auto count_after_apply = read_input_count ();
  process_blocks (2);
  plugin_->flush_plugin_values ();
  EXPECT_NEAR (level_param->baseValue (), ui_edited_level, 1e-6f);
  EXPECT_EQ (read_input_count (), count_after_apply);
}

// A plain (pending) report that predates a plugin-UI edit must not
// overwrite the applied user edit at the next flush. The fixture's
// "Auto Report" toggle arms the plain report and "UI Edit Mode" step 1
// applies the user edit
TEST_F (Vst3PluginTest, StalePendingValueDoesNotRevertUiEdit)
{
  // Must stay in sync with kReportedLevel/kUiEditedLevel in
  // test_gain_vst3.cpp; the two values differ so a revert is observable
  constexpr float reported_level = 0.25f;
  constexpr float ui_edited_level = 0.75f;

  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  auto * level_param = find_param_by_label ("Level");
  ASSERT_NE (level_param, nullptr);
  auto * auto_report = find_param_by_label ("Auto Report");
  ASSERT_NE (auto_report, nullptr);
  auto * mode_param = find_param_by_label ("UI Edit Mode");
  ASSERT_NE (mode_param, nullptr);

  QSignalSpy edited_spy (
    level_param, &dsp::ProcessorParameter::baseValueEditedByUser);
  QSignalSpy gesture_finished_spy (
    level_param, &dsp::ProcessorParameter::userGestureFinished);

  // Arm the plain report, let it run for a block, then stop reporting
  // before the flush that would apply it: the pending value survives
  auto_report->setBaseValue (1.0f);
  process_blocks (2);
  auto_report->setBaseValue (0.0f);
  process_blocks (1);

  // The UI edit parks a user-edit pending value that overwrites the
  // stale one; the flush applies it as a user edit
  mode_param->setBaseValue (0.5f);
  process_blocks (1);
  ASSERT_TRUE (QTest::qWaitFor ([&] {
    return gesture_finished_spy.count () >= 1;
  }));
  plugin_->flush_plugin_values ();

  EXPECT_NEAR (level_param->baseValue (), ui_edited_level, 1e-6f);
  EXPECT_NE (level_param->baseValue (), reported_level);
}

// Processor-reported values must reach the edit controller of a
// dual-component plugin: the controller keeps its own state and its UI
// shows stale values without the notification. The dual fixture counts
// controller-side setParamNormalized calls for Level in its structured
// state
TEST_F (Vst3PluginTest, ProcessingTimeParamChangesReachDualEditController)
{
  // Must stay in sync with kReportedLevel in test_dual_vst3.cpp
  constexpr float reported_level = 0.25f;

  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Dual Gain"));

  auto * level_param = find_param_by_label ("Level");
  ASSERT_NE (level_param, nullptr);
  auto * auto_report = find_param_by_label ("Auto Report");
  ASSERT_NE (auto_report, nullptr);

  const auto read_sync_count = [this] () -> int {
    return read_controller_state_json (*plugin_).value (
      "controllerSyncCount", 0);
  };
  const auto read_last_synced = [this] () -> double {
    return read_controller_state_json (*plugin_).value (
      "controllerLastSyncedLevel", -1.0);
  };

  // A host-initiated edit reaches the controller through the wrapped
  // notify; wait for it to land so later count deltas are attributable
  level_param->setBaseValue (0.5f);
  process_blocks (1);
  ASSERT_TRUE (QTest::qWaitFor ([&] { return read_sync_count () >= 1; }));
  const auto baseline_sync_count = read_sync_count ();

  // Arming the toggle reaches the processor through the normal input
  // path; from the next block on, the plugin reports a Level change
  // from inside processing
  auto_report->setBaseValue (1.0f);
  process_blocks (2);
  plugin_->flush_plugin_values ();
  EXPECT_NEAR (level_param->baseValue (), reported_level, 1e-6f);

  // The flushed value also reaches the separate controller
  EXPECT_TRUE (QTest::qWaitFor ([&] {
    return read_sync_count () >= baseline_sync_count + 1;
  }));
  EXPECT_NEAR (read_last_synced (), reported_level, 1e-6);
}

// The controller sync of processor-reported values is a plain
// setParamNormalized without the begin/endEditFromHost wrapper (that
// wrapper marks host-initiated edits). The fixture counts
// beginEditFromHost calls in its structured state
TEST_F (Vst3PluginTest, ProcessingTimeSyncIsBareOnDualController)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Dual Gain"));

  auto * level_param = find_param_by_label ("Level");
  ASSERT_NE (level_param, nullptr);
  auto * auto_report = find_param_by_label ("Auto Report");
  ASSERT_NE (auto_report, nullptr);

  const auto read_sync_count = [this] () -> int {
    return read_controller_state_json (*plugin_).value (
      "controllerSyncCount", 0);
  };
  const auto read_wrap_count = [this] () -> int {
    return read_controller_state_json (*plugin_).value ("hostEditWrapCount", 0);
  };

  // Wait for the wrapped notify of the host-initiated edit to land so
  // later deltas are attributable
  level_param->setBaseValue (0.5f);
  process_blocks (1);
  ASSERT_TRUE (QTest::qWaitFor ([&] { return read_wrap_count () >= 1; }));
  const auto baseline_wrap_count = read_wrap_count ();
  const auto baseline_sync_count = read_sync_count ();

  // Processor-reported syncs grow the sync count without touching the
  // host-edit wrap count
  auto_report->setBaseValue (1.0f);
  process_blocks (2);
  plugin_->flush_plugin_values ();
  EXPECT_TRUE (QTest::qWaitFor ([&] {
    return read_sync_count () >= baseline_sync_count + 1;
  }));
  EXPECT_EQ (read_wrap_count (), baseline_wrap_count);

  // A host-initiated edit after the syncs still uses the wrapper
  level_param->setBaseValue (0.7f);
  process_blocks (1);
  EXPECT_TRUE (QTest::qWaitFor ([&] {
    return read_wrap_count () >= baseline_wrap_count + 1;
  }));
}

// Single-component plugins share state between processor and
// controller: processor-reported values must not produce controller
// setParamNormalized notifications for them. The single-component
// fixture counts controller-side setParamNormalized calls for Level in
// its structured state
TEST_F (Vst3PluginTest, ProcessingTimeReportsDoNotNotifySingleComponent)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  auto * level_param = find_param_by_label ("Level");
  ASSERT_NE (level_param, nullptr);
  auto * auto_report = find_param_by_label ("Auto Report");
  ASSERT_NE (auto_report, nullptr);

  const auto read_edit_count = [this] () -> int {
    return read_controller_state_json (*plugin_).value (
      "controllerEditCount", 0);
  };

  // Baseline: the wrapped notify of a host-initiated edit landed
  level_param->setBaseValue (0.5f);
  process_blocks (1);
  ASSERT_TRUE (QTest::qWaitFor ([&] { return read_edit_count () >= 1; }));
  const auto baseline_edit_count = read_edit_count ();

  // Reported values apply to the host parameter model while the
  // controller count stays at the baseline: the sync after the flush
  // must land before the next host-initiated edit is counted, so the
  // final count pins the total
  auto_report->setBaseValue (1.0f);
  process_blocks (2);
  plugin_->flush_plugin_values ();
  EXPECT_NEAR (level_param->baseValue (), 0.25f, 1e-6f);

  level_param->setBaseValue (0.6f);
  process_blocks (1);
  ASSERT_TRUE (QTest::qWaitFor ([&] {
    return read_edit_count () == baseline_edit_count + 1;
  }));
}

// A plugin that reports beginEdit without a matching endEdit leaves its
// parameter with an open user gesture (automation suppressed
// indefinitely); releasing resources is the definitive end of the
// gesture. The fixture's "UI Edit Mode" step 2 reports the gesture pair
// without the end
TEST_F (Vst3PluginTest, OpenUiGestureIsClosedOnRelease)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  auto * level_param = find_param_by_label ("Level");
  ASSERT_NE (level_param, nullptr);
  auto * mode_param = find_param_by_label ("UI Edit Mode");
  ASSERT_NE (mode_param, nullptr);

  QSignalSpy gesture_started_spy (
    level_param, &dsp::ProcessorParameter::userGestureStarted);
  QSignalSpy gesture_finished_spy (
    level_param, &dsp::ProcessorParameter::userGestureFinished);

  // Step 2: beginEdit and performEdit without endEdit
  mode_param->setBaseValue (1.0f);
  process_blocks (1);
  ASSERT_TRUE (QTest::qWaitFor ([&] {
    return gesture_started_spy.count () >= 1;
  }));
  EXPECT_EQ (gesture_finished_spy.count (), 0);

  plugin_->release_resources ();
  ASSERT_TRUE (QTest::qWaitFor ([&] {
    return gesture_finished_spy.count () >= 1;
  }));
}

// A plugin that changes its MIDI-CC mapping at runtime (MIDI learn) reports
// it via restartComponent(kMidiCCAssignmentChanged); the host must rebuild
// its CC -> ParamID translation table or later CCs keep using the stale
// mapping. The fixture arms a CC 7 -> Level mapping when its "CC Assign"
// toggle is set
TEST_F (Vst3PluginTest, MidiCcAssignmentChangeRebuildsMapping)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  dsp::MidiPort * midi_in = nullptr;
  for (const auto &port_ref : plugin_->get_all_input_ports ())
    {
      midi_in = port_ref.get_object_as<dsp::MidiPort> ();
      if (midi_in != nullptr)
        break;
    }
  ASSERT_NE (midi_in, nullptr);
  auto * cc_assign = find_param_by_label ("CC Assign");
  ASSERT_NE (cc_assign, nullptr);

  // The fixture exposes its current gain in its structured (JSON)
  // controller state
  const auto read_gain = [this] () -> double {
    const auto state = read_controller_state_json (*plugin_);
    return state.contains ("gain") ? state["gain"].get<double> () : -1.0;
  };

  // No mapping yet: CC 7 changes nothing
  const auto cc_before =
    dsp::midi_event::make_control_change (0, 7, 32, units::samples (0u));
  midi_in->buffer_.push_back (cc_before.time_, cc_before.data ());
  process_blocks (1);
  EXPECT_DOUBLE_EQ (read_gain (), 1.0);

  // Arm the mapping. The toggle reaches the fixture via the posted
  // controller sync, and the resulting kMidiCCAssignmentChanged restart is
  // itself posted from within that handler, so the rebuild completes on a
  // later main-thread pass
  cc_assign->setBaseValue (1.0f);
  process_blocks (1);
  ASSERT_TRUE (QTest::qWaitFor ([&] {
    const auto cc =
      dsp::midi_event::make_control_change (0, 7, 64, units::samples (0u));
    midi_in->buffer_.push_back (cc.time_, cc.data ());
    process_blocks (1);
    const auto gain = read_gain ();
    return gain >= 0.0 && gain < 0.6;
  }));
  EXPECT_NEAR (read_gain (), 64.0 / 127.0, 1e-9);
}

// kIoChanged requires the host to deactivate the component before
// re-activating its buses and re-preparing processing. The fixture records
// any bus activated while it was still active and reports it in its state
// chunk
TEST_F (Vst3PluginTest, IoChangeDeactivatesBeforeReactivatingBuses)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Restart"));
  install_direct_paused_processing ();

  auto * trigger = find_param_by_label ("Trigger IO Change");
  ASSERT_NE (trigger, nullptr);
  trigger->setBaseValue (1.0f);
  process_blocks (1);

  // The restart request is handled asynchronously on the main thread
  ASSERT_TRUE (QTest::qWaitFor ([this] {
    return paused_processing_calls_ >= 1;
  }));
  process_blocks (1);

  const auto state = read_controller_state_json (*plugin_);
  ASSERT_TRUE (state.contains ("busesActivatedWhileActive"));
  EXPECT_FALSE (state["busesActivatedWhileActive"].get<bool> ())
    << "Buses were re-activated while the component was still active";
}

// kReloadComponent requires the host to tear down and re-create the
// component. The fixture counts its initialize() calls (the module stays
// loaded) and reports the count in its state chunk
TEST_F (Vst3PluginTest, ReloadComponentRecreatesInstance)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Restart"));
  install_direct_paused_processing ();

  // Pin the module so the fixture's initialize count survives the plugin's
  // own unload/reload cycle (the module binary is unloaded when its last
  // reference dies)
  const auto &path = std::get<std::filesystem::path> (
    plugin_->configuration ()->descr_->path_or_id_);
  std::string module_error;
  const auto  module_pin = VST3::Hosting::Module::create (
    utils::Utf8String::from_path (path).str (), module_error);
  ASSERT_NE (module_pin, nullptr) << module_error;

  const auto count_before =
    read_controller_state_json (*plugin_).at ("initializeCount").get<int> ();
  ASSERT_GE (count_before, 1);

  auto * trigger = find_param_by_label ("Trigger Reload");
  ASSERT_NE (trigger, nullptr);
  trigger->setBaseValue (1.0f);
  process_blocks (1);

  ASSERT_TRUE (QTest::qWaitFor ([this] {
    return paused_processing_calls_ >= 1;
  }));
  process_blocks (1);

  EXPECT_EQ (
    read_controller_state_json (*plugin_).at ("initializeCount").get<int> (),
    count_before + 1);
}

// The fixture only accepts a stereo/stereo bus configuration; a matching
// request succeeds and leaves the ports as they are
TEST_F (Vst3PluginTest, SetBusArrangementsAcceptedForMatchingLayout)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  const std::array layouts{ dsp::SpeakerArrangement::stereo () };
  EXPECT_TRUE (plugin_->set_bus_arrangements (layouts, layouts));

  const auto audio_outs = attached_audio_ports (false);
  ASSERT_EQ (audio_outs.size (), 1);
  EXPECT_EQ (
    audio_outs.front ()->arrangement (), dsp::SpeakerArrangement::stereo ());
}

// The fixture refuses anything but stereo/stereo; the host reports the
// refusal and the ports stay untouched
TEST_F (Vst3PluginTest, SetBusArrangementsRefusedForUnsupportedLayout)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  constexpr auto surround51 = dsp::SpeakerArrangement::from_speaker_bits (
    std::to_underlying (dsp::SpeakerArrangement::Speaker::Left)
    | std::to_underlying (dsp::SpeakerArrangement::Speaker::Right)
    | std::to_underlying (dsp::SpeakerArrangement::Speaker::Center)
    | std::to_underlying (dsp::SpeakerArrangement::Speaker::Lfe)
    | std::to_underlying (dsp::SpeakerArrangement::Speaker::LeftSurround)
    | std::to_underlying (dsp::SpeakerArrangement::Speaker::RightSurround));
  const std::array layouts{ surround51 };
  EXPECT_FALSE (plugin_->set_bus_arrangements (layouts, layouts));

  const auto audio_outs = attached_audio_ports (false);
  ASSERT_EQ (audio_outs.size (), 1);
  EXPECT_EQ (
    audio_outs.front ()->arrangement (), dsp::SpeakerArrangement::stereo ());
}

// Discrete arrangements have no VST3 representation, so the request keeps
// the bus's current arrangement and the (stereo) fixture accepts it
TEST_F (Vst3PluginTest, SetBusArrangementsLeavesBusUnchangedForDiscrete)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Gain"));

  const std::array layouts{ dsp::SpeakerArrangement::discrete_channels (2) };
  EXPECT_TRUE (plugin_->set_bus_arrangements (layouts, layouts));

  const auto audio_outs = attached_audio_ports (false);
  ASSERT_EQ (audio_outs.size (), 1);
  EXPECT_EQ (
    audio_outs.front ()->arrangement (), dsp::SpeakerArrangement::stereo ());
}

// When the plugin grows a bus and reports kIoChanged, the host reconciles
// its port topology with the live layout: a new port appears with the new
// bus's name and arrangement
TEST_F (Vst3PluginTest, IoChangeWithNewBusCreatesPort)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Restart"));
  install_direct_paused_processing ();

  ASSERT_EQ (attached_audio_ports (false).size (), 1);

  auto * trigger = find_param_by_label ("Grow Output");
  ASSERT_NE (trigger, nullptr);
  trigger->setBaseValue (1.0f);
  process_blocks (1);

  // The restart request is handled asynchronously on the main thread
  ASSERT_TRUE (QTest::qWaitFor ([this] {
    return paused_processing_calls_ >= 1;
  }));

  const auto audio_outs = attached_audio_ports (false);
  ASSERT_EQ (audio_outs.size (), 2);
  EXPECT_EQ (audio_outs.at (1)->get_label (), u8"Out 2");
  EXPECT_EQ (
    audio_outs.at (1)->arrangement (), dsp::SpeakerArrangement::stereo ());
}

// When the plugin removes a bus and reports kIoChanged, the corresponding
// port is detached, not destroyed: the object (and any connections to it)
// survives and revives if the bus returns
TEST_F (Vst3PluginTest, IoChangeWithRemovedBusDetachesPort)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Restart"));
  install_direct_paused_processing ();

  auto * grow = find_param_by_label ("Grow Output");
  ASSERT_NE (grow, nullptr);
  grow->setBaseValue (1.0f);
  process_blocks (1);
  ASSERT_TRUE (QTest::qWaitFor ([this] {
    return paused_processing_calls_ >= 1;
  }));

  const auto audio_outs_after_grow = attached_audio_ports (false);
  ASSERT_EQ (audio_outs_after_grow.size (), 2);
  auto * const added_port = audio_outs_after_grow.at (1);

  auto * shrink = find_param_by_label ("Shrink Output");
  ASSERT_NE (shrink, nullptr);
  shrink->setBaseValue (1.0f);
  process_blocks (1);
  ASSERT_TRUE (QTest::qWaitFor ([this] {
    return paused_processing_calls_ >= 2;
  }));

  EXPECT_EQ (attached_audio_ports (false).size (), 1);
  const auto all_outs = all_audio_ports (false);
  ASSERT_EQ (all_outs.size (), 2);
  EXPECT_EQ (all_outs.at (1), added_port);
  EXPECT_TRUE (all_outs.at (1)->detached ());
}

// Reconciling ports drops the buffers of ports whose arrangement changed
// and creates new ports unprepared; the graph recalculation that prepares
// them must happen before processing resumes, not after
TEST_F (Vst3PluginTest, IoChangeLeavesPortBuffersPreparedBeforeResume)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Restart"));

  PluginHostMainThreadCallbacks callbacks{};
  // Stand in for the graph recalculation: it re-prepares the plugin,
  // reallocating the port buffers, and rebuilds the plugin's graph
  callbacks.rebuild_graph_ = [this] {
    plugin_->prepare_for_processing (
      units::sample_rate (48000), units::samples (256));
    rebuild_graph ();
  };
  callbacks.with_paused_processing_ = [this] (const std::function<void ()> &fn) {
    ++paused_processing_calls_;
    fn ();
    // Processing may resume as soon as this returns: every attached port
    // must already have a buffer matching its arrangement
    for (const auto * port : attached_audio_ports (false))
      {
        EXPECT_NE (port->buffers (), nullptr);
        if (port->buffers () != nullptr)
          {
            EXPECT_EQ (
              port->buffers ()->getNumChannels (),
              static_cast<int> (port->arrangement ().channel_count ()));
          }
      }
  };
  plugin_->set_main_thread_services (*main_dispatcher_, callbacks);

  auto * trigger = find_param_by_label ("Grow Output");
  ASSERT_NE (trigger, nullptr);
  trigger->setBaseValue (1.0f);
  process_blocks (1);
  ASSERT_TRUE (QTest::qWaitFor ([this] {
    return paused_processing_calls_ >= 1;
  }));

  EXPECT_EQ (attached_audio_ports (false).size (), 2);
}

// ---------------------------------------------------------------------------
// Presets (program lists)
// ---------------------------------------------------------------------------

TEST_F (Vst3PluginTest, PresetListIsEnumerated)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));

  const auto entries = plugin_->presetEntries ();
  ASSERT_EQ (entries.size (), 3);
  for (const auto i : std::views::iota (0, 3))
    {
      EXPECT_EQ (std::get<int> (entries[static_cast<size_t> (i)].id), i);
      EXPECT_EQ (
        entries[static_cast<size_t> (i)].group, QStringLiteral ("Factory"));
    }
  EXPECT_EQ (entries[0].name, QStringLiteral ("Init"));
  EXPECT_EQ (entries[1].name, QStringLiteral ("Bright"));
  EXPECT_EQ (entries[2].name, QStringLiteral ("Warm"));
}

TEST_F (Vst3PluginTest, InitialSelectionAdoptsCurrentProgram)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));

  // Nothing was selected by the host: the plugin's current program (the
  // default, 0) becomes the selection so the UI reflects reality
  EXPECT_EQ (plugin_->presetIndex (), 0);
  EXPECT_FALSE (plugin_->presetDirty ());
}

TEST_F (Vst3PluginTest, SelectingPresetAppliesProgram)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));

  auto * audio_in = find_audio_port (true);
  ASSERT_NE (audio_in, nullptr);
  ASSERT_GE (audio_in->buffers ()->getNumChannels (), 2);
  for (const auto ch : std::views::iota (0, 2))
    {
      for (const auto i : std::views::iota (0, 256))
        {
          audio_in->buffers ()->setSample (ch, i, 1.f);
        }
    }

  // The fixture's program 1 sets its level to 0.75
  plugin_->setPresetIndex (1);
  EXPECT_EQ (plugin_->presetIndex (), 1);
  EXPECT_FALSE (plugin_->presetDirty ());

  process_blocks (1);

  auto * audio_out = find_audio_port (false);
  ASSERT_NE (audio_out, nullptr);
  EXPECT_FLOAT_EQ (audio_out->buffers ()->getSample (0, 255), 0.75f);
  EXPECT_FLOAT_EQ (audio_out->buffers ()->getSample (1, 255), 0.75f);
}

// A program change made by the plugin itself (e.g. from its own preset
// browser) must update the host-side selection. The fixture switches to the
// last program and reports kParamValuesChanged when its trigger toggle is set
TEST_F (Vst3PluginTest, PluginInitiatedProgramChangeUpdatesSelection)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));
  ASSERT_EQ (plugin_->presetIndex (), 0);

  auto * trigger = find_param_by_label ("Trigger Self Program Change");
  ASSERT_NE (trigger, nullptr);
  // Quiet write: the trigger is a test stimulus, not a user edit
  trigger->setBaseValue (1.0f);
  process_blocks (1);

  ASSERT_TRUE (QTest::qWaitFor ([this] {
    return plugin_->presetIndex () == 2;
  }));
  EXPECT_FALSE (plugin_->presetDirty ());
}

// Same, but the fixture reports the change only via a begin/perform/end
// gesture on the program-change parameter (the canonical notification for
// plugin-UI edits; no kParamValuesChanged follows). The fixture switches to
// the last program when its quiet trigger toggle is set
TEST_F (Vst3PluginTest, PluginInitiatedProgramChangeViaGestureUpdatesSelection)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));
  ASSERT_EQ (plugin_->presetIndex (), 0);

  auto * trigger = find_param_by_label ("Trigger Quiet Program Change");
  ASSERT_NE (trigger, nullptr);
  // Quiet write: the trigger is a test stimulus, not a user edit
  trigger->setBaseValue (1.0f);
  process_blocks (1);

  ASSERT_TRUE (QTest::qWaitFor ([this] {
    return plugin_->presetIndex () == 2;
  }));
  EXPECT_FALSE (plugin_->presetDirty ());
}

// A program-list content change made by the plugin itself (e.g. the user
// saved a program under a new name) is reported via
// IUnitHandler::notifyProgramListChange and must refresh the preset list.
// The fixture renames its first program when its rename trigger toggle is set
TEST_F (Vst3PluginTest, ProgramListContentChangeRefreshesPresetNames)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));
  ASSERT_EQ (plugin_->presetEntries ()[0].name, QStringLiteral ("Init"));

  auto * trigger = find_param_by_label ("Trigger Rename Programs");
  ASSERT_NE (trigger, nullptr);
  // Quiet write: the trigger is a test stimulus, not a user edit
  trigger->setBaseValue (1.0f);
  process_blocks (1);

  ASSERT_TRUE (QTest::qWaitFor ([this] {
    return plugin_->presetEntries ()[0].name == QStringLiteral ("Init (User)");
  }));
  // The rest of the list is untouched
  EXPECT_EQ (plugin_->presetEntries ()[1].name, QStringLiteral ("Bright"));
  EXPECT_EQ (plugin_->presetEntries ()[2].name, QStringLiteral ("Warm"));
}

// A program change arriving via MIDI rides the same param path and must
// equally update the host-side selection
TEST_F (Vst3PluginTest, MidiProgramChangeUpdatesSelection)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));
  ASSERT_EQ (plugin_->presetIndex (), 0);

  dsp::MidiPort * midi_in = nullptr;
  for (const auto &port_ref : plugin_->get_all_input_ports ())
    {
      midi_in = port_ref.get_object_as<dsp::MidiPort> ();
      if (midi_in != nullptr)
        break;
    }
  ASSERT_NE (midi_in, nullptr);

  const std::array<midi_byte_t, 2> raw = { 0xC0, 2 };
  midi_in->buffer_.push_back (units::samples (0u), raw);
  process_blocks (1);

  ASSERT_TRUE (QTest::qWaitFor ([this] {
    return plugin_->presetIndex () == 2;
  }));
}

// Same, but the fixture's controller-side reflection of the program change
// is suppressed: a plugin has no obligation to report host-initiated
// changes back, so the selection update must come from the host side
TEST_F (Vst3PluginTest, MidiProgramChangeUpdatesSelectionWithoutPluginFeedback)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));
  ASSERT_EQ (plugin_->presetIndex (), 0);

  auto * suppress = find_param_by_label ("Suppress Program Change Reflection");
  ASSERT_NE (suppress, nullptr);
  // Quiet write: the toggle is a test stimulus, not a user edit
  suppress->setBaseValue (1.0f);
  process_blocks (1);

  dsp::MidiPort * midi_in = nullptr;
  for (const auto &port_ref : plugin_->get_all_input_ports ())
    {
      midi_in = port_ref.get_object_as<dsp::MidiPort> ();
      if (midi_in != nullptr)
        break;
    }
  ASSERT_NE (midi_in, nullptr);

  const std::array<midi_byte_t, 2> raw = { 0xC0, 2 };
  midi_in->buffer_.push_back (units::samples (0u), raw);
  process_blocks (1);

  ASSERT_TRUE (QTest::qWaitFor ([this] {
    return plugin_->presetIndex () == 2;
  }));
  EXPECT_FALSE (plugin_->presetDirty ());
}

// The fixture simulates a UI gesture (beginEdit) on its Level parameter when
// its trigger toggle is set
TEST_F (Vst3PluginTest, PluginUiGestureMarksPresetDirty)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));
  ASSERT_EQ (plugin_->presetIndex (), 0);
  ASSERT_FALSE (plugin_->presetDirty ());

  auto * trigger = find_param_by_label ("Trigger Gesture");
  ASSERT_NE (trigger, nullptr);
  // Quiet write: the trigger is a test stimulus, not a user edit
  trigger->setBaseValue (1.0f);
  process_blocks (1);

  ASSERT_TRUE (QTest::qWaitFor ([this] { return plugin_->presetDirty (); }));

  // Re-selecting the current preset re-applies it and clears the dirty flag
  plugin_->setPresetIndex (0);
  EXPECT_FALSE (plugin_->presetDirty ());
}

TEST_F (Vst3PluginTest, UserParamEditMarksPresetDirty)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));
  ASSERT_EQ (plugin_->presetIndex (), 0);

  auto * level = find_param_by_label ("Level");
  ASSERT_NE (level, nullptr);

  // Quiet writes (sync, state loads) do not dirty the preset
  level->setBaseValue (0.9f);
  EXPECT_FALSE (plugin_->presetDirty ());

  // Deliberate user edits do
  level->setBaseValueByUser (0.1f);
  EXPECT_TRUE (plugin_->presetDirty ());
}

TEST_F (Vst3PluginTest, PresetSelectionSurvivesJsonRoundtrip)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));
  plugin_->setPresetIndex (1);

  nlohmann::json j;
  to_json (j, *plugin_);

  // Deserialize into a fresh instance. The registry is shared so that the
  // restored port/param references resolve (same pattern as the JUCE plugin
  // tests)
  auto window_state2 =
    std::make_shared<test_helpers::MockPluginHostWindowState> ();
  auto plugin2 = std::make_unique<Vst3Plugin> (
    *registry_,
    test_helpers::make_mock_plugin_host_window_factory (window_state2));
  plugin2->set_main_thread_services (*main_dispatcher_, {});
  plugin2->set_plugin_catalog (*plugin_catalog_);
  from_json (j, *plugin2);
  ASSERT_FALSE (plugin2->get_all_output_ports ().empty ());

  // The selection resolves against the freshly enumerated list
  EXPECT_EQ (plugin2->presetIndex (), 1);

  plugin2->release_resources ();
}

TEST_F (Vst3PluginTest, PresetAuditionRevertRestoresStateAndSelection)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));
  ASSERT_EQ (plugin_->presetIndex (), 0);

  auto * level = find_param_by_label ("Level");
  ASSERT_NE (level, nullptr);
  ASSERT_FLOAT_EQ (level->baseValue (), 0.25f);

  plugin_->beginPresetAudition ();

  // Audition program 1: the plugin's level becomes 0.75 (plugin-reported
  // param values land on the main-thread flush, which the project timer
  // drives in production)
  plugin_->setPresetIndex (1);
  process_blocks (1);
  ASSERT_TRUE (QTest::qWaitFor ([&] {
    plugin_->flush_plugin_values ();
    return level->baseValue () == 0.75f;
  }));
  ASSERT_EQ (plugin_->presetIndex (), 1);

  // Reverting restores the state captured at session begin
  plugin_->revertPresetAudition ();
  EXPECT_EQ (plugin_->presetIndex (), 0);
  EXPECT_FLOAT_EQ (level->baseValue (), 0.25f);
  EXPECT_FALSE (plugin_->presetDirty ());
}

TEST_F (Vst3PluginTest, PresetAuditionCommitKeepsAppliedState)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));
  ASSERT_EQ (plugin_->presetIndex (), 0);

  plugin_->beginPresetAudition ();
  plugin_->setPresetIndex (1);
  process_blocks (1);
  ASSERT_EQ (plugin_->presetIndex (), 1);

  plugin_->commitPresetAudition ();

  // Reverting after a commit is a no-op
  plugin_->revertPresetAudition ();
  EXPECT_EQ (plugin_->presetIndex (), 1);

  auto * level = find_param_by_label ("Level");
  ASSERT_NE (level, nullptr);
  ASSERT_TRUE (QTest::qWaitFor ([&] {
    plugin_->flush_plugin_values ();
    return level->baseValue () == 0.75f;
  }));
}

TEST_F (Vst3PluginTest, PresetAuditionRevertRestoresDirtyFlag)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));

  auto * level = find_param_by_label ("Level");
  ASSERT_NE (level, nullptr);

  // Select program 1, then diverge from it with a user edit
  plugin_->setPresetIndex (1);
  process_blocks (1);
  ASSERT_TRUE (QTest::qWaitFor ([&] {
    plugin_->flush_plugin_values ();
    return level->baseValue () == 0.75f;
  }));
  level->setBaseValueByUser (0.1f);
  process_blocks (1);
  ASSERT_TRUE (plugin_->presetDirty ());

  plugin_->beginPresetAudition ();

  // Auditioning another program clears the dirty flag
  plugin_->setPresetIndex (2);
  process_blocks (1);
  ASSERT_EQ (plugin_->presetIndex (), 2);
  ASSERT_FALSE (plugin_->presetDirty ());

  // Reverting restores the diverged state, the selection and the flag
  plugin_->revertPresetAudition ();
  EXPECT_EQ (plugin_->presetIndex (), 1);
  EXPECT_TRUE (plugin_->presetDirty ());
  EXPECT_FLOAT_EQ (level->baseValue (), 0.1f);
}

TEST_F (Vst3PluginTest, BeginPresetAuditionWhileActiveKeepsOriginalSnapshot)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Programs"));
  ASSERT_EQ (plugin_->presetIndex (), 0);

  plugin_->beginPresetAudition ();
  plugin_->setPresetIndex (1);
  process_blocks (1);

  // A second begin is a no-op: the original snapshot must be kept
  plugin_->beginPresetAudition ();
  plugin_->setPresetIndex (2);
  process_blocks (1);
  ASSERT_EQ (plugin_->presetIndex (), 2);

  plugin_->revertPresetAudition ();
  EXPECT_EQ (plugin_->presetIndex (), 0);

  auto * level = find_param_by_label ("Level");
  ASSERT_NE (level, nullptr);
  EXPECT_FLOAT_EQ (level->baseValue (), 0.25f);
}

TEST_F (Vst3PluginTest, ParametersExposeUnitGroups)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("Test Param Groups"));

  auto * master = find_param_by_label ("Master");
  auto * resonance = find_param_by_label ("Resonance");
  auto * cutoff = find_param_by_label ("Cutoff");
  ASSERT_NE (master, nullptr);
  ASSERT_NE (resonance, nullptr);
  ASSERT_NE (cutoff, nullptr);

  // Root-unit parameter: ungrouped
  EXPECT_TRUE (master->group_path ().empty ());
  EXPECT_TRUE (master->groupPath ().isEmpty ());

  // Parameter directly in the "Osc" unit
  ASSERT_EQ (resonance->group_path ().size (), 1u);
  EXPECT_EQ (resonance->group_path ()[0].view (), "Osc");

  // Parameter in "Filter", nested under "Osc": full path outermost-first
  ASSERT_EQ (cutoff->group_path ().size (), 2u);
  EXPECT_EQ (cutoff->group_path ()[0].view (), "Osc");
  EXPECT_EQ (cutoff->group_path ()[1].view (), "Filter");
  EXPECT_EQ (cutoff->groupPath (), QStringList ({ "Osc", "Filter" }));
}

} // namespace zrythm::plugins
