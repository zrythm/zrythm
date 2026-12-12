// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <filesystem>
#include <memory>
#include <vector>

#include "bootstrap/plugin_protocol_paths.h"
#include "plugins/plugin_protocol.h"
#include "utils/app_settings.h"
#include "utils/directory_manager.h"
#include "utils/file_path_list.h"
#include "utils/io_utils.h"
#include "utils/user_directories.h"
#include "utils/utf8_string.h"

#include <QDir>
#include <QString>
#include <QTemporaryDir>
#include <QtEnvironmentVariables>

#include "helpers/in_memory_settings_backend.h"
#include "helpers/scoped_env_var.h"

#include <gtest/gtest.h>

using namespace Qt::StringLiterals;

namespace zrythm::bootstrap
{

namespace
{

std::vector<std::filesystem::path>
to_vector (const utils::FilePathList &list)
{
  return { list.begin (), list.end () };
}

class PluginProtocolPathsTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    tmp_dir_ = utils::io::make_tmp_dir ("plugin_protocol_paths_test_XXXXXX");
    auto user_dirs = utils::UserDirectories::make_private (
      utils::Utf8String::from_qstring (tmp_dir_->path ()).to_path ());
    ASSERT_TRUE (user_dirs.has_value ());
    settings_ = std::make_unique<utils::AppSettings> (
      std::make_unique<test_helpers::InMemorySettingsBackend> (), *user_dirs);
    paths_ = std::make_unique<PluginProtocolPaths> (*settings_, dir_manager_);
  }

  std::unique_ptr<QTemporaryDir>       tmp_dir_;
  TestingDirectoryManager              dir_manager_;
  std::unique_ptr<utils::AppSettings>  settings_;
  std::unique_ptr<PluginProtocolPaths> paths_;
};

} // namespace

TEST_F (PluginProtocolPathsTest, CustomPathsAreAdditiveToDefaults)
{
  const auto default_vst3 = to_vector (*paths_->get_vst3_paths ());
  const auto default_clap = to_vector (*paths_->get_clap_paths ());
  const auto default_lv2 = to_vector (*paths_->get_lv2_paths ());
  const auto default_au = to_vector (*paths_->get_au_paths ());

  ASSERT_FALSE (default_vst3.empty ());
  ASSERT_FALSE (default_clap.empty ());
  ASSERT_FALSE (default_lv2.empty ());
  ASSERT_FALSE (default_au.empty ());

  const std::filesystem::path custom_vst3 = "/tmp/custom-vst3";
  const std::filesystem::path custom_clap = "/tmp/custom-clap";
  const std::filesystem::path custom_lv2 = "/tmp/custom-lv2";
  const std::filesystem::path custom_au = "/tmp/custom-au";

  settings_->set_vst3SearchPaths (
    { utils::Utf8String::from_path (custom_vst3).to_qstring () });
  settings_->set_clapSearchPaths (
    { utils::Utf8String::from_path (custom_clap).to_qstring () });
  settings_->set_lv2SearchPaths (
    { utils::Utf8String::from_path (custom_lv2).to_qstring () });
  settings_->set_auSearchPaths (
    { utils::Utf8String::from_path (custom_au).to_qstring () });

  const auto with_custom_vst3 = to_vector (*paths_->get_vst3_paths ());
  for (const auto &path : default_vst3)
    EXPECT_TRUE (std::ranges::contains (with_custom_vst3, path));
  EXPECT_TRUE (std::ranges::contains (with_custom_vst3, custom_vst3));

  const auto with_custom_clap = to_vector (*paths_->get_clap_paths ());
  for (const auto &path : default_clap)
    EXPECT_TRUE (std::ranges::contains (with_custom_clap, path));
  EXPECT_TRUE (std::ranges::contains (with_custom_clap, custom_clap));

  const auto with_custom_lv2 = to_vector (*paths_->get_lv2_paths ());
  for (const auto &path : default_lv2)
    EXPECT_TRUE (std::ranges::contains (with_custom_lv2, path));
  EXPECT_TRUE (std::ranges::contains (with_custom_lv2, custom_lv2));

  const auto with_custom_au = to_vector (*paths_->get_au_paths ());
  for (const auto &path : default_au)
    EXPECT_TRUE (std::ranges::contains (with_custom_au, path));
  EXPECT_TRUE (std::ranges::contains (with_custom_au, custom_au));
}

TEST_F (PluginProtocolPathsTest, DuplicateAndTrailingSlashPathsAreDeduplicated)
{
  const auto default_vst3 = to_vector (*paths_->get_vst3_paths ());
  ASSERT_FALSE (default_vst3.empty ());
  const auto first_default =
    utils::Utf8String::from_path (default_vst3.front ()).to_qstring ();

  settings_->set_vst3SearchPaths (
    {
      first_default,
      first_default + u"/"_s,
      u"/tmp/custom-plugins/"_s,
      u"/tmp/custom-plugins"_s,
    });

  const auto result = to_vector (*paths_->get_vst3_paths ());
  EXPECT_EQ (std::ranges::count (result, default_vst3.front ()), 1);
  EXPECT_EQ (
    std::ranges::count (result, std::filesystem::path{ "/tmp/custom-plugins" }),
    1);
}

TEST_F (PluginProtocolPathsTest, EnvVarListsExpandAndSkipEmptyEntries)
{
  const auto sep = QDir::listSeparator ();
  const auto env_value =
    u"/tmp/env-clap-a"_s + sep + sep + u"/tmp/env-clap-b/"_s;
  test_helpers::ScopedEnvVar env_var ("ZRYTHM_TEST_CLAP_PATHS");
  qputenv ("ZRYTHM_TEST_CLAP_PATHS", env_value.toUtf8 ());

  settings_->set_clapSearchPaths ({ u"${ZRYTHM_TEST_CLAP_PATHS}"_s });

  const auto result = to_vector (*paths_->get_clap_paths ());
  EXPECT_TRUE (
    std::ranges::contains (result, std::filesystem::path{ "/tmp/env-clap-a" }));
  EXPECT_TRUE (
    std::ranges::contains (result, std::filesystem::path{ "/tmp/env-clap-b" }));
  EXPECT_FALSE (std::ranges::contains (result, std::filesystem::path{}));
}

TEST_F (PluginProtocolPathsTest, MacOsDefaultPathsIncludeSystemAndUserPlugIns)
{
  const auto home = utils::io::get_home_path ();

  const auto au = to_vector (*paths_->get_au_paths ());
  EXPECT_TRUE (
    std::ranges::contains (
      au, std::filesystem::path{ "/Library/Audio/Plug-Ins/Components" }));
  EXPECT_TRUE (
    std::ranges::contains (
      au, home / "Library" / "Audio" / "Plug-Ins" / "Components"));

#ifdef __APPLE__
  const auto vst3 = to_vector (*paths_->get_vst3_paths ());
  EXPECT_TRUE (
    std::ranges::contains (
      vst3, std::filesystem::path{ "/Library/Audio/Plug-Ins/VST3" }));
  EXPECT_TRUE (
    std::ranges::contains (
      vst3, home / "Library" / "Audio" / "Plug-Ins" / "VST3"));

  const auto clap = to_vector (*paths_->get_clap_paths ());
  EXPECT_TRUE (
    std::ranges::contains (
      clap, std::filesystem::path{ "/Library/Audio/Plug-Ins/CLAP" }));
  EXPECT_TRUE (
    std::ranges::contains (
      clap, home / "Library" / "Audio" / "Plug-Ins" / "CLAP"));

  const auto lv2 = to_vector (*paths_->get_lv2_paths ());
  EXPECT_TRUE (
    std::ranges::contains (
      lv2, std::filesystem::path{ "/Library/Audio/Plug-Ins/LV2" }));
  EXPECT_TRUE (
    std::ranges::contains (lv2, home / "Library" / "Audio" / "Plug-Ins" / "LV2"));

  const auto vst2 = to_vector (*paths_->get_vst2_paths ());
  EXPECT_TRUE (
    std::ranges::contains (
      vst2, std::filesystem::path{ "/Library/Audio/Plug-Ins/VST" }));
  EXPECT_TRUE (
    std::ranges::contains (
      vst2, home / "Library" / "Audio" / "Plug-Ins" / "VST"));
#endif
}

TEST_F (PluginProtocolPathsTest, GetForProtocolDispatchesAllProtocols)
{
  using ProtocolType = plugins::Protocol::ProtocolType;

  const auto internal = paths_->get_for_protocol (ProtocolType::Internal);
  ASSERT_NE (internal, nullptr);
  EXPECT_TRUE (internal->empty ());

  settings_->set_vst2SearchPaths ({ u"/tmp/dispatch-vst2"_s });
  settings_->set_vst3SearchPaths ({ u"/tmp/dispatch-vst3"_s });
  settings_->set_lv2SearchPaths ({ u"/tmp/dispatch-lv2"_s });
  settings_->set_clapSearchPaths ({ u"/tmp/dispatch-clap"_s });
  settings_->set_auSearchPaths ({ u"/tmp/dispatch-au"_s });
  settings_->set_dssiSearchPaths ({ u"/tmp/dispatch-dssi"_s });
  settings_->set_ladspaSearchPaths ({ u"/tmp/dispatch-ladspa"_s });
  settings_->set_sf2SearchPaths ({ u"/tmp/dispatch-sf2"_s });
  settings_->set_sfzSearchPaths ({ u"/tmp/dispatch-sfz"_s });
  settings_->set_jsfxSearchPaths ({ u"/tmp/dispatch-jsfx"_s });

  const auto expect_dispatched =
    [&] (
      ProtocolType protocol, const std::filesystem::path &expected_custom,
      const utils::FilePathList &direct) {
      const auto via_dispatch = paths_->get_for_protocol (protocol);
      ASSERT_NE (via_dispatch, nullptr);
      const auto dispatched_vec = to_vector (*via_dispatch);
      EXPECT_EQ (dispatched_vec, to_vector (direct));
      EXPECT_TRUE (std::ranges::contains (dispatched_vec, expected_custom));
    };

  expect_dispatched (
    ProtocolType::VST, "/tmp/dispatch-vst2", *paths_->get_vst2_paths ());
  expect_dispatched (
    ProtocolType::VST3, "/tmp/dispatch-vst3", *paths_->get_vst3_paths ());
  expect_dispatched (
    ProtocolType::LV2, "/tmp/dispatch-lv2", *paths_->get_lv2_paths ());
  expect_dispatched (
    ProtocolType::CLAP, "/tmp/dispatch-clap", *paths_->get_clap_paths ());
  expect_dispatched (
    ProtocolType::AudioUnit, "/tmp/dispatch-au", *paths_->get_au_paths ());
  expect_dispatched (
    ProtocolType::DSSI, "/tmp/dispatch-dssi", *paths_->get_dssi_paths ());
  expect_dispatched (
    ProtocolType::LADSPA, "/tmp/dispatch-ladspa", *paths_->get_ladspa_paths ());
  expect_dispatched (
    ProtocolType::SF2, "/tmp/dispatch-sf2", *paths_->get_sf_paths (true));
  expect_dispatched (
    ProtocolType::SFZ, "/tmp/dispatch-sfz", *paths_->get_sf_paths (false));
  expect_dispatched (
    ProtocolType::JSFX, "/tmp/dispatch-jsfx", *paths_->get_jsfx_paths ());
}

} // namespace zrythm::bootstrap
