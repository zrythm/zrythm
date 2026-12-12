// SPDX-FileCopyrightText: © 2018-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "zrythm-config.h"

#include <algorithm>
#include <memory>

#include "bootstrap/plugin_manager.h"
#include "bootstrap/plugin_protocol_paths.h"
#include "plugins/faust/faust_registry.h"
#include "plugins/lv2_plugin_format.h"
#include "plugins/lv2_world.h"
#include "plugins/modulators/modulator.h"
#include "plugins/out_of_process_scanner.h"
#include "plugins/plugin_scan_format.h"
#include "utils/io_utils.h"
#include "utils/logger.h"

#include <QtConcurrent>
#include <QtEnvironmentVariables>

#include <nlohmann/json.hpp>

using namespace zrythm::bootstrap;

bool
zrythm::bootstrap::known_plugin_file_missing (
  const zrythm::plugins::PluginDescriptor &descriptor)
{
  // internal (Faust) plugins are not file-based
  if (descriptor.protocol_ == zrythm::plugins::Protocol::ProtocolType::Internal)
    return false;

  const auto path = std::get_if<std::filesystem::path> (&descriptor.path_or_id_);
  if (path == nullptr || !path->is_absolute ())
    return false;

  return !std::filesystem::exists (*path);
}

PluginManager::PluginManager (
  zrythm::plugins::ProtocolPluginPathsProvider plugin_paths_provider,
  const utils::UserDirectories                &user_dirs,
  IDirectoryManager                           &directory_manager,
  QObject *                                    parent)
    : PluginManager (
        std::move (plugin_paths_provider),
        user_dirs,
        directory_manager,
        nullptr,
        parent)
{
}

PluginManager::PluginManager (
  zrythm::plugins::ProtocolPluginPathsProvider plugin_paths_provider,
  const utils::UserDirectories                &user_dirs,
  IDirectoryManager                           &directory_manager,
  std::unique_ptr<zrythm::plugins::discovery::PluginScanner> plugin_scanner,
  QObject *                                                  parent)
    : QObject (parent),
      collections_ (PluginCollections::read_or_new (directory_manager)),
      user_dirs_ (user_dirs)
{
  // One LV2 world per process, shared by the scan format and the plugins
  // instantiated through get_lv2_world()
  lv2_world_ = std::make_shared<zrythm::plugins::Lv2World> (
    zrythm::plugins::Lv2PluginFormat::get_spec_bundles_dir ());
  scan_formats_ =
    std::make_shared<zrythm::plugins::PluginScanFormatManager> (lv2_world_);
  catalog_ = std::make_shared<zrythm::plugins::discovery::PluginCatalog> ();
  scanner_ = std::make_unique<zrythm::plugins::PluginScanManager> (
    catalog_, scan_formats_, std::move (plugin_paths_provider),
    plugin_scanner != nullptr
      ? std::move (plugin_scanner)
      : std::make_unique<
          zrythm::plugins::discovery::OutOfProcessPluginScanner> ());

  QObject::connect (
    scanner_.get (),
    &::zrythm::plugins::PluginScanManager::currentlyScanningPluginChanged, this,
    &PluginManager::currentlyScanningPluginChanged);
  QObject::connect (
    scanner_.get (), &::zrythm::plugins::PluginScanManager::scanningChanged,
    this, &PluginManager::scanningChanged);
  QObject::connect (
    scanner_.get (), &::zrythm::plugins::PluginScanManager::scanningFinished,
    this, &PluginManager::onScannerScanFinished);

  add_internal_plugins_to_catalog ();
}

void
PluginManager::add_internal_plugins_to_catalog ()
{
  for (const auto &info : zrythm::plugins::faust::available_faust_plugins ())
    {
      catalog_->add_descriptor (
        zrythm::plugins::faust::make_faust_plugin_descriptor (info));
    }
  for (
    const auto &descriptor_id :
    zrythm::plugins::modulators::Modulator::available_descriptor_ids ())
    {
      catalog_->add_descriptor (
        zrythm::plugins::modulators::Modulator::make_descriptor (descriptor_id));
    }
}

void
PluginManager::add_category_and_author (
  const utils::Utf8String &category,
  const utils::Utf8String &author)
{
  if (!category.is_ascii ())
    {
      z_warning ("Ignoring non-ASCII plugin category name...");
    }
  if (!std::ranges::contains (plugin_categories_, category))
    {
      z_debug ("New category: {}", category);
      plugin_categories_.emplace_back (category);
    }

  if (!author.empty ())
    {
      if (!std::ranges::contains (plugin_authors_, author))
        {
          z_debug ("New author: {}", author);
          plugin_authors_.emplace_back (author);
        }
    }
}

std::filesystem::path
PluginManager::get_known_plugins_json_path () const
{
  return user_dirs_.plugin_scan_cache_dir () / u8"known_plugins.json";
}

void
PluginManager::serialize_known_plugins ()
{
  const auto known_plugins_path = get_known_plugins_json_path ();
  const auto known_plugins_path_str =
    utils::Utf8String::from_path (known_plugins_path);

  try
    {
      utils::io::mkdir (known_plugins_path.parent_path ());
      utils::io::set_file_contents (
        known_plugins_path,
        utils::Utf8String::from_utf8_encoded_string (
          catalog_->serialize ().dump ()));
      z_debug ("Saved known plugins to {}", known_plugins_path_str);
    }
  catch (const std::exception &e)
    {
      z_warning (
        "Failed to save known plugins to {}: {}", known_plugins_path_str,
        e.what ());
    }
}

void
PluginManager::deserialize_known_plugins ()
{
  const auto known_plugins_path = get_known_plugins_json_path ();
  const auto known_plugins_path_str =
    utils::Utf8String::from_path (known_plugins_path);

  if (!std::filesystem::exists (known_plugins_path))
    {
      z_info ("No known plugins file found at {}", known_plugins_path_str);
      add_internal_plugins_to_catalog ();
      return;
    }

  try
    {
      const auto contents = utils::io::read_file_contents (known_plugins_path);
      const auto json = nlohmann::json::parse (utils::to_std_string (contents));
      catalog_->deserialize (json);
      z_debug ("Loaded known plugins from {}", known_plugins_path_str);

      int num_pruned = 0;
      for (const auto &descriptor : catalog_->descriptors ())
        {
          if (known_plugin_file_missing (*descriptor))
            {
              catalog_->remove_descriptor (*descriptor);
              ++num_pruned;
            }
        }
      if (num_pruned > 0)
        {
          z_info ("Pruned {} known plugins with missing files", num_pruned);
        }
    }
  catch (const std::exception &e)
    {
      z_warning (
        "Failed to load known plugins from {}: {}", known_plugins_path_str,
        e.what ());
      catalog_->clear ();
    }

  add_internal_plugins_to_catalog ();
}

void
PluginManager::onScannerScanFinished ()
{
  serialize_known_plugins ();
  Q_EMIT scanFinished ();
}

void
PluginManager::beginScan ()
{
  if (qEnvironmentVariableIsSet ("ZRYTHM_SKIP_PLUGIN_SCAN"))
    {
      Q_EMIT scanFinished ();
      return;
    }

  if (!known_plugins_loaded_)
    {
      deserialize_known_plugins ();
      known_plugins_loaded_ = true;
    }

  scanner_->beginScan ();
}

void
PluginManager::rescanAll ()
{
  if (qEnvironmentVariableIsSet ("ZRYTHM_SKIP_PLUGIN_SCAN"))
    {
      Q_EMIT scanFinished ();
      return;
    }

  if (!known_plugins_loaded_)
    {
      deserialize_known_plugins ();
      known_plugins_loaded_ = true;
    }

  scanner_->beginFullRescan ();
}

void
PluginManager::clear_plugins ()
{
  catalog_->clear ();
  plugin_categories_.clear ();
  plugin_authors_.clear ();

  add_internal_plugins_to_catalog ();
}
