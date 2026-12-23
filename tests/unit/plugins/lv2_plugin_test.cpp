// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string_view>
#include <thread>
#include <vector>

#include "dsp/midi_event.h"
#include "dsp/parameter.h"
#include "plugins/lv2_plugin.h"
#include "plugins/lv2_plugin_format.h"
#include "plugins/lv2_world.h"
#include "plugins/plugin.h"
#include "plugins/plugin_catalog.h"
#include "plugins/plugin_configuration.h"
#include "plugins/plugin_descriptor.h"
#include "plugins/plugin_library.h"
#include "utils/audio.h"
#include "utils/base64.h"
#include "utils/icloneable.h"
#include "utils/object_registry.h"
#include "utils/serialization.h"
#include "utils/units.h"
#include "utils/zip_utils.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QEventLoop>
#include <QSignalSpy>
#include <QUuid>

#include "helpers/graph_wiring.h"
#include "helpers/mock_plugin_host_window.h"
#include "helpers/scoped_juce_qapplication.h"

#include "unit/dsp/graph_helpers.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::plugins
{

class Lv2PluginTest
    : public ::testing::Test,
      private test_helpers::ScopedJuceQApplication
{
protected:
  static std::filesystem::path bundle_path (const char * bundle_name)
  {
    return std::filesystem::path{ TEST_LV2_SEARCH_PATHS } / bundle_name;
  }

  void SetUp () override
  {
    registry_ = std::make_unique<utils::ObjectRegistry> ();
    mock_transport_ =
      std::make_unique<::testing::NiceMock<dsp::graph_test::MockTransport>> ();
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
    world_ =
      std::make_shared<Lv2World> (Lv2PluginFormat::get_spec_bundles_dir ());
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
    world_.reset ();
  }

  /**
   * @brief Loads the plugin at @p plugin_index of @p bundle_name,
   * optionally preparing it for processing at 48 kHz / 256 samples.
   * Without @p pause_callbacks the host cannot pause processing, so
   * re-instantiation is refused and the current instance is kept.
   * @p window_factory overrides the mock host window factory (e.g. with
   * one that provides no window at all).
   */
  void load_test_plugin (
    const char *            bundle_name,
    bool                    prepare = true,
    bool                    pause_callbacks = true,
    int                     plugin_index = 0,
    PluginHostWindowFactory window_factory = {})
  {
    Lv2PluginFormat format{ world_ };
    auto            scan_result = format.scan_identifier (
      utils::Utf8String::from_path (bundle_path (bundle_name)));
    ASSERT_TRUE (scan_result.has_value ())
      << "No plugins found in " << bundle_name;
    ASSERT_LT (plugin_index, scan_result->size ())
      << "Bundle has no plugin index " << plugin_index;

    auto config = std::make_unique<PluginConfiguration> ();
    plugin_catalog_->add_descriptor (
      utils::clone_unique (*(*scan_result)[plugin_index]));
    config->descr_ = std::move ((*scan_result)[plugin_index]);
    ASSERT_NE (config->descr_, nullptr);

    window_state_ = std::make_shared<test_helpers::MockPluginHostWindowState> ();
    plugin_ = std::make_unique<Lv2Plugin> (
      *registry_, world_, std::function<units::sample_rate_t ()>{},
      std::function<units::sample_u32_t ()>{},
      window_factory != nullptr
        ? std::move (window_factory)
        : test_helpers::make_mock_plugin_host_window_factory (window_state_));
    // Tests run without an audio thread, so "pausing" processing is a
    // pass-through
    PluginHostMainThreadCallbacks main_thread_callbacks;
    if (pause_callbacks)
      {
        main_thread_callbacks.with_paused_processing_ =
          [] (std::function<void ()> action) { action (); };
      }
    plugin_->set_main_thread_services (
      *main_dispatcher_, std::move (main_thread_callbacks));
    plugin_->set_configuration (*config);
    ASSERT_FALSE (plugin_->get_all_output_ports ().empty ())
      << "Plugin failed to load";

    if (prepare)
      {
        plugin_->prepare_for_processing (
          units::sample_rate (48000), units::samples (256));
        rebuild_graph ();
      }
  }

  /**
   * @brief Rebuilds the graph of the plugin, as a graph rebuild does
   * after preparing the nodes.
   */
  void rebuild_graph ()
  {
    graph_ = test_helpers::make_processor_graph (*plugin_);
  }

  static dsp::ProcessorParameter *
  find_param_by_unique_id (const Plugin &plugin, std::string_view unique_id)
  {
    for (const auto &param_ref : plugin.get_parameters ())
      {
        auto * p = param_ref.get_object_as<dsp::ProcessorParameter> ();
        if (type_safe::get (p->get_unique_id ()).view () == unique_id)
          return p;
      }
    return nullptr;
  }

  dsp::ProcessorParameter * find_param_by_unique_id (std::string_view unique_id)
  {
    return find_param_by_unique_id (*plugin_, unique_id);
  }

  dsp::AudioPort * first_audio_port (dsp::PortFlow flow)
  {
    const auto ports = plugin_->get_attached_audio_ports (flow);
    EXPECT_FALSE (ports.empty ());
    return ports.empty () ? nullptr : ports.front ();
  }

  void fill_input_with (float value)
  {
    auto * in_port = first_audio_port (dsp::PortFlow::Input);
    ASSERT_NE (in_port, nullptr);
    ASSERT_NE (in_port->buffers (), nullptr);
    auto * data = in_port->buffers ()->getWritePointer (0);
    for (const auto i : std::views::iota (0, 256))
      {
        data[i] = value;
      }
  }

  float read_first_output_sample ()
  {
    auto * out_port = first_audio_port (dsp::PortFlow::Output);
    EXPECT_NE (out_port, nullptr);
    EXPECT_NE (out_port->buffers (), nullptr);
    return out_port->buffers ()->getReadPointer (0)[0];
  }

  void process_blocks (int num_blocks)
  {
    const dsp::graph::ProcessBlockInfo time_nfo{
      .transport_position_ = units::samples (0),
      .buffer_offset_ = units::samples (0),
      .nframes_ = units::samples (256),
    };
    for (int i = 0; i < num_blocks; ++i)
      {
        plugin_->process_block (
          test_helpers::wiring_of (graph_, *plugin_), time_nfo,
          *mock_transport_, *tempo_map_);
      }
  }

  dsp::MidiPort * midi_in_port ()
  {
    for (const auto &port_ref : plugin_->get_all_input_ports ())
      {
        if (auto * port = port_ref.get_object_as<dsp::MidiPort> ())
          return port;
      }
    return nullptr;
  }

  dsp::MidiPort * midi_out_port ()
  {
    for (const auto &port_ref : plugin_->get_all_output_ports ())
      {
        if (auto * port = port_ref.get_object_as<dsp::MidiPort> ())
          return port;
      }
    return nullptr;
  }

  /**
   * @brief Drives the event loop until @p done returns true (the UI
   * session's timers and posted actions run on it).
   *
   * @return The final value of @p done.
   */
  static bool pump_until (const std::function<bool ()> &done)
  {
    for (int i = 0; i < 400 && !done (); ++i)
      {
        QCoreApplication::processEvents (QEventLoop::AllEvents, 5);
      }
    return done ();
  }

  /**
   * @brief Handle onto the stub UI library of the eg-amp fixture,
   * loaded separately from (and sharing state with) the host's copy.
   *
   * @return A fully resolved stub, or nullopt when the library or any
   * of its entry points could not be loaded. Treat nullopt as a
   * fixture failure and abort the test instead of using the stub.
   */
  struct AmpUiStub
  {
    PluginLibrary lib;
    int (*instantiations) () = nullptr;
    int (*cleanups) () = nullptr;
    int (*port_events) () = nullptr;
    int (*show_calls) () = nullptr;
    int (*hide_calls) () = nullptr;
    uint32_t (*last_event_port) () = nullptr;
    float (*last_event_value) () = nullptr;
    void (*write_gain) (float) = nullptr;
    void (*touch_gain) (int) = nullptr;
    void (*write_message) () = nullptr;
    void (*set_close_on_idle) () = nullptr;
    int (*worker_responses) () = nullptr;
    float (*last_worker_response) () = nullptr;

    static std::optional<AmpUiStub> create (const std::filesystem::path &bundle)
    {
      AmpUiStub stub;
      if (!stub.lib.load (utils::Utf8String::from_path (bundle / "amp-ui.so")))
        return std::nullopt;
#define AMP_UI_FN(name) \
  stub.name = reinterpret_cast<decltype (stub.name)> ( \
    stub.lib.resolve ("amp_ui_" #name)); \
  if (stub.name == nullptr) \
    return std::nullopt;
      AMP_UI_FN (instantiations)
      AMP_UI_FN (cleanups)
      AMP_UI_FN (port_events)
      AMP_UI_FN (show_calls)
      AMP_UI_FN (hide_calls)
      AMP_UI_FN (last_event_port)
      AMP_UI_FN (last_event_value)
      AMP_UI_FN (write_gain)
      AMP_UI_FN (touch_gain)
      AMP_UI_FN (write_message)
      AMP_UI_FN (set_close_on_idle)
      AMP_UI_FN (worker_responses)
      AMP_UI_FN (last_worker_response)
#undef AMP_UI_FN
      return stub;
    }

  private:
    AmpUiStub () = default;
  };

  /**
   * @brief Handle onto the plugin library of the eg-amp fixture,
   * loaded separately from (and sharing state with) the host's copy.
   */
  struct AmpPluginStub
  {
    PluginLibrary lib;
    int (*message_events) () = nullptr;
    int (*worker_responses) () = nullptr;
    float (*worker_last_response) () = nullptr;
    float (*last_freewheel) () = nullptr;
    int (*float_window_end_runs) () = nullptr;
    int (*concurrent_work) () = nullptr;
    void (*set_mixed_restore) (int) = nullptr;

    static std::optional<AmpPluginStub>
    create (const std::filesystem::path &bundle)
    {
      AmpPluginStub stub;
      if (!stub.lib.load (utils::Utf8String::from_path (bundle / "amp.so")))
        return std::nullopt;
      stub.message_events = reinterpret_cast<decltype (stub.message_events)> (
        stub.lib.resolve ("amp_message_event_count"));
      if (stub.message_events == nullptr)
        return std::nullopt;
      stub.worker_responses = reinterpret_cast<decltype (stub.worker_responses)> (
        stub.lib.resolve ("amp_worker_response_count"));
      if (stub.worker_responses == nullptr)
        return std::nullopt;
      stub.worker_last_response =
        reinterpret_cast<decltype (stub.worker_last_response)> (
          stub.lib.resolve ("amp_worker_last_response"));
      if (stub.worker_last_response == nullptr)
        return std::nullopt;
      stub.last_freewheel = reinterpret_cast<decltype (stub.last_freewheel)> (
        stub.lib.resolve ("amp_last_freewheel"));
      if (stub.last_freewheel == nullptr)
        return std::nullopt;
      stub.float_window_end_runs =
        reinterpret_cast<decltype (stub.float_window_end_runs)> (
          stub.lib.resolve ("amp_float_window_end_run_count"));
      if (stub.float_window_end_runs == nullptr)
        return std::nullopt;
      stub.concurrent_work = reinterpret_cast<decltype (stub.concurrent_work)> (
        stub.lib.resolve ("amp_concurrent_work"));
      if (stub.concurrent_work == nullptr)
        return std::nullopt;
      stub.set_mixed_restore =
        reinterpret_cast<decltype (stub.set_mixed_restore)> (
          stub.lib.resolve ("amp_set_mixed_restore"));
      if (stub.set_mixed_restore == nullptr)
        return std::nullopt;
      return stub;
    }

  private:
    AmpPluginStub () = default;
  };

  /**
   * @brief Processes blocks until @p stub reports @p count worker
   * responses.
   *
   * Yields between blocks so the fixture's worker thread gets
   * scheduled even under parallel test load.
   *
   * @return True when the count was reached.
   */
  bool process_until_worker_responses (AmpPluginStub &stub, int count)
  {
    for (int i = 0; i < 1000; ++i)
      {
        if (stub.worker_responses () >= count)
          return true;
        process_blocks (1);
        std::this_thread::yield ();
      }
    return stub.worker_responses () >= count;
  }

  std::unique_ptr<utils::ObjectRegistry> registry_;
  std::unique_ptr<::testing::NiceMock<dsp::graph_test::MockTransport>>
                                                           mock_transport_;
  std::unique_ptr<dsp::TempoMap>                           tempo_map_;
  std::unique_ptr<QObject>                                 dispatcher_context_;
  std::unique_ptr<utils::MainThreadClosureDispatcher>      main_dispatcher_;
  std::shared_ptr<Lv2World>                                world_;
  std::unique_ptr<discovery::PluginCatalog>                plugin_catalog_;
  std::unique_ptr<Lv2Plugin>                               plugin_;
  std::shared_ptr<test_helpers::MockPluginHostWindowState> window_state_;
  dsp::graph::FinalizedGraph                               graph_;
};

// Ungrouped mono audio ports form one mono bus per flow, and the control
// input becomes a parameter carrying the port's range and unit
TEST_F (Lv2PluginTest, CreatesPortsAndParameterForAmp)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  EXPECT_EQ (
    plugin_->get_attached_audio_ports (dsp::PortFlow::Input).size (), 1);
  EXPECT_EQ (
    plugin_->get_attached_audio_ports (dsp::PortFlow::Output).size (), 1);
  EXPECT_EQ (
    plugin_->get_attached_audio_ports (dsp::PortFlow::Input)
      .front ()
      ->num_channels (),
    1);

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);
  const auto range = gain->range ();
  EXPECT_NEAR (range.convertFrom0To1 (0.f), -90.f, 0.001f);
  EXPECT_NEAR (range.convertFrom0To1 (1.f), 24.f, 0.001f);
  // The port default (0 dB) seeds the parameter's base value
  EXPECT_NEAR (gain->baseValue (), range.convertTo0To1 (0.f), 0.001f);
  EXPECT_TRUE (gain->automatable ());
}

// The plugin multiplies its input by the linear gain of the dB parameter
// value
TEST_F (Lv2PluginTest, AppliesGainParameterToAudio)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);

  // -6.0206 dB is a linear factor of 0.5
  gain->setBaseValue (gain->range ().convertTo0To1 (-6.0206f));
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 0.5f, 0.01f);
}

// The TTL state snapshot restores the control port value into both the
// instance and the Zrythm parameter
TEST_F (Lv2PluginTest, StateRoundTripRestoresGain)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);

  // 6.0206 dB is a linear factor of 2
  const auto doubled = gain->range ().convertTo0To1 (6.0206f);
  gain->setBaseValue (doubled);
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 2.f, 0.01f);

  const auto state = plugin_->save_state ();
  ASSERT_FALSE (state.empty ());

  gain->setBaseValue (gain->range ().convertTo0To1 (0.f));
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 1.f, 0.01f);

  EXPECT_TRUE (plugin_->load_state (state));
  EXPECT_NEAR (gain->baseValue (), doubled, 0.001f);
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 2.f, 0.01f);
}

// The saved state holds a parameter's own value for its control port,
// also while automation drives the port.
TEST_F (Lv2PluginTest, SavedStateTakesControlPortValuesFromTheParameters)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);

  // 6.0206 dB is a linear factor of 2, -6.0206 dB a factor of 0.5
  const auto knob = gain->range ().convertTo0To1 (6.0206f);
  const auto automated = gain->range ().convertTo0To1 (-6.0206f);
  gain->setBaseValue (knob);
  gain->set_automation_provider ([automated] (units::sample_t) {
    return automated;
  });

  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 0.5f, 0.01f);

  const auto state = plugin_->save_state ();
  ASSERT_FALSE (state.empty ());
  gain->unset_automation_provider ();

  ASSERT_TRUE (plugin_->load_state (state));
  EXPECT_NEAR (gain->baseValue (), knob, 0.001f);
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 2.f, 0.01f);
}

// A control input without a parameter is left out of the saved state:
// a project saved before the plugin exposed the port holds no
// parameter for it
TEST_F (Lv2PluginTest, SavedStateOmitsControlInputWithoutParameter)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2", /*prepare=*/false));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);

  nlohmann::json json;
  to_json (json, *plugin_);
  json["parameters"] =
    json.at ("parameters")
    | std::views::filter (
      [gain_uuid = gain->raw_uuid ()] (const nlohmann::json &param) {
        return param.get<QUuid> () != gain_uuid;
      })
    | std::ranges::to<nlohmann::json> ();

  auto restored = std::make_unique<Lv2Plugin> (
    *registry_, world_, std::function<units::sample_rate_t ()>{},
    std::function<units::sample_u32_t ()>{},
    test_helpers::make_mock_plugin_host_window_factory (window_state_));
  restored->set_plugin_catalog (*plugin_catalog_);
  from_json (json, *restored);

  // The restored plugin has a gain port without a parameter
  ASSERT_EQ (find_param_by_unique_id (*restored, "gain"sv), nullptr);

  const auto state = restored->save_state ();
  ASSERT_FALSE (state.empty ());
  const auto entries = utils::zip_utils::extract (
    utils::base64::decode (QByteArray::fromStdString (state)), 100, 1uz << 20);
  const auto ttl_it = std::ranges::find_if (entries, [] (const auto &entry) {
    return entry.path_ == "state.ttl";
  });
  ASSERT_NE (ttl_it, entries.end ());
  EXPECT_EQ (ttl_it->data_.toStdString ().find ("\"gain\""), std::string::npos);
}

// Files created by the plugin through state:makePath travel inside the
// state archive: the marker file written during save is read back during
// restore and surfaces as the output DC offset, both on the same
// instance and on a fresh instance (the blob is self-contained)
TEST_F (Lv2PluginTest, StateFilesSurviveRoundTrip)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("state-files.lv2"));

  // The gain port range is 0..1 linear; a value of 1 stores a marker
  // byte of 255
  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);
  gain->setBaseValue (gain->range ().convertTo0To1 (1.f));

  fill_input_with (1.f);
  process_blocks (1);
  // The state carried across the preparation re-instantiation was
  // saved with the default gain, so both restored marker bytes are 0
  EXPECT_NEAR (read_first_output_sample (), 0.f, 0.01f);

  const auto state = plugin_->save_state ();
  ASSERT_FALSE (state.empty ());

  // The archive holds exactly the TTL, the manifest lilv writes
  // alongside it, and the three state files: marker.bin written
  // during save, sub/runtime.bin created at instantiate time and
  // carried into the archive through lilv's path mapping, and
  // restored.bin created when the carried state was applied at
  // preparation
  const auto entries = utils::zip_utils::extract (
    utils::base64::decode (QByteArray::fromStdString (state)), 100, 1 << 20);
  const auto paths = [&entries] () {
    std::set<std::string> result;
    for (const auto &entry : entries)
      result.insert (entry.path_);
    return result;
  }();
  EXPECT_EQ (
    paths,
    (std::set<std::string>{
      "manifest.ttl", "marker.bin", "restored.bin", "state.ttl",
      "sub/runtime.bin" }));
  for (const auto * name : { "marker.bin", "restored.bin", "sub/runtime.bin" })
    {
      const auto it = std::ranges::find_if (entries, [name] (const auto &entry) {
        return entry.path_ == name;
      });
      ASSERT_NE (it, entries.end ());
      ASSERT_EQ (it->data_.size (), 1);
      EXPECT_EQ (static_cast<uint8_t> (it->data_[0]), 255) << name;
    }

  // The output is the sum of both restored marker bytes
  EXPECT_TRUE (plugin_->load_state (state));
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 510.f, 0.01f);

  // The file the plugin created during restore() through the
  // restore-scoped makePath is rooted like a runtime file: the next
  // saved state carries it inside the archive (with the byte
  // restore() wrote)
  const auto expect_restored_file = [] (const std::string &blob) {
    const auto archive_entries = utils::zip_utils::extract (
      utils::base64::decode (QByteArray::fromStdString (blob)), 100, 1 << 20);
    std::set<std::string> archive_paths;
    for (const auto &entry : archive_entries)
      archive_paths.insert (entry.path_);
    EXPECT_EQ (
      archive_paths,
      (std::set<std::string>{
        "manifest.ttl", "marker.bin", "restored.bin", "state.ttl",
        "sub/runtime.bin" }));
    const auto it =
      std::ranges::find_if (archive_entries, [] (const auto &entry) {
        return entry.path_ == "restored.bin";
      });
    ASSERT_NE (it, archive_entries.end ());
    ASSERT_EQ (it->data_.size (), 1);
    EXPECT_EQ (static_cast<uint8_t> (it->data_[0]), 255);
  };
  const auto state_after_restore = plugin_->save_state ();
  ASSERT_FALSE (state_after_restore.empty ());
  expect_restored_file (state_after_restore);

  // A fresh instance (whose session files are unrelated to the first
  // instance's) restores from the same blob
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("state-files.lv2"));
  EXPECT_TRUE (plugin_->load_state (state));
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 510.f, 0.01f);
  const auto fresh_state_after_restore = plugin_->save_state ();
  ASSERT_FALSE (fresh_state_after_restore.empty ());
  expect_restored_file (fresh_state_after_restore);
}

// Presets declared in the plugin's bundle are listed with their bank
// grouping and apply their port values to the instance
TEST_F (Lv2PluginTest, PresetListAndApply)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  // Entries are sorted by name; only the banked preset carries a group
  const auto entries = plugin_->presetEntries ();
  ASSERT_EQ (entries.size (), 3u);
  EXPECT_EQ (entries[0].name, QStringLiteral ("Boost"));
  EXPECT_EQ (entries[0].group, QStringLiteral ("Extra"));
  EXPECT_EQ (
    std::get<QString> (entries[0].id),
    QStringLiteral ("http://lv2plug.in/plugins/eg-amp#preset_boost"));
  EXPECT_EQ (entries[1].name, QStringLiteral ("Half"));
  EXPECT_TRUE (entries[1].group.isEmpty ());
  EXPECT_EQ (entries[2].name, QStringLiteral ("Muted"));
  EXPECT_TRUE (entries[2].group.isEmpty ());

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);

  // Selecting a preset applies its gain (6.0206 dB doubles the input)
  plugin_->setPresetIndex (0);
  EXPECT_EQ (plugin_->presetIndex (), 0);
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 2.f, 0.01f);

  // A host-side user edit marks the plugin dirty; selecting a preset
  // clears the flag again
  gain->setBaseValueByUser (gain->range ().convertTo0To1 (0.f));
  EXPECT_TRUE (plugin_->presetDirty ());
  plugin_->setPresetIndex (1);
  EXPECT_FALSE (plugin_->presetDirty ());
  EXPECT_EQ (plugin_->presetIndex (), 1);
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 0.5f, 0.01f);

  // Re-selecting the current preset re-applies it: an edit made after
  // the selection reverts to the preset value (-6.0206 dB halves)
  gain->setBaseValueByUser (gain->range ().convertTo0To1 (0.f));
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 1.f, 0.01f);
  plugin_->setPresetIndex (1);
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 0.5f, 0.01f);

  // A toggled port's boolean preset value applies as 1 (sratom reads
  // xsd:boolean literals as atom:Bool with a 32-bit integer body)
  plugin_->setPresetIndex (2);
  auto * mute = find_param_by_unique_id ("mute"sv);
  ASSERT_NE (mute, nullptr);
  EXPECT_NEAR (mute->baseValue (), mute->range ().convertTo0To1 (1.f), 0.001f);
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 1.f, 0.01f);
}

// Presets may live in a bundle of their own, separate from the plugin's
TEST_F (Lv2PluginTest, PresetFromSeparateBundleApplies)
{
  // The hosting world learns bundles lazily: the preset bundle must be
  // loaded into it for the plugin's preset lookup to see the bundle's
  // manifest
  world_->load_bundle (
    std::filesystem::path{ TEST_LV2_SEARCH_PATHS }
    / "test-instrument.preset.lv2");

  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("test-instrument.lv2"));

  const auto entries = plugin_->presetEntries ();
  ASSERT_EQ (entries.size (), 1u);
  EXPECT_EQ (entries[0].name, QStringLiteral ("Init"));
  EXPECT_EQ (
    std::get<QString> (entries[0].id),
    QStringLiteral ("https://lv2.zrythm.org/test-instrument/presets/init"));

  // Applying the preset sets its port value on the instance
  plugin_->setPresetIndex (0);
  auto * test_param = find_param_by_unique_id ("test"sv);
  ASSERT_NE (test_param, nullptr);
  EXPECT_NEAR (
    test_param->baseValue (), test_param->range ().convertTo0To1 (0.75f),
    0.001f);
}

// A plugin whose bundle declares a UI for the binary's window system
// reports a native UI; discovery must work without the UI binary
// existing (its .so is not part of the fixture)
TEST_F (Lv2PluginTest, NativeUiDiscoveryFollowsWidgetType)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("test-instrument.lv2"));
#if defined(Q_OS_LINUX)
  // The fixture declares an X11UI and Linux binaries use X11
  EXPECT_TRUE (plugin_->hasNativeUi ());
#else
  EXPECT_FALSE (plugin_->hasNativeUi ());
#endif

  // eg-fifths declares no UI at all
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-fifths.lv2"));
  EXPECT_FALSE (plugin_->hasNativeUi ());
}

#if defined(Q_OS_LINUX)

// A native UI session opens with the host window, relays the control
// values, and is torn down with the plugin
TEST_F (Lv2PluginTest, NativeUiSessionOpensWithHostWindow)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto stub_opt = AmpUiStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (stub_opt.has_value ());
  auto      &stub = *stub_opt;
  const auto inst_before = stub.instantiations ();
  const auto clean_before = stub.cleanups ();

  plugin_->setUiVisible (true);
  EXPECT_TRUE (pump_until ([&] {
    return stub.instantiations () > inst_before;
  }));
  EXPECT_EQ (stub.cleanups (), clean_before);
  EXPECT_TRUE (window_state_->visible);
  EXPECT_GE (window_state_->complete_native_embedding_calls, 1);
  // The UI declares ui:noUserResize, so the host window must not be
  // user-resizable
  EXPECT_FALSE (window_state_->resizable);

  // The idle pump sends the control shadow in full once (gain, mute)
  EXPECT_TRUE (pump_until ([&] { return stub.port_events () >= 2; }));

  // Hiding and re-showing the UI reuses the live session
  plugin_->setUiVisible (false);
  EXPECT_FALSE (window_state_->visible);
  plugin_->setUiVisible (true);
  EXPECT_TRUE (pump_until ([&] { return window_state_->visible; }));
  EXPECT_EQ (stub.cleanups (), clean_before);

  // Destroying the plugin tears the UI session down
  plugin_.reset ();
  EXPECT_GT (stub.cleanups (), clean_before);
}

// A control write from the UI rides the parameter path: the value is
// staged as a pending user edit and the flush applies it (which marks
// the preset dirty)
TEST_F (Lv2PluginTest, UiControlWriteRidesParameterPath)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto stub_opt = AmpUiStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (stub_opt.has_value ());
  auto &stub = *stub_opt;
  plugin_->setUiVisible (true);
  ASSERT_TRUE (pump_until ([&] { return stub.instantiations () >= 1; }));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);
  // The dirty flag is relative to the selected preset
  plugin_->setPresetIndex (0);
  ASSERT_FALSE (plugin_->presetDirty ());

  QSignalSpy edited_spy{ gain, &dsp::ProcessorParameter::baseValueEditedByUser };
  stub.write_gain (-6.0206f);
  // No flush has run yet: the staged value is not applied
  EXPECT_TRUE (edited_spy.isEmpty ());
  plugin_->flush_plugin_values ();
  EXPECT_EQ (edited_spy.count (), 1);
  EXPECT_NEAR (
    gain->baseValue (), gain->range ().convertTo0To1 (-6.0206f), 0.001f);
  EXPECT_TRUE (plugin_->presetDirty ());
}

// A control write from a thread other than the main thread cannot use
// the parameter path directly: the value rides the event ring (applied
// by the audio thread) and the parameter update is staged for the main
// thread flush
TEST_F (Lv2PluginTest, UiControlWriteFromOtherThreadRidesRingAndStagedParam)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto stub_opt = AmpUiStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (stub_opt.has_value ());
  auto &stub = *stub_opt;
  plugin_->setUiVisible (true);
  ASSERT_TRUE (pump_until ([&] { return stub.instantiations () >= 1; }));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);
  // The dirty flag is relative to the selected preset
  plugin_->setPresetIndex (0);
  ASSERT_FALSE (plugin_->presetDirty ());
  const auto initial_0_to_1 = gain->baseValue ();

  fill_input_with (1.f);
  {
    std::jthread writer ([&] { stub.write_gain (-20.f); });
  }
  // No event processing has happened since the write: the staged
  // parameter edit cannot have been applied, so the audio path can
  // only see the value through the ring
  EXPECT_NEAR (gain->baseValue (), initial_0_to_1, 0.001f);
  process_blocks (1);
  // The fixture amp maps -20 dB to a 0.1 coefficient
  EXPECT_NEAR (read_first_output_sample (), 0.1f, 0.001f);

  // The flush applies the staged edit as a user edit on the main
  // thread
  plugin_->flush_plugin_values ();
  EXPECT_TRUE (plugin_->presetDirty ());
  EXPECT_NEAR (gain->baseValue (), gain->range ().convertTo0To1 (-20.f), 0.001f);
}

// A UI edit bracketed by touch events is attributed as a user gesture:
// the grab and release reach the parameter as gesture begin/end, and
// the flushed value reports as a user edit
TEST_F (Lv2PluginTest, TouchUiEditsAreAttributedAsUserEdits)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto stub_opt = AmpUiStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (stub_opt.has_value ());
  auto &stub = *stub_opt;
  plugin_->setUiVisible (true);
  ASSERT_TRUE (pump_until ([&] { return stub.instantiations () >= 1; }));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);

  QSignalSpy gesture_started_spy{
    gain, &dsp::ProcessorParameter::userGestureStarted
  };
  QSignalSpy gesture_finished_spy{
    gain, &dsp::ProcessorParameter::userGestureFinished
  };
  QSignalSpy edited_spy{ gain, &dsp::ProcessorParameter::baseValueEditedByUser };

  stub.touch_gain (1);
  stub.write_gain (-6.0206f);
  stub.touch_gain (0);

  // The gesture notifications ride the main-thread dispatcher
  EXPECT_TRUE (pump_until ([&] {
    return gesture_started_spy.count () >= 1 && gesture_finished_spy.count () >= 1;
  }));
  plugin_->flush_plugin_values ();
  EXPECT_EQ (edited_spy.count (), 1);
  EXPECT_NEAR (
    gain->baseValue (), gain->range ().convertTo0To1 (-6.0206f), 0.001f);
}

// Writes arriving between a touch pair at drag event rate coalesce
// into one user edit per flush: the flush applies the last reported
// value once and consumes the pending slot
TEST_F (Lv2PluginTest, TouchUiEditsCoalesceIntoOneUserEditPerFlush)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto stub_opt = AmpUiStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (stub_opt.has_value ());
  auto &stub = *stub_opt;
  plugin_->setUiVisible (true);
  ASSERT_TRUE (pump_until ([&] { return stub.instantiations () >= 1; }));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);

  QSignalSpy edited_spy{ gain, &dsp::ProcessorParameter::baseValueEditedByUser };

  stub.touch_gain (1);
  for (const auto db : { -10.f, -5.f, 0.f, 6.f, 12.f })
    {
      stub.write_gain (db);
    }
  stub.touch_gain (0);

  plugin_->flush_plugin_values ();
  EXPECT_EQ (edited_spy.count (), 1);
  EXPECT_NEAR (gain->baseValue (), gain->range ().convertTo0To1 (12.f), 0.001f);
  // The pending slot is consumed: a second flush applies nothing
  plugin_->flush_plugin_values ();
  EXPECT_EQ (edited_spy.count (), 1);
}

// Touch notifications from a thread other than the main thread open
// and close the gesture like main-thread ones
TEST_F (Lv2PluginTest, TouchFromOtherThreadOpensGestures)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto stub_opt = AmpUiStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (stub_opt.has_value ());
  auto &stub = *stub_opt;
  plugin_->setUiVisible (true);
  ASSERT_TRUE (pump_until ([&] { return stub.instantiations () >= 1; }));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);

  QSignalSpy gesture_started_spy{
    gain, &dsp::ProcessorParameter::userGestureStarted
  };
  QSignalSpy gesture_finished_spy{
    gain, &dsp::ProcessorParameter::userGestureFinished
  };

  {
    std::jthread toucher ([&] {
      stub.touch_gain (1);
      stub.write_gain (0.f);
      stub.touch_gain (0);
    });
  }

  EXPECT_TRUE (pump_until ([&] {
    return gesture_started_spy.count () >= 1 && gesture_finished_spy.count () >= 1;
  }));
  plugin_->flush_plugin_values ();
  EXPECT_NEAR (gain->baseValue (), gain->range ().convertTo0To1 (0.f), 0.001f);
}

// Unbalanced touch events are ignored: a release without a preceding
// grab and a second grab while the gesture is open change nothing,
// and a balanced pair still reports exactly one gesture
TEST_F (Lv2PluginTest, UnbalancedTouchEventsAreIgnored)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto stub_opt = AmpUiStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (stub_opt.has_value ());
  auto &stub = *stub_opt;
  plugin_->setUiVisible (true);
  ASSERT_TRUE (pump_until ([&] { return stub.instantiations () >= 1; }));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);

  QSignalSpy gesture_started_spy{
    gain, &dsp::ProcessorParameter::userGestureStarted
  };
  QSignalSpy gesture_finished_spy{
    gain, &dsp::ProcessorParameter::userGestureFinished
  };
  QSignalSpy edited_spy{ gain, &dsp::ProcessorParameter::baseValueEditedByUser };

  stub.touch_gain (0);
  stub.touch_gain (1);
  stub.touch_gain (1);
  stub.write_gain (6.f);
  stub.touch_gain (0);

  EXPECT_TRUE (pump_until ([&] { return gesture_finished_spy.count () >= 1; }));
  EXPECT_EQ (gesture_started_spy.count (), 1);
  EXPECT_EQ (gesture_finished_spy.count (), 1);
  plugin_->flush_plugin_values ();
  EXPECT_EQ (edited_spy.count (), 1);
  EXPECT_NEAR (gain->baseValue (), gain->range ().convertTo0To1 (6.f), 0.001f);
}

// An open touch gesture is closed when the plugin's resources are
// released: the user gesture must not outlive the plugin
TEST_F (Lv2PluginTest, OpenTouchGestureIsClosedOnRelease)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto stub_opt = AmpUiStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (stub_opt.has_value ());
  auto &stub = *stub_opt;
  plugin_->setUiVisible (true);
  ASSERT_TRUE (pump_until ([&] { return stub.instantiations () >= 1; }));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);

  QSignalSpy gesture_started_spy{
    gain, &dsp::ProcessorParameter::userGestureStarted
  };
  QSignalSpy gesture_finished_spy{
    gain, &dsp::ProcessorParameter::userGestureFinished
  };

  stub.touch_gain (1);
  EXPECT_TRUE (pump_until ([&] { return gesture_started_spy.count () >= 1; }));

  plugin_->release_resources ();
  EXPECT_TRUE (pump_until ([&] { return gesture_finished_spy.count () >= 1; }));
}

// A UI atom written to a scratch atom input is delivered to the plugin
// once: the scratch sequence is re-forged every chunk, so a delivered
// atom is not redelivered on later chunks, and atoms do not outlive
// their session: blocks processed after the session ended re-deliver
// nothing
TEST_F (Lv2PluginTest, UiAtomToScratchPortIsDeliveredOnce)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto ui_stub_opt = AmpUiStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (ui_stub_opt.has_value ());
  auto &ui_stub = *ui_stub_opt;
  auto  plugin_stub_opt = AmpPluginStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (plugin_stub_opt.has_value ());
  auto &plugin_stub = *plugin_stub_opt;
  plugin_->setUiVisible (true);
  ASSERT_TRUE (pump_until ([&] { return ui_stub.instantiations () >= 1; }));
  const auto deliveries_before = plugin_stub.message_events ();

  ui_stub.write_message ();
  process_blocks (1);
  EXPECT_EQ (plugin_stub.message_events (), deliveries_before + 1);

  // Closing the UI from idle() keeps the plugin instantiated and
  // processing without a session
  const auto clean_after_delivery = ui_stub.cleanups ();
  ui_stub.set_close_on_idle ();
  ASSERT_TRUE (pump_until ([&] {
    return ui_stub.cleanups () > clean_after_delivery;
  }));

  process_blocks (2);
  EXPECT_EQ (plugin_stub.message_events (), deliveries_before + 1);
}

// A rising edge on a trigger port (the host resets trigger ports to
// their default after each run) schedules exactly one worker job;
// later cycles without a new edge schedule nothing
TEST_F (Lv2PluginTest, WorkerJobsFollowTriggerPortEdges)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));
  auto plugin_stub_opt = AmpPluginStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (plugin_stub_opt.has_value ());
  auto &plugin_stub = *plugin_stub_opt;

  // Wait for the activate probe so it cannot interleave with the
  // edge assertions below
  const auto target_responses = plugin_stub.worker_responses () + 1;
  ASSERT_TRUE (process_until_worker_responses (plugin_stub, target_responses));
  ASSERT_FLOAT_EQ (plugin_stub.worker_last_response (), 6.f);

  auto * trigger = find_param_by_unique_id ("trigger"sv);
  ASSERT_NE (trigger, nullptr);

  trigger->setBaseValue (trigger->range ().convertTo0To1 (1.f));
  ASSERT_TRUE (
    process_until_worker_responses (plugin_stub, target_responses + 1));
  EXPECT_FLOAT_EQ (plugin_stub.worker_last_response (), 2.f);

  // The reset after each run keeps the port low: no further jobs
  process_blocks (10);
  EXPECT_EQ (plugin_stub.worker_responses (), target_responses + 1);

  // A fresh edge after a low cycle schedules another job
  trigger->setBaseValue (trigger->range ().convertTo0To1 (0.f));
  process_blocks (1);
  trigger->setBaseValue (trigger->range ().convertTo0To1 (1.f));
  ASSERT_TRUE (
    process_until_worker_responses (plugin_stub, target_responses + 2));
  EXPECT_EQ (plugin_stub.worker_responses (), target_responses + 2);
}

// Work scheduled from activate() must already find the worker
// running: the job is processed and its response delivered
TEST_F (Lv2PluginTest, WorkScheduledDuringActivateIsProcessed)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));
  auto plugin_stub_opt = AmpPluginStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (plugin_stub_opt.has_value ());
  auto &plugin_stub = *plugin_stub_opt;

  ASSERT_TRUE (process_until_worker_responses (
    plugin_stub, plugin_stub.worker_responses () + 1));
  EXPECT_FLOAT_EQ (plugin_stub.worker_last_response (), 6.f);
}

// In offline mode the worker runs inline: a job scheduled during a
// cycle is answered within the same cycle, without waiting for the
// worker thread
TEST_F (Lv2PluginTest, WorkerRunsInlineInOfflineMode)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));
  auto plugin_stub_opt = AmpPluginStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (plugin_stub_opt.has_value ());
  auto &plugin_stub = *plugin_stub_opt;

  // Wait for the activate probe so it cannot interleave with the
  // inline assertions below
  const auto probe_target = plugin_stub.worker_responses () + 1;
  ASSERT_TRUE (process_until_worker_responses (plugin_stub, probe_target));
  ASSERT_FLOAT_EQ (plugin_stub.worker_last_response (), 6.f);

  auto * trigger = find_param_by_unique_id ("trigger"sv);
  ASSERT_NE (trigger, nullptr);

  plugin_->set_offline_mode (true);
  trigger->setBaseValue (trigger->range ().convertTo0To1 (1.f));
  process_blocks (1);
  plugin_->set_offline_mode (false);

  EXPECT_EQ (plugin_stub.worker_responses (), probe_target + 1);
  EXPECT_FLOAT_EQ (plugin_stub.worker_last_response (), 2.f);
}

// Work scheduled from the plugin's set_state() runs to completion
// before the restore returns, without any processing cycle
TEST_F (Lv2PluginTest, WorkScheduledDuringStateRestoreIsCompletedInline)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));
  auto plugin_stub_opt = AmpPluginStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (plugin_stub_opt.has_value ());
  auto &plugin_stub = *plugin_stub_opt;

  const auto state = plugin_->save_state ();
  EXPECT_FALSE (state.empty ());

  // set_state schedules through the restore feature array: the job
  // completes before the restore returns
  const auto responses_before = plugin_stub.worker_responses ();
  EXPECT_TRUE (plugin_->load_state (state));
  EXPECT_EQ (plugin_stub.worker_responses (), responses_before + 1);
  EXPECT_FLOAT_EQ (plugin_stub.worker_last_response (), 8.f);
}

// work() calls from the worker thread and from inline restore
// execution never overlap, even when set_state schedules through both
// schedule features at once
TEST_F (Lv2PluginTest, ConcurrentWorkDuringRestoreIsSerialized)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));
  auto plugin_stub_opt = AmpPluginStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (plugin_stub_opt.has_value ());
  auto &plugin_stub = *plugin_stub_opt;

  const auto state = plugin_->save_state ();
  EXPECT_FALSE (state.empty ());

  // The cached-feature job holds work() open: the inline job scheduled
  // right after overlaps it unless the host serializes work() calls
  plugin_stub.set_mixed_restore (1);
  const auto responses_before = plugin_stub.worker_responses ();
  EXPECT_TRUE (plugin_->load_state (state));
  plugin_stub.set_mixed_restore (0);

  // The inline job completes during the restore; the worker-thread
  // job's response is delivered in the next cycle
  EXPECT_EQ (plugin_stub.worker_responses (), responses_before + 1);
  EXPECT_FLOAT_EQ (plugin_stub.worker_last_response (), 8.f);
  ASSERT_TRUE (
    process_until_worker_responses (plugin_stub, responses_before + 2));
  EXPECT_FLOAT_EQ (plugin_stub.worker_last_response (), 12.f);
  EXPECT_EQ (plugin_stub.concurrent_work (), 0);
}

// Entering offline mode drains queued worker requests: a job
// scheduled by the previous cycle is completed before the offline
// session starts, and the next cycle delivers its response
TEST_F (Lv2PluginTest, OfflineTransitionDrainsPendingWorkerRequests)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));
  auto plugin_stub_opt = AmpPluginStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (plugin_stub_opt.has_value ());
  auto &plugin_stub = *plugin_stub_opt;

  // Wait for the activate probe so it cannot interleave below
  const auto probe_target = plugin_stub.worker_responses () + 1;
  ASSERT_TRUE (process_until_worker_responses (plugin_stub, probe_target));
  ASSERT_FLOAT_EQ (plugin_stub.worker_last_response (), 6.f);

  auto * trigger = find_param_by_unique_id ("trigger"sv);
  ASSERT_NE (trigger, nullptr);

  // One cycle applies the value and queues the job; the worker may
  // complete it during the same cycle (responses are delivered after
  // run()) or it may still be queued here
  trigger->setBaseValue (trigger->range ().convertTo0To1 (1.f));
  process_blocks (1);
  EXPECT_LE (plugin_stub.worker_responses (), probe_target + 1);

  plugin_->set_offline_mode (true);
  plugin_->set_offline_mode (false);

  process_blocks (1);
  EXPECT_EQ (plugin_stub.worker_responses (), probe_target + 1);
  EXPECT_FLOAT_EQ (plugin_stub.worker_last_response (), 2.f);
}

// The freeWheeling-designated port is host-driven: no parameter is
// created for it, it reads 0 during live processing, and it reads 1
// while the plugin renders offline
TEST_F (Lv2PluginTest, FreewheelDesignatedPortSignalsOfflineMode)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));
  auto plugin_stub_opt = AmpPluginStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (plugin_stub_opt.has_value ());
  auto &plugin_stub = *plugin_stub_opt;

  EXPECT_EQ (find_param_by_unique_id ("freewheel"sv), nullptr);

  process_blocks (1);
  EXPECT_FLOAT_EQ (plugin_stub.last_freewheel (), 0.f);

  plugin_->set_offline_mode (true);
  process_blocks (1);
  EXPECT_FLOAT_EQ (plugin_stub.last_freewheel (), 1.f);
  plugin_->set_offline_mode (false);

  process_blocks (1);
  EXPECT_FLOAT_EQ (plugin_stub.last_freewheel (), 0.f);
}

// end_run() is optional worker interface data: a plugin shipping none
// processes normally, and a plugin shipping it has it called after
// every run cycle, with or without scheduled work
TEST_F (Lv2PluginTest, WorkerEndRunIsOptionalAndRunsEveryCycle)
{
  // The main plugin ships no end_run
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));
  fill_input_with (1.f);
  process_blocks (3);

  // The float-window twin counts its end_run calls: one per cycle
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2", true, true, 1));
  auto plugin_stub_opt = AmpPluginStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (plugin_stub_opt.has_value ());
  auto      &plugin_stub = *plugin_stub_opt;
  const auto end_runs_before = plugin_stub.float_window_end_runs ();

  fill_input_with (1.f);
  process_blocks (3);
  EXPECT_EQ (plugin_stub.float_window_end_runs (), end_runs_before + 3);
}

// Control values relayed to the UI make it schedule worker jobs through
// its work:schedule feature; the idle pump runs the jobs and delivers
// the responses back to the UI
TEST_F (Lv2PluginTest, UiWorkerJobsArePumpedByIdle)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto ui_stub_opt = AmpUiStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (ui_stub_opt.has_value ());
  auto &ui_stub = *ui_stub_opt;

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);
  gain->setBaseValue (gain->range ().convertTo0To1 (-6.0206f));
  // The relay sends the control buffers, so the change must reach the
  // buffer before the session opens
  process_blocks (1);

  plugin_->setUiVisible (true);
  ASSERT_TRUE (pump_until ([&] { return ui_stub.instantiations () >= 1; }));

  // The initial relay carries the gain value; the job's doubled
  // response arrives through the idle pump
  ASSERT_TRUE (pump_until ([&] {
    return ui_stub.worker_responses () >= 1
           && std::abs (ui_stub.last_worker_response () + 6.0206f * 2.f) < 0.01f;
  }));
  EXPECT_NEAR (ui_stub.last_worker_response (), -6.0206f * 2.f, 0.01f);
}

// A sample-rate change re-creates the instance, so the UI (which holds
// the instance handle) dies with the old instance and is re-opened for
// the new one
TEST_F (Lv2PluginTest, SampleRateChangeRestoresUiSession)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto stub_opt = AmpUiStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (stub_opt.has_value ());
  auto &stub = *stub_opt;
  plugin_->setUiVisible (true);
  ASSERT_TRUE (pump_until ([&] { return stub.instantiations () >= 1; }));
  const auto inst_after_show = stub.instantiations ();
  const auto clean_after_show = stub.cleanups ();

  plugin_->prepare_for_processing (
    units::sample_rate (96000), units::samples (256));
  EXPECT_GT (stub.cleanups (), clean_after_show);
  EXPECT_TRUE (pump_until ([&] {
    return stub.instantiations () > inst_after_show;
  }));
  EXPECT_TRUE (window_state_->visible);
  EXPECT_GE (window_state_->complete_native_embedding_calls, 2);
}

// Releasing the resources (every hard graph rechain does) keeps the UI
// session alive: only the instance is deactivated
TEST_F (Lv2PluginTest, ReleaseResourcesKeepsUiSessionAlive)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto stub_opt = AmpUiStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (stub_opt.has_value ());
  auto &stub = *stub_opt;
  plugin_->setUiVisible (true);
  ASSERT_TRUE (pump_until ([&] { return stub.instantiations () >= 1; }));
  const auto inst_after_show = stub.instantiations ();
  const auto clean_after_show = stub.cleanups ();

  plugin_->release_resources ();
  EXPECT_EQ (stub.cleanups (), clean_after_show);
  EXPECT_EQ (stub.instantiations (), inst_after_show);
  EXPECT_TRUE (window_state_->visible);

  // Re-preparation reactivates the instance without disturbing the UI
  plugin_->prepare_for_processing (
    units::sample_rate (48000), units::samples (256));
  EXPECT_EQ (stub.instantiations (), inst_after_show);
  EXPECT_EQ (stub.cleanups (), clean_after_show);
}

// A UI that declares ui:showInterface opens its own window when no host
// window is available for embedding: show() and hide() drive it
TEST_F (Lv2PluginTest, ShowInterfaceUiOpensWithoutHostWindow)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin (
    "eg-amp.lv2", true, true, 1,
    [] (Plugin &) -> std::unique_ptr<PluginHostWindow> { return nullptr; }));
  ASSERT_NE (
    plugin_->get_name ().view ().find ("Float Window"), std::string_view::npos)
    << "Bundle plugin order changed: index 1 is not the float-window amp";

  auto stub_opt = AmpUiStub::create (bundle_path ("eg-amp.lv2"));
  ASSERT_TRUE (stub_opt.has_value ());
  auto      &stub = *stub_opt;
  const auto inst_before = stub.instantiations ();
  const auto shows_before = stub.show_calls ();
  const auto hides_before = stub.hide_calls ();
  const auto clean_before = stub.cleanups ();

  plugin_->setUiVisible (true);
  EXPECT_TRUE (pump_until ([&] {
    return stub.instantiations () > inst_before;
  }));
  EXPECT_GT (stub.show_calls (), shows_before);
  EXPECT_FALSE (window_state_->visible);
  EXPECT_EQ (window_state_->complete_native_embedding_calls, 0);

  // Hiding drives hide() and keeps the session alive
  plugin_->setUiVisible (false);
  EXPECT_GT (stub.hide_calls (), hides_before);
  EXPECT_EQ (stub.cleanups (), clean_before);

  // Re-showing drives show() on the live session
  const auto shows_after_hide = stub.show_calls ();
  plugin_->setUiVisible (true);
  EXPECT_TRUE (pump_until ([&] {
    return stub.show_calls () > shows_after_hide;
  }));
  EXPECT_EQ (stub.cleanups (), clean_before);

  // Destroying the plugin tears the UI session down
  plugin_.reset ();
  EXPECT_GT (stub.cleanups (), clean_before);
}

#endif // Q_OS_LINUX

// A change of the processing sample rate re-instantiates the plugin,
// carrying the current state over
TEST_F (Lv2PluginTest, SampleRateChangeCarriesStateOver)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);
  gain->setBaseValue (gain->range ().convertTo0To1 (6.0206f));
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 2.f, 0.01f);

  plugin_->prepare_for_processing (
    units::sample_rate (44100), units::samples (256));
  rebuild_graph ();

  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 2.f, 0.01f);
}

// Without the ability to pause processing, a stale instance is kept and
// blocks larger than the block length it was created for are dropped
// with zeroed output instead of running past its buffers; the dropped
// chunk only zeroes its own window of the cycle
TEST_F (Lv2PluginTest, OversizedBlocksAreDroppedOnAStaleInstance)
{
  // Prepared with pause callbacks first, so ports pair with the
  // instance's buses and audio routes to the engine buffers
  ASSERT_NO_FATAL_FAILURE (load_test_plugin (
    "eg-amp.lv2", /*prepare=*/true, /*pause_callbacks=*/true));

  // Dropping the pause callbacks keeps further re-instantiations from
  // running: the 256-frame instance is kept when preparation moves to
  // 4096-frame blocks
  plugin_->set_main_thread_services (
    *main_dispatcher_, PluginHostMainThreadCallbacks{});
  plugin_->prepare_for_processing (
    units::sample_rate (48000), units::samples (4096));
  rebuild_graph ();

  // A block within the stale instance's bounds is processed normally
  // (the default 0 dB gain passes the input through)
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 1.f, 0.01f);

  fill_input_with (1.f);
  const dsp::graph::ProcessBlockInfo time_nfo{
    .transport_position_ = units::samples (0),
    .buffer_offset_ = units::samples (256),
    .nframes_ = units::samples (3840),
  };
  plugin_->process_block (
    test_helpers::wiring_of (graph_, *plugin_), time_nfo, *mock_transport_,
    *tempo_map_);

  // The output the first chunk wrote survives the dropped chunk
  EXPECT_NEAR (read_first_output_sample (), 1.f, 0.01f);
}

// MIDI input is forged into the atom sequence and MIDI output is parsed
// back: eg-fifths transposes notes by a perfect fifth (7 semitones)
TEST_F (Lv2PluginTest, FifthsTransposesMidiNotes)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-fifths.lv2"));

  auto * midi_in = midi_in_port ();
  ASSERT_NE (midi_in, nullptr);
  auto * midi_out = midi_out_port ();
  ASSERT_NE (midi_out, nullptr);

  const auto note_on =
    dsp::midi_event::make_note_on (0, 60, 100, units::samples (0u));
  midi_in->buffer_.push_back (note_on.time_, note_on.data ());

  process_blocks (1);

  bool found_transposed = false;
  for (const auto &ev : midi_out->buffer_)
    {
      const auto data = ev.data ();
      if (data.size () == 3 && (data[0] & 0xF0) == 0x90 && data[1] == 67)
        {
          found_transposed = true;
          break;
        }
    }
  EXPECT_TRUE (found_transposed) << "No transposed note-on found in the output";
}

// Default state values for CV inputs do not alias control input buffers
TEST_F (Lv2PluginTest, DefaultStateIgnoresCvInputValues)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("cv-state.lv2"));

  EXPECT_FALSE (plugin_->save_state ().empty ());
}

// eg-sampler (an unmodified upstream plugin) requires the
// state:loadDefaultState feature: the default state's sample file is
// loaded through the worker extension, and a note-on plays it back
TEST_F (Lv2PluginTest, SamplerDefaultStateLoadsAndPlaysSample)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-sampler.lv2"));

  // The default state ran through the plugin's state interface, which
  // loaded click.wav: the saved state records the sample path
  EXPECT_FALSE (plugin_->save_state ().empty ());

  auto * midi_in = midi_in_port ();
  ASSERT_NE (midi_in, nullptr);
  auto * audio_out = first_audio_port (dsp::PortFlow::Output);
  ASSERT_NE (audio_out, nullptr);
  ASSERT_NE (audio_out->buffers (), nullptr);

  const auto note_on =
    dsp::midi_event::make_note_on (0, 60, 100, units::samples (0u));
  midi_in->buffer_.push_back (note_on.time_, note_on.data ());

  float peak = 0.f;
  for (const auto _ : std::views::iota (0, 8))
    {
      process_blocks (1);
      const auto * data = audio_out->buffers ()->getReadPointer (0);
      for (const auto i : std::views::iota (0, 256))
        {
          peak = std::max (peak, std::abs (data[i]));
        }
    }
  EXPECT_GT (peak, 0.01f) << "The default-state sample produced silence";
}

// A patch:writable parameter is exposed as a plugin parameter whose
// changes reach the plugin as patch:Set messages on the control
// sequence: eg-sampler's gain scales its output
TEST_F (Lv2PluginTest, SamplerPatchGainParameterScalesOutput)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-sampler.lv2"));

  constexpr std::string_view gain_uri =
    "http://lv2plug.in/ns/ext/parameters#gain";
  auto * gain = find_param_by_unique_id (gain_uri);
  ASSERT_NE (gain, nullptr);
  // The parameters ontology declares a -20..+20 dB range with 0 dB
  // (normalized 0.5) as the default
  EXPECT_NEAR (gain->baseValue (), 0.5f, 0.001f);

  auto * audio_out = first_audio_port (dsp::PortFlow::Output);
  ASSERT_NE (audio_out, nullptr);
  ASSERT_NE (audio_out->buffers (), nullptr);
  auto * midi_in = midi_in_port ();
  ASSERT_NE (midi_in, nullptr);
  const auto note_on =
    dsp::midi_event::make_note_on (0, 60, 100, units::samples (0u));
  midi_in->buffer_.push_back (note_on.time_, note_on.data ());

  const auto peak_of_next_blocks = [&] (int num_blocks) {
    float peak = 0.f;
    for (const auto _ : std::views::iota (0, num_blocks))
      {
        process_blocks (1);
        const auto * data = audio_out->buffers ()->getReadPointer (0);
        for (const auto i : std::views::iota (0, 256))
          {
            peak = std::max (peak, std::abs (data[i]));
          }
      }
    return peak;
  };

  // The buffered note-on replays the sample on every block
  const auto unity_peak = peak_of_next_blocks (4);
  EXPECT_GT (unity_peak, 0.01f);

  // Minimum gain (-20 dB) plays at a tenth of the amplitude
  gain->setBaseValueByUser (0.f);
  const auto quiet_peak = peak_of_next_blocks (4);
  EXPECT_LT (quiet_peak, 0.3f * unity_peak);
}

// A saved state round-trips into a fresh instance: the sample comes
// back through the state files, and the patch parameter through the
// plugin's notify messages
TEST_F (Lv2PluginTest, SamplerStateRoundTripsIntoNewInstance)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-sampler.lv2"));

  constexpr std::string_view gain_uri =
    "http://lv2plug.in/ns/ext/parameters#gain";
  auto * gain = find_param_by_unique_id (gain_uri);
  ASSERT_NE (gain, nullptr);
  gain->setBaseValueByUser (0.75f);
  process_blocks (1);
  const auto state = plugin_->save_state ();
  ASSERT_FALSE (state.empty ());

  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-sampler.lv2"));
  EXPECT_TRUE (plugin_->load_state (state));

  auto * reloaded_gain = find_param_by_unique_id (gain_uri);
  ASSERT_NE (reloaded_gain, nullptr);
  // The plugin reports the restored gain back through its notify port;
  // the flush applies it as value synchronization, not a user edit
  QSignalSpy user_edits{
    reloaded_gain, &dsp::ProcessorParameter::baseValueEditedByUser
  };
  process_blocks (1);
  plugin_->flush_plugin_values ();
  EXPECT_GT (reloaded_gain->baseValue (), 0.7f);
  EXPECT_TRUE (user_edits.isEmpty ());

  auto * midi_in = midi_in_port ();
  ASSERT_NE (midi_in, nullptr);
  auto * audio_out = first_audio_port (dsp::PortFlow::Output);
  ASSERT_NE (audio_out, nullptr);
  const auto note_on =
    dsp::midi_event::make_note_on (0, 60, 100, units::samples (0u));
  midi_in->buffer_.push_back (note_on.time_, note_on.data ());

  float peak = 0.f;
  for (const auto _ : std::views::iota (0, 8))
    {
      process_blocks (1);
      const auto * data = audio_out->buffers ()->getReadPointer (0);
      for (const auto i : std::views::iota (0, 256))
        {
          peak = std::max (peak, std::abs (data[i]));
        }
    }
  EXPECT_GT (peak, 0.01f) << "The reloaded sample produced silence";
}

// The input port supports both MIDI and time:Position: both arrive in
// the same sequence, and the position's framesPerSecond property is an
// atom:Float frame-timed event (the fixture emits it as a DC offset of
// frames-per-second / sample-rate)
TEST_F (Lv2PluginTest, PositionFramesPerSecondIsDeliveredAsFloat)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("pos-probe.lv2"));

  process_blocks (1);

  EXPECT_NEAR (read_first_output_sample (), 1.f, 0.001f);
}

// A control port annotated units:degree maps to the degrees parameter
// unit
TEST_F (Lv2PluginTest, DegreeUnitIsMapped)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("pos-probe.lv2"));

  auto * degree = find_param_by_unique_id ("degree"sv);
  ASSERT_NE (degree, nullptr);
  EXPECT_EQ (degree->range ().unit_, dsp::ParameterRange::Unit::Degrees);
}

// A plugin with separate MIDI and time:Position atom inputs receives
// the position on its own port (the fixture emits frames-per-second /
// sample-rate as DC)
TEST_F (Lv2PluginTest, SeparateTimePortReceivesPosition)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin (
    "pos-probe.lv2", /*prepare=*/true, /*pause_callbacks=*/true,
    /*plugin_index=*/1));

  process_blocks (1);

  EXPECT_NEAR (read_first_output_sample (), 1.f, 0.001f);
}

// A negative latency report is ignored
TEST_F (Lv2PluginTest, NegativeLatencyReportIsIgnored)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin (
    "pos-probe.lv2", /*prepare=*/true, /*pause_callbacks=*/true,
    /*plugin_index=*/1));

  process_blocks (1);

  EXPECT_EQ (plugin_->get_single_playback_latency (), units::samples (0u));
}

// An rsz:minimumSize declaration sizes the input sequence buffer: a
// dense event stream larger than the default capacity is delivered in
// full (the fixture adds the MIDI event count to its DC offset)
TEST_F (Lv2PluginTest, MinimumSizeDeclarationBuffersDenseEventStreams)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin (
    "pos-probe.lv2", /*prepare=*/true, /*pause_callbacks=*/true,
    /*plugin_index=*/1));

  auto * midi_in = midi_in_port ();
  ASSERT_NE (midi_in, nullptr);
  // The fixture echoes received events to its MIDI output, so both
  // engine-side MIDI buffers are prepared for the full stream upfront
  auto * midi_out = midi_out_port ();
  ASSERT_NE (midi_out, nullptr);

  // 2000 note-on events (19 bytes forged each) exceed the default
  // 16 KiB capacity but fit the declared 64 KiB
  constexpr auto num_events = 2000;
  const auto     note_on =
    dsp::midi_event::make_note_on (0, 60, 100, units::samples (0u));
  midi_in->buffer_.reserve (
    num_events * (dsp::MidiEventBuffer::kHeaderSize + note_on.data ().size ()));
  midi_out->buffer_.reserve (
    num_events * (dsp::MidiEventBuffer::kHeaderSize + note_on.data ().size ()));
  for (const auto _ : std::views::iota (0, num_events))
    {
      midi_in->buffer_.push_back (note_on.time_, note_on.data ());
    }

  process_blocks (1);

  // 1 is the position DC (frames per second / sample rate)
  EXPECT_NEAR (read_first_output_sample (), 1.f + num_events, 0.001f);
}

// An rsz:minimumSize declaration also sizes the routed output sequence
// buffer: the fixture echoes every received MIDI event into an output
// buffer sized by its own declaration
TEST_F (Lv2PluginTest, EchoedDenseOutputStreamFitsDeclaredMinimumSize)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin (
    "pos-probe.lv2", /*prepare=*/true, /*pause_callbacks=*/true,
    /*plugin_index=*/1));

  auto * midi_in = midi_in_port ();
  ASSERT_NE (midi_in, nullptr);
  auto * midi_out = midi_out_port ();
  ASSERT_NE (midi_out, nullptr);

  constexpr auto num_events = 2000;
  const auto     note_on =
    dsp::midi_event::make_note_on (0, 60, 100, units::samples (0u));
  // Both engine-side MIDI buffers are prepared for the full stream
  // upfront like an engine would
  midi_in->buffer_.reserve (
    num_events * (dsp::MidiEventBuffer::kHeaderSize + note_on.data ().size ()));
  midi_out->buffer_.reserve (
    num_events * (dsp::MidiEventBuffer::kHeaderSize + note_on.data ().size ()));
  for (const auto _ : std::views::iota (0, num_events))
    {
      midi_in->buffer_.push_back (note_on.time_, note_on.data ());
    }

  process_blocks (1);

  EXPECT_EQ (midi_out->buffer_.size (), num_events);
}

// A MIDI event larger than the sequence buffer is skipped whole, so the
// sequence stays valid and events after it are still delivered
TEST_F (Lv2PluginTest, OversizedMidiEventIsSkippedAndLaterEventsDelivered)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-fifths.lv2"));

  auto * midi_in = midi_in_port ();
  ASSERT_NE (midi_in, nullptr);
  auto * midi_out = midi_out_port ();
  ASSERT_NE (midi_out, nullptr);

  // A system-exclusive message far larger than the 16 KiB buffer
  std::vector<midi_byte_t> sysex (20003, 0);
  sysex.front () = 0xF0;
  sysex.back () = 0xF7;
  const auto note_on =
    dsp::midi_event::make_note_on (0, 60, 100, units::samples (0u));
  // The event stream exceeds the port's default reservation, so the
  // buffer is prepared for it upfront like an engine would
  midi_in->buffer_.reserve (
    2 * dsp::MidiEventBuffer::kHeaderSize + sysex.size ()
    + note_on.data ().size ());
  midi_in->buffer_.push_back (units::samples (0u), sysex);
  midi_in->buffer_.push_back (note_on.time_, note_on.data ());

  process_blocks (1);

  bool found_transposed = false;
  for (const auto &ev : midi_out->buffer_)
    {
      const auto data = ev.data ();
      if (data.size () == 3 && (data[0] & 0xF0) == 0x90 && data[1] == 67)
        {
          found_transposed = true;
          break;
        }
    }
  EXPECT_TRUE (found_transposed)
    << "Note-on after the oversized event was not delivered";
}

// A note-on produces non-silent audio output, and the fixture's CV output
// port is written every block
TEST_F (Lv2PluginTest, InstrumentNoteOnProducesAudioAndCv)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("test-instrument.lv2"));

  auto * midi_in = midi_in_port ();
  ASSERT_NE (midi_in, nullptr);
  const auto note_on =
    dsp::midi_event::make_note_on (0, 60, 100, units::samples (0u));
  midi_in->buffer_.push_back (note_on.time_, note_on.data ());

  process_blocks (5);

  auto * out_port = first_audio_port (dsp::PortFlow::Output);
  ASSERT_NE (out_port, nullptr);
  EXPECT_TRUE (utils::audio::buffer_has_audio (*out_port->buffers (), 0, 256))
    << "Plugin produced silent output for note-on";

  dsp::CVPort * cv_out = nullptr;
  for (const auto &port_ref : plugin_->get_all_output_ports ())
    {
      cv_out = port_ref.get_object_as<dsp::CVPort> ();
      if (cv_out != nullptr)
        break;
    }
  ASSERT_NE (cv_out, nullptr);
  ASSERT_FALSE (cv_out->buf_.empty ());
  EXPECT_NEAR (cv_out->buf_.front (), 1.f, 0.0001f);
}

// Deserialization restores the serialized MIDI and CV ports: the
// configuration change after port restoration must not append duplicates
TEST_F (Lv2PluginTest, DeserializationKeepsMidiAndCvPortCount)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("test-instrument.lv2"));

  const auto count_midi_in = [] (const Lv2Plugin &plugin) {
    return std::ranges::count_if (
      plugin.get_all_input_ports (), [] (const auto &port_ref) {
        return port_ref.template get_object_as<dsp::MidiPort> () != nullptr;
      });
  };
  const auto count_cv_out = [] (const Lv2Plugin &plugin) {
    return std::ranges::count_if (
      plugin.get_all_output_ports (), [] (const auto &port_ref) {
        return port_ref.template get_object_as<dsp::CVPort> () != nullptr;
      });
  };
  ASSERT_EQ (count_midi_in (*plugin_), 1);
  ASSERT_EQ (count_cv_out (*plugin_), 1);

  nlohmann::json json;
  to_json (json, *plugin_);

  auto deserialized = std::make_unique<Lv2Plugin> (
    *registry_, world_, std::function<units::sample_rate_t ()>{},
    std::function<units::sample_u32_t ()>{},
    test_helpers::make_mock_plugin_host_window_factory (window_state_));
  deserialized->set_plugin_catalog (*plugin_catalog_);
  from_json (json, *deserialized);

  EXPECT_EQ (count_midi_in (*deserialized), 1);
  EXPECT_EQ (count_cv_out (*deserialized), 1);
}

// The instance is created eagerly when the configuration arrives, before
// any processing preparation: a state snapshot is possible right away
TEST_F (Lv2PluginTest, InstanceIsLiveAtConfiguration)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2", /*prepare=*/false));

  EXPECT_FALSE (plugin_->save_state ().empty ());
}

// Releasing the resources (every hard graph rechain does) deactivates
// the instance instead of freeing it: control values persist in the
// host-owned buffers and the next processing preparation reactivates
// the instance
TEST_F (Lv2PluginTest, StateSurvivesReleaseAndReprepare)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);
  // 6.0206 dB is a linear factor of 2
  gain->setBaseValue (gain->range ().convertTo0To1 (6.0206f));
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 2.f, 0.01f);

  plugin_->release_resources ();
  plugin_->prepare_for_processing (
    units::sample_rate (48000), units::samples (256));
  rebuild_graph ();

  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 2.f, 0.01f);
}

// A garbage state is refused outright when an instance exists — also
// while released by a graph rechain — and never becomes pending; the
// instance stays healthy and a valid state still applies afterwards
TEST_F (Lv2PluginTest, GarbageStateIsRefusedAndInstanceStaysHealthy)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-amp.lv2"));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);
  const auto doubled = gain->range ().convertTo0To1 (6.0206f);
  gain->setBaseValue (doubled);
  // Flush the parameter change into the control buffer before saving
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 2.f, 0.01f);

  const auto valid_state = plugin_->save_state ();
  ASSERT_FALSE (valid_state.empty ());

  plugin_->release_resources ();

  const auto garbage_state =
    utils::to_std_string (QByteArray ("not a zip archive").toBase64 ());
  EXPECT_FALSE (plugin_->load_state (garbage_state));
  plugin_->prepare_for_processing (
    units::sample_rate (48000), units::samples (256));
  // Repeated preparations on a live, unchanged instance are harmless
  plugin_->prepare_for_processing (
    units::sample_rate (48000), units::samples (256));
  rebuild_graph ();

  // The refused state leaves a healthy instance that still processes
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 2.f, 0.01f);

  // A valid state applies to the live instance and restores the gain
  EXPECT_TRUE (plugin_->load_state (valid_state));
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 2.f, 0.01f);
}

// Enumeration parameters are index-valued, but the LV2 port expects the
// selected scale point's value: index 1 of {-6, 0, +6} dB is 0 dB (a
// factor of 1), not 1 dB
TEST_F (Lv2PluginTest, EnumerationPortUsesScalePointValues)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-enum.lv2"));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);
  ASSERT_EQ (gain->range ().enumCount (), 3)
    << "gain is not an enumeration parameter";

  gain->setBaseValue (gain->range ().normalizedEnumValue (1));
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 1.f, 0.01f);

  // The stored state carries scale point values: restoring it selects the
  // same scale point again
  const auto state = plugin_->save_state ();
  ASSERT_FALSE (state.empty ());

  gain->setBaseValue (gain->range ().normalizedEnumValue (0));
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 0.5f, 0.01f);

  EXPECT_TRUE (plugin_->load_state (state));
  fill_input_with (1.f);
  process_blocks (1);
  EXPECT_NEAR (read_first_output_sample (), 1.f, 0.01f);
}

// Scale points carrying several labels (language-tagged, as shipped by
// real plugins) contribute one label each: every point survives with
// one of its labels
TEST_F (Lv2PluginTest, ScalePointsWithLanguageTaggedLabelsAreRead)
{
  ASSERT_NO_FATAL_FAILURE (load_test_plugin ("eg-enum.lv2"));

  auto * gain = find_param_by_unique_id ("gain"sv);
  ASSERT_NE (gain, nullptr);
  ASSERT_EQ (gain->range ().enumCount (), 3);

  const std::array<std::string_view, 3> expected_labels{
    "-6 dB", "0 dB", "+6 dB"
  };
  for (auto i = 0u; i < 3; ++i)
    {
      EXPECT_EQ (gain->range ().enum_label (i).view (), expected_labels[i]);
    }
}

// A plugin with malformed port data is refused at configuration time and
// leaves no partially initialized state behind: processing preparation
// is a no-op and no state exists
TEST_F (Lv2PluginTest, MalformedPluginIsRefusedCleanly)
{
  Lv2PluginFormat format{ world_ };
  auto            scan_result = format.scan_identifier (
    utils::Utf8String::from_path (bundle_path ("broken.lv2")));
  ASSERT_TRUE (scan_result.has_value ()) << "No plugins found in broken.lv2";
  ASSERT_EQ (scan_result->size (), 1);

  auto config = std::make_unique<PluginConfiguration> ();
  config->descr_ = std::move ((*scan_result)[0]);
  ASSERT_NE (config->descr_, nullptr);

  window_state_ = std::make_shared<test_helpers::MockPluginHostWindowState> ();
  plugin_ = std::make_unique<Lv2Plugin> (
    *registry_, world_, std::function<units::sample_rate_t ()>{},
    std::function<units::sample_u32_t ()>{},
    test_helpers::make_mock_plugin_host_window_factory (window_state_));
  PluginHostMainThreadCallbacks main_thread_callbacks;
  main_thread_callbacks.with_paused_processing_ =
    [] (std::function<void ()> action) { action (); };
  plugin_->set_main_thread_services (
    *main_dispatcher_, std::move (main_thread_callbacks));

  plugin_->set_configuration (*config);
  EXPECT_TRUE (plugin_->get_all_output_ports ().empty ())
    << "Malformed plugin was not refused";

  plugin_->prepare_for_processing (
    units::sample_rate (48000), units::samples (256));
  EXPECT_TRUE (plugin_->save_state ().empty ())
    << "A refused load left a live instance behind";

  plugin_->prepare_for_processing (
    units::sample_rate (48000), units::samples (256));
}

} // namespace zrythm::plugins
