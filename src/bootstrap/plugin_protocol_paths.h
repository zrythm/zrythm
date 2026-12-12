// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <functional>
#include <memory>

#include "plugins/plugin_protocol.h"
#include "utils/app_settings.h"
#include "utils/file_path_list.h"

class IDirectoryManager;

namespace zrythm::bootstrap
{

class PluginProtocolPaths
{
public:
  using Protocol = zrythm::plugins::Protocol;

  /**
   * @param app_settings Settings that hold the search paths of each protocol.
   * @param directory_manager Supplies the directories of the bundled plugins.
   */
  PluginProtocolPaths (
    const utils::AppSettings &app_settings,
    IDirectoryManager        &directory_manager);

  std::unique_ptr<utils::FilePathList>
  get_for_protocol (Protocol::ProtocolType protocol) const;

  std::unique_ptr<utils::FilePathList> get_lv2_paths () const;
  std::unique_ptr<utils::FilePathList> get_vst2_paths () const;
  std::unique_ptr<utils::FilePathList> get_vst3_paths () const;
  std::unique_ptr<utils::FilePathList> get_sf_paths (bool sf2) const;
  std::unique_ptr<utils::FilePathList> get_dssi_paths () const;
  std::unique_ptr<utils::FilePathList> get_ladspa_paths () const;
  std::unique_ptr<utils::FilePathList> get_clap_paths () const;
  std::unique_ptr<utils::FilePathList> get_jsfx_paths () const;
  std::unique_ptr<utils::FilePathList> get_au_paths () const;

private:
  std::reference_wrapper<const utils::AppSettings> app_settings_;
  std::reference_wrapper<IDirectoryManager>        directory_manager_;
};

} // namespace zrythm::bootstrap
