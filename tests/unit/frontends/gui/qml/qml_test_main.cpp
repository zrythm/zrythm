// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <chrono>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include "bootstrap/plugin_manager.h"
#include "frontends/gui/backend/bundled_fonts.h"
#include "frontends/mcp/mcp_endpoint.h"
#include "plugins/plugin_descriptor.h"
#include "plugins/plugin_format_utils.h"
#include "plugins/plugin_protocol.h"
#include "plugins/plugin_scan_protocol.h"
#include "utils/app_settings.h"
#include "utils/directory_manager.h"
#include "utils/file_path_list.h"
#include "utils/io_utils.h"
#include "utils/qt.h"
#include "utils/user_directories.h"
#include "utils/utf8_string.h"

#include <QByteArray>
#include <QObject>
#include <QQmlContext>
#include <QQmlEngine>
#include <QString>
#include <QTemporaryDir>
#include <QtEnvironmentVariables>
#include <QtLogging>
#include <QtQuickTest/quicktest.h>
#include <QtTest/qtest.h>

#include "helpers/in_memory_settings_backend.h"

#include "test_utils.h"
#include <juce_events/juce_events.h>

namespace
{
using zrythm::frontends::gui::qml_tests::PluginScanGate;
using zrythm::frontends::gui::qml_tests::TestUtils;

// An endpoint the tests put in a state by hand. Exposed to the tests as
// the context property "testMcpEndpoint".
class FakeMcpEndpoint final : public zrythm::frontends::mcp::McpEndpoint
{
  Q_OBJECT

public:
  explicit FakeMcpEndpoint (QObject * parent = nullptr) : McpEndpoint (parent)
  {
  }

  Q_INVOKABLE void start () { set_state (State::Starting); }
  /** Listens on @p port. The port is set before the state. */
  Q_INVOKABLE void listen (int port)
  {
    set_listening_port (port);
    set_state (State::Listening);
  }
  Q_INVOKABLE void turnOff () { set_state (State::Off); }
  /** The reason goes first: a state other than Failed clears it. */
  Q_INVOKABLE void fail (const QString &reason)
  {
    set_error_text (reason);
    set_state (State::Failed);
  }
};

class GatedPluginScanner final : public zrythm::plugins::discovery::PluginScanner
{
public:
  explicit GatedPluginScanner (std::shared_ptr<PluginScanGate> gate)
      : gate_ (std::move (gate))
  {
  }

  zrythm::plugins::discovery::PluginScanResult scan (
    const zrythm::utils::Utf8String & /*format_name*/,
    const zrythm::utils::Utf8String &identifier,
    const std::function<bool ()>    &cancelled) override
  {
    bool should_fail = false;
    {
      std::unique_lock lock (gate_->mutex);
      ++gate_->scan_count;
      should_fail = gate_->fail_scan;
      if (gate_->pause_next_scan)
        {
          gate_->pause_next_scan = false;
          const auto unblocked = [this, &cancelled] {
            return gate_->released || (cancelled && cancelled ());
          };
          while (!unblocked ())
            {
              gate_->cv.wait_for (
                lock, std::chrono::milliseconds{ 10 }, unblocked);
            }
        }
    }

    if (cancelled && cancelled ())
      return std::vector<std::unique_ptr<zrythm::plugins::PluginDescriptor>>{};

    if (should_fail)
      {
        return std::unexpected (
          zrythm::utils::Utf8String::from_utf8_encoded_string (
            "simulated qml test scan failure"));
      }

    auto descriptor = std::make_unique<zrythm::plugins::PluginDescriptor> ();
    descriptor->name_ = u8"QML Test Plugin";
    descriptor->protocol_ = zrythm::plugins::Protocol::ProtocolType::VST3;
    descriptor->path_or_id_ = identifier.to_path ();
    descriptor->unique_id_ = u8"777";
    descriptor->juce_compat_deprecated_unique_id_ = 777;
    descriptor->last_file_mod_time_ms_ =
      zrythm::plugins::effective_modification_time (identifier.to_juce_file ())
        .toMilliseconds ();
    descriptor->last_info_update_time_ms_ = 1000;
    descriptor->num_audio_ins_ = 2;
    descriptor->num_audio_outs_ = 2;

    std::vector<std::unique_ptr<zrythm::plugins::PluginDescriptor>> result;
    result.push_back (std::move (descriptor));
    return result;
  }

private:
  std::shared_ptr<PluginScanGate> gate_;
};

/**
 * @brief The setup of the run of the QML tests.
 *
 * Adds the bundled fonts to the font database, creates the fixtures of
 * the tests and gives them to the QML engine: the settings, the MCP
 * endpoint and the plugin manager as context properties, and the
 * helpers as the TestUtils singleton.
 */
class QmlTestSetup final : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void applicationAvailable ()
  {
    zrythm::frontends::gui::set_up_bundled_fonts ();

    // The visual tests capture pixels from the software renderer of Qt Quick.
    // The scene graph reads the variable when the first window is created.
    qputenv ("QT_QUICK_BACKEND", QByteArrayLiteral ("software"));
    juce_init_ = std::make_unique<juce::ScopedJuceInitialiser_GUI> ();
    plugin_tmp_dir_ =
      zrythm::utils::io::make_tmp_dir ("qml_plugin_manager_test_XXXXXX");
    const auto root =
      zrythm::utils::Utf8String::from_qstring (plugin_tmp_dir_->path ())
        .to_path ();
    const auto vst3_dir = root / "vst3";
    std::filesystem::create_directories (vst3_dir);
    {
      std::ofstream file (vst3_dir / "qml_test.vst3");
      file << "placeholder";
    }
    test_utils_ = zrythm::utils::make_qobject_unique<TestUtils> (this);
    auto plugin_user_dirs =
      zrythm::utils::UserDirectories::make_private (root / "user");
    if (plugin_user_dirs.has_value ())
      {
        plugin_manager_ = zrythm::utils::make_qobject_unique<
          zrythm::bootstrap::PluginManager> (
          [vst3_dir] (zrythm::plugins::Protocol::ProtocolType protocol) {
            auto list = std::make_unique<zrythm::utils::FilePathList> ();
            if (protocol == zrythm::plugins::Protocol::ProtocolType::VST3)
              list->add_path (vst3_dir);
            return list;
          },
          *plugin_user_dirs, dir_manager_,
          std::make_unique<GatedPluginScanner> (test_utils_->plugin_scan_gate ()),
          this);
      }
  }

  void qmlEngineAvailable (QQmlEngine * engine)
  {
    settings_ = std::make_unique<zrythm::utils::AppSettings> (
      std::make_unique<zrythm::test_helpers::InMemorySettingsBackend> (),
      zrythm::utils::UserDirectories{}, this);
    endpoint_ = std::make_unique<FakeMcpEndpoint> (this);
    engine->rootContext ()->setContextProperty (
      "testAppSettings", settings_.get ());
    engine->rootContext ()->setContextProperty (
      "testMcpEndpoint", endpoint_.get ());
    engine->rootContext ()->setContextProperty (
      "testPluginManager", plugin_manager_.get ());
    // The tests reach the helpers through this singleton.
    if (!engine->setExternalSingletonInstance (
          "QmlTests", "TestUtils", test_utils_.get ()))
      qFatal ("Cannot give the TestUtils singleton to the QML engine");
  }

  void cleanupTestCase ()
  {
    test_utils_->releasePluginScan ();
    plugin_manager_.reset ();
    endpoint_.reset ();
    settings_.reset ();
    plugin_tmp_dir_.reset ();
    test_utils_.reset ();
    juce_init_.reset ();
  }

private:
  std::unique_ptr<juce::ScopedJuceInitialiser_GUI> juce_init_;
  std::unique_ptr<zrythm::utils::AppSettings>      settings_;
  std::unique_ptr<FakeMcpEndpoint>                 endpoint_;
  std::unique_ptr<QTemporaryDir>                   plugin_tmp_dir_;
  TestingDirectoryManager                          dir_manager_;
  zrythm::utils::QObjectUniquePtr<TestUtils>       test_utils_;
  zrythm::utils::QObjectUniquePtr<zrythm::bootstrap::PluginManager>
    plugin_manager_;
};
}

/**
 * @brief Runs the QML tests.
 *
 * On systems where Qt uses fontconfig, the process knows only the fonts
 * that the application adds. FONTCONFIG_FILE names fonts.conf in the
 * directory of the test sources, which lists no font directory. The
 * variable is set before Qt opens the font database.
 *
 * @param argc The number of the arguments.
 * @param argv The arguments of Qt Test.
 * @return The exit code of Qt Test.
 */
int
main (int argc, char ** argv)
{
  qputenv (
    "FONTCONFIG_FILE", QByteArrayLiteral (QUICK_TEST_SOURCE_DIR "/fonts.conf"));
  QTEST_SET_MAIN_SOURCE_PATH
  QmlTestSetup setup;
  return quick_test_main_with_setup (
    argc, argv, "qml_tests", QUICK_TEST_SOURCE_DIR, &setup);
}

#include "qml_test_main.moc"
