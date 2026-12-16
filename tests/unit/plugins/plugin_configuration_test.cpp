// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "plugins/plugin_configuration.h"
#include "plugins/plugin_descriptor.h"
#include "plugins/plugin_identity.h"
#include "utils/icloneable.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::plugins
{

TEST (PluginConfigurationTest, JsonRoundTripStoresIdentityNameAndForceGenericUI)
{
  PluginConfiguration config;
  config.identity_ = PluginIdentity{
    .protocol_ = Protocol::ProtocolType::CLAP,
    .unique_id_ = u8"org.example.synth",
  };
  config.name_ = u8"Example Synth";
  config.force_generic_ui_ = true;

  const nlohmann::json json = config;
  EXPECT_FALSE (json.contains ("descriptor"));
  EXPECT_EQ (json.at ("identity").at ("protocol"), "CLAP");
  EXPECT_EQ (json.at ("identity").at ("uniqueId"), "org.example.synth");
  EXPECT_EQ (json.at ("name"), "Example Synth");
  EXPECT_TRUE (json.at ("forceGenericUI").get<bool> ());

  PluginConfiguration loaded;
  from_json (json, loaded);
  EXPECT_EQ (loaded.descriptor (), nullptr);
  EXPECT_EQ (loaded.identity (), config.identity_);
  EXPECT_EQ (loaded.get_name (), config.name_);
  EXPECT_EQ (loaded.name (), QStringLiteral ("Example Synth"));
  EXPECT_TRUE (loaded.category ().isEmpty ());
  EXPECT_TRUE (loaded.force_generic_ui_);
}

TEST (PluginConfigurationTest, JsonWithoutForceGenericUILoadsTheFlagAsFalse)
{
  PluginConfiguration config;
  config.identity_ = PluginIdentity{
    .protocol_ = Protocol::ProtocolType::CLAP,
    .unique_id_ = u8"org.example.synth",
  };
  config.name_ = u8"Example Synth";
  config.force_generic_ui_ = true;

  nlohmann::json json = config;
  json.erase ("forceGenericUI");

  // The target holds true before loading; an absent key must reset it to
  // false
  PluginConfiguration loaded;
  loaded.force_generic_ui_ = true;
  from_json (json, loaded);
  EXPECT_EQ (loaded.identity (), config.identity_);
  EXPECT_EQ (loaded.get_name (), config.name_);
  EXPECT_FALSE (loaded.force_generic_ui_);
}

TEST (PluginConfigurationTest, JsonWithNonBooleanForceGenericUIIsRefused)
{
  PluginConfiguration config;
  config.identity_ = PluginIdentity{
    .protocol_ = Protocol::ProtocolType::CLAP,
    .unique_id_ = u8"org.example.synth",
  };
  config.name_ = u8"Example Synth";

  nlohmann::json json = config;
  json["forceGenericUI"] = "yes";

  PluginConfiguration loaded;
  EXPECT_THROW (from_json (json, loaded), nlohmann::json::type_error);
}

TEST (PluginConfigurationTest, InstalledDescriptorProvidesIdentityNameAndCategory)
{
  PluginConfiguration config;
  config.identity_ = PluginIdentity{
    .protocol_ = Protocol::ProtocolType::Internal,
    .unique_id_ = u8"saved",
  };
  config.name_ = u8"Saved Name";
  auto descriptor = std::make_unique<PluginDescriptor> ();
  descriptor->name_ = u8"Installed Name";
  descriptor->protocol_ = Protocol::ProtocolType::VST3;
  descriptor->unique_id_ = u8"installed.id";
  descriptor->category_ = PluginCategory::Delay;
  descriptor->category_str_ = u8"Delay";
  config.descr_ = std::move (descriptor);

  EXPECT_EQ (
    config.identity (),
    (PluginIdentity{
      .protocol_ = Protocol::ProtocolType::VST3,
      .unique_id_ = u8"installed.id",
    }));
  EXPECT_EQ (config.get_name (), u8"Installed Name");
  EXPECT_EQ (config.name (), QStringLiteral ("Installed Name"));
  EXPECT_EQ (config.category (), QStringLiteral ("Delay"));

  const nlohmann::json json = config;
  EXPECT_EQ (json.at ("identity").at ("protocol"), "VST3");
  EXPECT_EQ (json.at ("identity").at ("uniqueId"), "installed.id");
  EXPECT_EQ (json.at ("name"), "Installed Name");
}

TEST (PluginConfigurationTest, CloneCopiesSavedValuesWhenPluginIsMissing)
{
  PluginConfiguration config;
  config.identity_ = PluginIdentity{
    .protocol_ = Protocol::ProtocolType::CLAP,
    .unique_id_ = u8"org.example.missing",
  };
  config.name_ = u8"Saved Name";
  config.force_generic_ui_ = true;

  const auto clone = utils::clone_unique (config);
  ASSERT_NE (clone, nullptr);
  EXPECT_EQ (clone->descriptor (), nullptr);
  EXPECT_EQ (clone->identity (), config.identity_);
  EXPECT_EQ (clone->get_name (), config.name_);
  EXPECT_EQ (clone->name (), QStringLiteral ("Saved Name"));
  EXPECT_TRUE (clone->force_generic_ui_);
}

TEST (PluginConfigurationTest, ValidationKeepsForceGenericUIWithoutDescriptor)
{
  PluginConfiguration config;
  config.force_generic_ui_ = false;
  config.validate ();
  EXPECT_FALSE (config.force_generic_ui_);
}

} // namespace zrythm::plugins
