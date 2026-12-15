// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "plugins/plugin_protocol.h"
#include "utils/utf8_string.h"

#include <nlohmann/json_fwd.hpp>

namespace zrythm::plugins
{

/**
 * The identity of a plugin: its format and the identifier the format gives
 * the plugin.
 *
 * The identity does not include where the plugin is installed. Two copies of
 * the same plugin installed in different places have the same identity.
 */
struct PluginIdentity
{
  Protocol::ProtocolType protocol_{};
  utils::Utf8String      unique_id_;

  bool operator== (const PluginIdentity &) const = default;

  friend void to_json (nlohmann::json &j, const PluginIdentity &identity);
  friend void from_json (const nlohmann::json &j, PluginIdentity &identity);
};

} // namespace zrythm::plugins
