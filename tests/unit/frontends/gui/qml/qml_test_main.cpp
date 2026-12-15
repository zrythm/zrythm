// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <chrono>
#include <condition_variable>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#include "bootstrap/plugin_manager.h"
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
#include <QClipboard>
#include <QGuiApplication>
#include <QObject>
#include <QQmlContext>
#include <QQmlEngine>
#include <QString>
#include <QTemporaryDir>
#include <QtEnvironmentVariables>
#include <QtQuickTest>

#include "helpers/in_memory_settings_backend.h"

#include <juce_events/juce_events.h>

namespace
{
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

struct PluginScanGate
{
  mutable std::mutex      mutex;
  std::condition_variable cv;
  bool                    pause_next_scan{ false };
  bool                    released{ true };
  bool                    fail_scan{ false };
  int                     scan_count{};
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

// Exposed to the tests as the context property "testUtils".
class QmlTestSetup final : public QObject
{
  Q_OBJECT

public:
  Q_INVOKABLE static QString clipboardText ()
  {
    return QGuiApplication::clipboard ()->text ();
  }

  Q_INVOKABLE static void
  setEnvironmentVariable (const QString &name, const QString &value)
  {
    const auto name_bytes = name.toUtf8 ();
    qputenv (name_bytes.constData (), value.toUtf8 ());
  }

  Q_INVOKABLE static void unsetEnvironmentVariable (const QString &name)
  {
    qunsetenv (name.toUtf8 ().constData ());
  }

  Q_INVOKABLE void saveEnvironmentVariable (const QString &name)
  {
    const auto name_bytes = name.toUtf8 ();
    if (qEnvironmentVariableIsSet (name_bytes.constData ()))
      saved_env_vars_[name] = qgetenv (name_bytes.constData ());
    else
      saved_env_vars_[name] = std::nullopt;
  }

  Q_INVOKABLE void restoreEnvironmentVariable (const QString &name)
  {
    const auto it = saved_env_vars_.find (name);
    if (it == saved_env_vars_.end ())
      return;
    const auto name_bytes = name.toUtf8 ();
    if (it->second.has_value ())
      qputenv (name_bytes.constData (), *it->second);
    else
      qunsetenv (name_bytes.constData ());
    saved_env_vars_.erase (it);
  }

  Q_INVOKABLE void pauseNextPluginScan ()
  {
    if (plugin_scan_gate_ == nullptr)
      return;
    std::lock_guard lock (plugin_scan_gate_->mutex);
    plugin_scan_gate_->pause_next_scan = true;
    plugin_scan_gate_->released = false;
  }

  Q_INVOKABLE void releasePluginScan ()
  {
    if (plugin_scan_gate_ == nullptr)
      return;
    {
      std::lock_guard lock (plugin_scan_gate_->mutex);
      plugin_scan_gate_->pause_next_scan = false;
      plugin_scan_gate_->released = true;
    }
    plugin_scan_gate_->cv.notify_all ();
  }

  Q_INVOKABLE void setPluginScanFail (bool fail)
  {
    if (plugin_scan_gate_ == nullptr)
      return;
    std::lock_guard lock (plugin_scan_gate_->mutex);
    plugin_scan_gate_->fail_scan = fail;
  }

  Q_INVOKABLE int pluginScanCount () const
  {
    if (plugin_scan_gate_ == nullptr)
      return 0;
    std::lock_guard lock (plugin_scan_gate_->mutex);
    return plugin_scan_gate_->scan_count;
  }

private Q_SLOTS:
  void applicationAvailable ()
  {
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
    auto plugin_user_dirs =
      zrythm::utils::UserDirectories::make_private (root / "user");
    if (plugin_user_dirs.has_value ())
      {
        plugin_scan_gate_ = std::make_shared<PluginScanGate> ();
        plugin_manager_ = zrythm::utils::make_qobject_unique<
          zrythm::bootstrap::PluginManager> (
          [vst3_dir] (zrythm::plugins::Protocol::ProtocolType protocol) {
            auto list = std::make_unique<zrythm::utils::FilePathList> ();
            if (protocol == zrythm::plugins::Protocol::ProtocolType::VST3)
              list->add_path (vst3_dir);
            return list;
          },
          *plugin_user_dirs, dir_manager_,
          std::make_unique<GatedPluginScanner> (plugin_scan_gate_), this);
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
    engine->rootContext ()->setContextProperty ("testUtils", this);
  }

  void cleanupTestCase ()
  {
    releasePluginScan ();
    plugin_manager_.reset ();
    endpoint_.reset ();
    settings_.reset ();
    plugin_tmp_dir_.reset ();
    plugin_scan_gate_.reset ();
    juce_init_.reset ();
  }

private:
  std::unique_ptr<juce::ScopedJuceInitialiser_GUI> juce_init_;
  std::unique_ptr<zrythm::utils::AppSettings>      settings_;
  std::unique_ptr<FakeMcpEndpoint>                 endpoint_;
  std::unique_ptr<QTemporaryDir>                   plugin_tmp_dir_;
  TestingDirectoryManager                          dir_manager_;
  std::shared_ptr<PluginScanGate>                  plugin_scan_gate_;
  zrythm::utils::QObjectUniquePtr<zrythm::bootstrap::PluginManager>
                                               plugin_manager_;
  std::map<QString, std::optional<QByteArray>> saved_env_vars_;
};
}

QUICK_TEST_MAIN_WITH_SETUP (qml_tests, QmlTestSetup)

#include "qml_test_main.moc"
