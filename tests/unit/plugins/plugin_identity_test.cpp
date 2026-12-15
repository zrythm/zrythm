// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "plugins/plugin_identity.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::plugins
{

TEST (PluginIdentityTest, EqualityComparesProtocolAndUniqueId)
{
  const PluginIdentity first{
    .protocol_ = Protocol::ProtocolType::CLAP,
    .unique_id_ = u8"org.example.plugin",
  };
  const PluginIdentity same{
    .protocol_ = Protocol::ProtocolType::CLAP,
    .unique_id_ = u8"org.example.plugin",
  };
  const PluginIdentity other_id{
    .protocol_ = Protocol::ProtocolType::CLAP,
    .unique_id_ = u8"org.example.other",
  };
  const PluginIdentity other_protocol{
    .protocol_ = Protocol::ProtocolType::VST3,
    .unique_id_ = u8"org.example.plugin",
  };

  EXPECT_EQ (first, same);
  EXPECT_NE (first, other_id);
  EXPECT_NE (first, other_protocol);
}

TEST (PluginIdentityTest, SerializationRoundTrip)
{
  const PluginIdentity identity{
    .protocol_ = Protocol::ProtocolType::LV2,
    .unique_id_ = u8"http://lv2plug.in/plugins/eg-amp",
  };

  const nlohmann::json json = identity;
  EXPECT_EQ (json.at ("protocol"), "LV2");
  EXPECT_EQ (json.at ("uniqueId"), "http://lv2plug.in/plugins/eg-amp");

  PluginIdentity restored;
  from_json (json, restored);
  EXPECT_EQ (restored, identity);
}

TEST (PluginIdentityTest, DeserializationRequiresProtocolAndUniqueId)
{
  const nlohmann::json complete{
    { "protocol", "CLAP"               },
    { "uniqueId", "org.example.plugin" },
  };

  auto without_protocol = complete;
  without_protocol.erase ("protocol");
  PluginIdentity identity;
  EXPECT_THROW (
    from_json (without_protocol, identity), nlohmann::json::out_of_range);

  auto without_unique_id = complete;
  without_unique_id.erase ("uniqueId");
  EXPECT_THROW (
    from_json (without_unique_id, identity), nlohmann::json::out_of_range);
}

} // namespace zrythm::plugins
