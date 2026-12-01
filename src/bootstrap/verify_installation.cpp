// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <filesystem>
#include <string>
#include <system_error>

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
  const auto refusal = [] (const std::string &message) {
    return std::unexpected (
      utils::Utf8String::from_utf8_encoded_string (message));
  };
  const auto unreadable = [&] (const std::error_code &ec) {
    return refusal (
      fmt::format (
        "LV2 specification bundles directory '{}' cannot be read: {}",
        spec_bundles_dir, ec.message ()));
  };

  std::error_code ec;
  const bool is_directory = std::filesystem::is_directory (spec_bundles_dir, ec);
  if (ec)
    {
      return unreadable (ec);
    }
  if (!is_directory)
    {
      return refusal (
        fmt::format (
          "LV2 specification bundles not found in '{}': the installation is "
          "incomplete (reinstall Zrythm)",
          spec_bundles_dir));
    }

  std::filesystem::directory_iterator it{ spec_bundles_dir, ec }, end;
  if (ec)
    {
      return unreadable (ec);
    }
  std::size_t num_bundles = 0;
  for (; it != end; it.increment (ec))
    {
      std::error_code entry_ec;
      const bool      entry_is_directory = it->is_directory (entry_ec);
      if (entry_ec)
        {
          return unreadable (entry_ec);
        }
      if (entry_is_directory && it->path ().extension () == ".lv2")
        {
          ++num_bundles;
        }
    }
  if (ec)
    {
      return unreadable (ec);
    }
  if (num_bundles == 0)
    {
      return refusal (
        fmt::format (
          "no LV2 specification bundles (.lv2 directories) found in '{}'",
          spec_bundles_dir));
    }

  return {};
}

} // namespace zrythm::bootstrap
