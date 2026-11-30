// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <fmt/std.h>

#include "bootstrap/verify_installation.h"
#include "plugins/lv2_plugin_format.h"
#include "utils/utf8_string.h"

namespace zrythm::bootstrap
{

std::expected<void, utils::Utf8String>
verify_installation ()
{
  // the LV2 world created during startup requires the LV2 specification
  // bundles
  const auto spec_bundles_dir =
    zrythm::plugins::Lv2PluginFormat::get_spec_bundles_dir ();
  std::error_code ec;
  if (!std::filesystem::is_directory (spec_bundles_dir, ec))
    {
      return std::unexpected (
        utils::Utf8String::from_utf8_encoded_string (
          fmt::format (
            "LV2 specification bundles not found in '{}': the installation is "
            "incomplete (reinstall Zrythm)",
            spec_bundles_dir)));
    }

  const auto num_bundles = std::ranges::count_if (
    std::filesystem::directory_iterator{ spec_bundles_dir, ec },
    [] (const auto &entry) {
      return entry.is_directory () && entry.path ().extension () == ".lv2";
    });
  if (ec || num_bundles == 0)
    {
      return std::unexpected (
        utils::Utf8String::from_utf8_encoded_string (
          fmt::format (
            "no LV2 specification bundles (.lv2 directories) found in '{}'",
            spec_bundles_dir)));
    }

  return {};
}

} // namespace zrythm::bootstrap
