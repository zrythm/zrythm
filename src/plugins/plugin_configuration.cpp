// SPDX-FileCopyrightText: © 2021-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "plugins/plugin_configuration.h"
#include "utils/serialization.h"

#include <nlohmann/json.hpp>

namespace zrythm::plugins
{

void
PluginConfiguration::copy_fields_from (const PluginConfiguration &other)
{
  if (other.descr_ != nullptr)
    descr_ = utils::clone_unique (*other.descr_);
  else
    descr_.reset ();
  identity_ = other.identity_;
  name_ = other.name_;
  hosting_type_ = other.hosting_type_;
  force_generic_ui_ = other.force_generic_ui_;
}

void
init_from (
  PluginConfiguration       &obj,
  const PluginConfiguration &other,
  utils::ObjectCloneType     clone_type)
{
  obj.copy_fields_from (other);
}

std::unique_ptr<PluginConfiguration>
PluginConfiguration::create_new_for_descriptor (
  const zrythm::plugins::PluginDescriptor &descr)
{
  auto ret = std::make_unique<PluginConfiguration> ();
  ret->descr_ = utils::clone_unique (descr);
  ret->identity_ = descr.identity ();
  ret->name_ = descr.name_;
  ret->validate ();
  return ret;
}

void
PluginConfiguration::validate ()
{
  /* if no custom UI, force generic */
  if (descr_ != nullptr && !descr_->has_custom_ui_)
    {
      force_generic_ui_ = true;
    }
}

void
to_json (nlohmann::json &j, const PluginConfiguration &p)
{
  j = nlohmann::json{
    { PluginConfiguration::kIdentityKey,       p.identity ()       },
    { PluginConfiguration::kNameKey,           p.get_name ()       },
    { PluginConfiguration::kForceGenericUIKey, p.force_generic_ui_ },
  };
}

void
from_json (const nlohmann::json &j, PluginConfiguration &p)
{
  p.descr_.reset ();
  j.at (PluginConfiguration::kIdentityKey).get_to (p.identity_);
  j.at (PluginConfiguration::kNameKey).get_to (p.name_);
  p.force_generic_ui_ = j.value (PluginConfiguration::kForceGenericUIKey, false);
}
}
