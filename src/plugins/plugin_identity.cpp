// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <string_view>

#include "plugins/plugin_identity.h"
#include "utils/serialization.h"

#include <nlohmann/json.hpp>

namespace zrythm::plugins
{

namespace
{
using namespace std::string_view_literals;

constexpr auto kProtocolKey = "protocol"sv;
constexpr auto kUniqueIdKey = "uniqueId"sv;
} // namespace

void
to_json (nlohmann::json &j, const PluginIdentity &identity)
{
  j = nlohmann::json{
    { kProtocolKey, identity.protocol_  },
    { kUniqueIdKey, identity.unique_id_ },
  };
}

void
from_json (const nlohmann::json &j, PluginIdentity &identity)
{
  j.at (kProtocolKey).get_to (identity.protocol_);
  j.at (kUniqueIdKey).get_to (identity.unique_id_);
}

} // namespace zrythm::plugins
