// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <atomic>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "bootstrap/plugin_manager.h"
#include "plugins/plugin_catalog.h"
#include "plugins/plugin_descriptor.h"
#include "plugins/plugin_format_utils.h"
#include "plugins/plugin_identity.h"
#include "plugins/plugin_protocol.h"
#include "plugins/plugin_scan_manager.h"
#include "plugins/plugin_scan_protocol.h"
#include "utils/directory_manager.h"
#include "utils/file_path_list.h"
#include "utils/io_utils.h"
#include "utils/user_directories.h"
#include "utils/utf8_string.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtEnvironmentVariables>

#include "helpers/scoped_env_var.h"
#include "helpers/scoped_juce_qapplication.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::bootstrap
{

namespace
{

class FakePluginScanner final : public plugins::discovery::PluginScanner
{
public:
  plugins::discovery::PluginScanResult scan (
    const utils::Utf8String & /*format_name*/,
    const utils::Utf8String &identifier,
    const std::function<bool ()> & /*cancelled*/) override
  {
    ++call_count;
    if (fail)
      {
        return std::unexpected (
          utils::Utf8String::from_utf8_encoded_string ("simulated scan error"));
      }

    auto descriptor = std::make_unique<plugins::PluginDescriptor> ();
    descriptor->name_ = u8"Recovered VST3";
    descriptor->protocol_ = plugins::Protocol::ProtocolType::VST3;
    descriptor->path_or_id_ = identifier.to_path ();
    descriptor->unique_id_ = u8"4242";
    descriptor->juce_compat_deprecated_unique_id_ = 4242;
    descriptor->last_file_mod_time_ms_ =
      plugins::effective_modification_time (identifier.to_juce_file ())
        .toMilliseconds ();
    descriptor->last_info_update_time_ms_ = 1000;
    descriptor->num_audio_ins_ = 2;
    descriptor->num_audio_outs_ = 2;

    std::vector<std::unique_ptr<plugins::PluginDescriptor>> result;
    result.push_back (std::move (descriptor));
    return result;
  }

  std::atomic<bool> fail{ false };
  std::atomic<int>  call_count{ 0 };
};

class PluginManagerTest
    : public ::testing::Test,
      private test_helpers::ScopedJuceQApplication
{
protected:
  void SetUp () override
  {
    qunsetenv ("ZRYTHM_SKIP_PLUGIN_SCAN");

    tmp_dir_ = utils::io::make_tmp_dir ("plugin_manager_test_XXXXXX");
    const auto root =
      utils::Utf8String::from_qstring (tmp_dir_->path ()).to_path ();

    auto dirs = utils::UserDirectories::make_private (root / "user");
    ASSERT_TRUE (dirs.has_value ());
    user_dirs_ = *dirs;

    vst3_dir_ = root / "vst3";
    std::filesystem::create_directories (vst3_dir_);
    plugin_path_ = vst3_dir_ / "recovered.vst3";
    std::ofstream file (plugin_path_);
    file << "placeholder";
  }

  plugins::ProtocolPluginPathsProvider make_paths_provider () const
  {
    const auto vst3_dir = vst3_dir_;
    return [vst3_dir] (plugins::Protocol::ProtocolType protocol) {
      auto list = std::make_unique<utils::FilePathList> ();
      if (protocol == plugins::Protocol::ProtocolType::VST3)
        list->add_path (vst3_dir);
      return list;
    };
  }

  std::unique_ptr<plugins::PluginDescriptor> make_cached_descriptor () const
  {
    auto descriptor = std::make_unique<plugins::PluginDescriptor> ();
    descriptor->name_ = u8"Known VST3";
    descriptor->protocol_ = plugins::Protocol::ProtocolType::VST3;
    descriptor->path_or_id_ = plugin_path_;
    descriptor->unique_id_ = u8"555";
    descriptor->last_info_update_time_ms_ = 1000;
    return descriptor;
  }

  void write_known_plugins_cache (
    std::unique_ptr<plugins::PluginDescriptor> descriptor) const
  {
    plugins::discovery::PluginCatalog cache;
    cache.add_descriptor (std::move (descriptor));
    const auto cache_path =
      user_dirs_.plugin_scan_cache_dir () / u8"known_plugins.json";
    utils::io::mkdir (cache_path.parent_path ());
    utils::io::set_file_contents (
      cache_path,
      utils::Utf8String::from_utf8_encoded_string (cache.serialize ().dump ()));
  }

  std::unique_ptr<QTemporaryDir> tmp_dir_;
  utils::UserDirectories         user_dirs_;
  TestingDirectoryManager        dir_manager_;
  std::filesystem::path          vst3_dir_;
  std::filesystem::path          plugin_path_;
  test_helpers::ScopedEnvVar     skip_scan_guard_{ "ZRYTHM_SKIP_PLUGIN_SCAN" };
};

} // namespace

TEST_F (PluginManagerTest, RepeatBeginScanEmitsScanFinishedOncePerScan)
{
  auto          scanner = std::make_unique<FakePluginScanner> ();
  PluginManager manager (
    make_paths_provider (), user_dirs_, dir_manager_, std::move (scanner));

  QSignalSpy finished_spy (&manager, &PluginManager::scanFinished);

  manager.beginScan ();
  ASSERT_TRUE (finished_spy.wait (5000));
  EXPECT_EQ (finished_spy.size (), 1);

  finished_spy.clear ();
  manager.beginScan ();
  ASSERT_TRUE (finished_spy.wait (5000));
  EXPECT_EQ (finished_spy.size (), 1);
}

TEST_F (PluginManagerTest, LoadsKnownPluginsBeforeAnyScan)
{
  write_known_plugins_cache (make_cached_descriptor ());
  auto          scanner = std::make_unique<FakePluginScanner> ();
  const auto *  scanner_ptr = scanner.get ();
  PluginManager manager (
    make_paths_provider (), user_dirs_, dir_manager_, std::move (scanner));

  const plugins::PluginIdentity identity{
    .protocol_ = plugins::Protocol::ProtocolType::VST3,
    .unique_id_ = u8"555",
  };
  EXPECT_NE (
    manager.getPluginDescriptors ()->descriptor_for_identity (identity),
    nullptr);
  EXPECT_EQ (scanner_ptr->call_count, 0);
}

TEST_F (PluginManagerTest, SkipScanStillLoadsKnownPlugins)
{
  write_known_plugins_cache (make_cached_descriptor ());
  qputenv ("ZRYTHM_SKIP_PLUGIN_SCAN", "1");
  auto          scanner = std::make_unique<FakePluginScanner> ();
  const auto *  scanner_ptr = scanner.get ();
  PluginManager manager (
    make_paths_provider (), user_dirs_, dir_manager_, std::move (scanner));

  const plugins::PluginIdentity identity{
    .protocol_ = plugins::Protocol::ProtocolType::VST3,
    .unique_id_ = u8"555",
  };
  EXPECT_NE (
    manager.getPluginDescriptors ()->descriptor_for_identity (identity),
    nullptr);

  QSignalSpy finished_spy (&manager, &PluginManager::scanFinished);
  manager.beginScan ();
  EXPECT_EQ (finished_spy.size (), 1);
  EXPECT_EQ (scanner_ptr->call_count, 0);
}

TEST_F (PluginManagerTest, RescanAllClearsPersistedBlacklistAndUpdatesCache)
{
  const auto plugin_id = utils::Utf8String::from_path (plugin_path_);

  // First session: scan fails, persists the blacklisted identifier to disk.
  {
    auto scanner = std::make_unique<FakePluginScanner> ();
    scanner->fail = true;
    PluginManager manager (
      make_paths_provider (), user_dirs_, dir_manager_, std::move (scanner));

    QSignalSpy finished_spy (&manager, &PluginManager::scanFinished);
    manager.beginScan ();
    ASSERT_TRUE (finished_spy.wait (5000));
    EXPECT_TRUE (manager.getPluginDescriptors ()->is_blacklisted (
      plugins::Protocol::ProtocolType::VST3, plugin_id));
  }

  // Second session: incremental scan loads the blacklist and skips the plugin;
  // rescanAll() clears the blacklist, discovers the plugin, and saves the
  // updated cache.
  {
    auto                scanner = std::make_unique<FakePluginScanner> ();
    FakePluginScanner * scanner_ptr = scanner.get ();
    PluginManager       manager (
      make_paths_provider (), user_dirs_, dir_manager_, std::move (scanner));

    QSignalSpy finished_spy (&manager, &PluginManager::scanFinished);
    manager.beginScan ();
    ASSERT_TRUE (finished_spy.wait (5000));
    EXPECT_EQ (scanner_ptr->call_count, 0);
    EXPECT_TRUE (manager.getPluginDescriptors ()->is_blacklisted (
      plugins::Protocol::ProtocolType::VST3, plugin_id));

    QSignalSpy scanning_spy (&manager, &PluginManager::scanningChanged);
    finished_spy.clear ();
    manager.rescanAll ();
    EXPECT_TRUE (manager.isScanning ());
    ASSERT_TRUE (finished_spy.wait (5000));

    EXPECT_FALSE (manager.isScanning ());
    EXPECT_EQ (scanning_spy.size (), 2);
    EXPECT_EQ (finished_spy.size (), 1);
    EXPECT_EQ (scanner_ptr->call_count, 1);
    EXPECT_FALSE (manager.getPluginDescriptors ()->is_blacklisted (
      plugins::Protocol::ProtocolType::VST3, plugin_id));
    EXPECT_EQ (
      manager.getPluginDescriptors ()
        ->descriptors_for_identifier (
          plugins::Protocol::ProtocolType::VST3, plugin_id)
        .size (),
      1u);
  }

  // Verify the saved known_plugins.json has an empty blacklist.
  const auto cache_path =
    user_dirs_.plugin_scan_cache_dir () / u8"known_plugins.json";
  const auto contents = utils::io::read_file_contents (cache_path);
  const auto json = nlohmann::json::parse (utils::to_std_string (contents));
  EXPECT_TRUE (json.at ("blacklistedIdentifiers").empty ());
}

} // namespace zrythm::bootstrap
