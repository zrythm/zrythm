// SPDX-FileCopyrightText: © 2018-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "zrythm-config.h"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string_view>

#include "bootstrap/plugin_protocol_paths.h"
#include "utils/directory_manager.h"
#include "utils/io_utils.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include <QStringList>

using namespace zrythm;

namespace
{

void
add_unique_path (utils::FilePathList &list, const std::filesystem::path &path)
{
  if (path.empty ())
    return;
  const auto normalized =
    utils::io::path_strip_trailing_separators (path.lexically_normal ());
  if (std::ranges::contains (list, normalized))
    return;
  list.add_path (normalized);
}

void
add_expanded_paths (
  utils::FilePathList &list,
  const QStringList   &paths_from_settings)
{
  for (const auto &path : paths_from_settings)
    {
      const auto expanded_cur_path =
        utils::Utf8String::from_qstring (path).expand_env_vars ();
      /* split because the env might contain multiple paths */
      const auto expanded_paths =
        utils::io::split_paths (expanded_cur_path.to_qstring ());
      for (const auto &expanded_path : expanded_paths)
        {
          add_unique_path (
            list, utils::Utf8String::from_qstring (expanded_path).to_path ());
        }
    }
}

void
add_macos_plugin_paths (utils::FilePathList &list, std::string_view subdir)
{
  add_unique_path (
    list, std::filesystem::path{ "/Library/Audio/Plug-Ins" } / subdir);
  add_unique_path (
    list,
    utils::io::get_home_path () / "Library" / "Audio" / "Plug-Ins" / subdir);
}

#ifndef FLATPAK_BUILD
void
add_unix_system_plugin_paths (utils::FilePathList &list, std::string_view subdir)
{
  add_unique_path (list, std::filesystem::path{ "/usr/lib" } / subdir);
  add_unique_path (list, std::filesystem::path{ "/usr/local/lib" } / subdir);
#  if ZRYTHM_IS_INSTALLER_VER
  add_unique_path (list, std::filesystem::path{ "/usr/lib64" } / subdir);
  add_unique_path (list, std::filesystem::path{ "/usr/local/lib64" } / subdir);
#  else
  if constexpr (std::string_view{ LIBDIR_NAME } != "lib")
    {
      add_unique_path (
        list, std::filesystem::path{ "/usr" } / LIBDIR_NAME / subdir);
      add_unique_path (
        list, std::filesystem::path{ "/usr/local" } / LIBDIR_NAME / subdir);
    }
#  endif
}
#endif

} // namespace

namespace zrythm::bootstrap
{

PluginProtocolPaths::PluginProtocolPaths (
  const utils::AppSettings &app_settings,
  IDirectoryManager        &directory_manager)
    : app_settings_ (app_settings), directory_manager_ (directory_manager)
{
}

std::unique_ptr<utils::FilePathList>
PluginProtocolPaths::get_for_protocol (
  const Protocol::ProtocolType protocol) const
{
  switch (protocol)
    {
    case Protocol::ProtocolType::Internal:
      return std::make_unique<utils::FilePathList> ();
    case Protocol::ProtocolType::VST:
      return get_vst2_paths ();
    case Protocol::ProtocolType::VST3:
      return get_vst3_paths ();
    case Protocol::ProtocolType::DSSI:
      return get_dssi_paths ();
    case Protocol::ProtocolType::LADSPA:
      return get_ladspa_paths ();
    case Protocol::ProtocolType::SFZ:
      return get_sf_paths (false);
    case Protocol::ProtocolType::SF2:
      return get_sf_paths (true);
    case Protocol::ProtocolType::CLAP:
      return get_clap_paths ();
    case Protocol::ProtocolType::JSFX:
      return get_jsfx_paths ();
    case Protocol::ProtocolType::LV2:
      return get_lv2_paths ();
    case Protocol::ProtocolType::AudioUnit:
      return get_au_paths ();
    }

  z_return_val_if_reached (std::make_unique<utils::FilePathList> ());
}

std::unique_ptr<utils::FilePathList>
PluginProtocolPaths::get_lv2_paths () const
{
  auto ret = std::make_unique<utils::FilePathList> ();

#ifdef _WIN32
  add_unique_path (*ret, "C:\\Program Files\\Common Files\\LV2");
#elifdef __APPLE__
  add_macos_plugin_paths (*ret, "LV2");
#elifdef FLATPAK_BUILD
  add_unique_path (*ret, "/app/lib/lv2");
  add_unique_path (*ret, "/app/extensions/Plugins/lv2");
#else
  add_unique_path (*ret, utils::io::get_home_path () / ".lv2");
  add_unix_system_plugin_paths (*ret, "lv2");
#endif

  add_expanded_paths (*ret, app_settings_.get ().lv2SearchPaths ());

  /* add special paths */
  auto builtin_plugins_path = directory_manager_.get ().get_dir (
    DirectoryManager::DirectoryType::SYSTEM_BUNDLED_PLUGINSDIR);
  auto special_plugins_path = directory_manager_.get ().get_dir (
    DirectoryManager::DirectoryType::SYSTEM_SPECIAL_LV2_PLUGINS_DIR);
  add_unique_path (*ret, builtin_plugins_path);
  add_unique_path (*ret, special_plugins_path);

  ret->print (u8"LV2 paths");

  return ret;
}

std::unique_ptr<utils::FilePathList>
PluginProtocolPaths::get_vst2_paths () const
{
  auto ret = std::make_unique<utils::FilePathList> ();

#ifdef _WIN32
  add_unique_path (*ret, "C:\\Program Files\\Common Files\\VST2");
  add_unique_path (*ret, "C:\\Program Files\\VSTPlugins");
  add_unique_path (*ret, "C:\\Program Files\\Steinberg\\VSTPlugins");
  add_unique_path (*ret, "C:\\Program Files\\Common Files\\Steinberg\\VST2");
#elifdef __APPLE__
  add_macos_plugin_paths (*ret, "VST");
#elifdef FLATPAK_BUILD
  add_unique_path (*ret, "/app/extensions/Plugins/vst");
#else
  add_unique_path (*ret, utils::io::get_home_path () / u8".vst");
  add_unix_system_plugin_paths (*ret, "vst");
#endif

  add_expanded_paths (*ret, app_settings_.get ().vst2SearchPaths ());

  ret->print (u8"VST2 paths");

  return ret;
}

std::unique_ptr<utils::FilePathList>
PluginProtocolPaths::get_vst3_paths () const
{
  auto ret = std::make_unique<utils::FilePathList> ();

#ifdef _WIN32
  add_unique_path (*ret, "C:\\Program Files\\Common Files\\VST3");
#elifdef __APPLE__
  add_macos_plugin_paths (*ret, "VST3");
#elifdef FLATPAK_BUILD
  add_unique_path (*ret, "/app/extensions/Plugins/vst3");
#else
  add_unique_path (*ret, utils::io::get_home_path () / ".vst3");
  add_unix_system_plugin_paths (*ret, "vst3");
#endif

  add_expanded_paths (*ret, app_settings_.get ().vst3SearchPaths ());

  /* add bundled VST3 plugins path */
  auto bundled_vst3_path = directory_manager_.get ().get_dir (
    DirectoryManager::DirectoryType::SYSTEM_BUNDLED_VST3_PLUGINSDIR);
  add_unique_path (*ret, bundled_vst3_path);

  ret->print (u8"VST3 paths");

  return ret;
}

std::unique_ptr<utils::FilePathList>
PluginProtocolPaths::get_sf_paths (bool sf2) const
{
  auto ret = std::make_unique<utils::FilePathList> ();

  auto paths_from_settings =
    sf2 ? app_settings_.get ().sf2SearchPaths ()
        : app_settings_.get ().sfzSearchPaths ();
  add_expanded_paths (*ret, paths_from_settings);

  return ret;
}

std::unique_ptr<utils::FilePathList>
PluginProtocolPaths::get_dssi_paths () const
{
  auto ret = std::make_unique<utils::FilePathList> ();

#ifdef FLATPAK_BUILD
  add_unique_path (*ret, "/app/extensions/Plugins/dssi");
#else
  add_unique_path (*ret, utils::io::get_home_path () / ".dssi");
  add_unix_system_plugin_paths (*ret, "dssi");
#endif

  add_expanded_paths (*ret, app_settings_.get ().dssiSearchPaths ());

  ret->print (u8"DSSI paths");

  return ret;
}

std::unique_ptr<utils::FilePathList>
PluginProtocolPaths::get_ladspa_paths () const
{
  auto ret = std::make_unique<utils::FilePathList> ();

#ifdef FLATPAK_BUILD
  add_unique_path (*ret, "/app/extensions/Plugins/ladspa");
#else
  add_unix_system_plugin_paths (*ret, "ladspa");
#endif

  add_expanded_paths (*ret, app_settings_.get ().ladspaSearchPaths ());

  ret->print (u8"LADSPA paths");

  return ret;
}

std::unique_ptr<utils::FilePathList>
PluginProtocolPaths::get_clap_paths () const
{
  auto ret = std::make_unique<utils::FilePathList> ();

#ifdef _WIN32
  add_unique_path (*ret, "C:\\Program Files\\Common Files\\CLAP");
  add_unique_path (*ret, "C:\\Program Files (x86)\\Common Files\\CLAP");
#elifdef __APPLE__
  add_macos_plugin_paths (*ret, "CLAP");
#elifdef FLATPAK_BUILD
  add_unique_path (*ret, "/app/extensions/Plugins/clap");
#else
  add_unique_path (*ret, utils::io::get_home_path () / ".clap");
  add_unix_system_plugin_paths (*ret, "clap");
#endif

  add_expanded_paths (*ret, app_settings_.get ().clapSearchPaths ());

  ret->print (u8"CLAP paths");

  return ret;
}

std::unique_ptr<utils::FilePathList>
PluginProtocolPaths::get_jsfx_paths () const
{
  auto ret = std::make_unique<utils::FilePathList> ();

  add_expanded_paths (*ret, app_settings_.get ().jsfxSearchPaths ());

  ret->print (u8"JSFX paths");

  return ret;
}

std::unique_ptr<utils::FilePathList>
PluginProtocolPaths::get_au_paths () const
{
  auto ret = std::make_unique<utils::FilePathList> ();

  add_macos_plugin_paths (*ret, "Components");
  add_expanded_paths (*ret, app_settings_.get ().auSearchPaths ());

  ret->print (u8"AU paths");

  return ret;
}

} // namespace zrythm::bootstrap
