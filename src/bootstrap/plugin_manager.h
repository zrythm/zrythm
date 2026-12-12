// SPDX-FileCopyrightText: © 2018-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <filesystem>
#include <memory>
#include <vector>

#include "bootstrap/plugin_collections.h"
#include "plugins/plugin_catalog.h"
#include "plugins/plugin_configuration.h"
#include "plugins/plugin_descriptor.h"
#include "plugins/plugin_scan_manager.h"
#include "plugins/plugin_scan_protocol.h"
#include "utils/qt.h"
#include "utils/user_directories.h"

#include <QObject>
#include <QString>

namespace zrythm::plugins
{
class Lv2World;
class PluginScanFormatManager;
}

namespace zrythm::bootstrap
{

/**
 * @brief Returns whether a descriptor refers to a plugin file that no longer
 * exists.
 *
 * Only file-based formats whose identifier is an absolute path are considered;
 * internal and other non-file-based identifiers always return false.
 */
bool
known_plugin_file_missing (const zrythm::plugins::PluginDescriptor &descriptor);

/**
 * The PluginManager is responsible for scanning and keeping track of available
 * Plugin's.
 */
class PluginManager : public QObject
{
  Q_OBJECT
  Q_PROPERTY (
    zrythm::plugins::discovery::PluginCatalog * pluginDescriptors READ
      getPluginDescriptors CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::plugins::PluginScanManager * scanner READ getScanner CONSTANT FINAL)
  Q_PROPERTY (
    QString currentlyScanningPlugin READ getCurrentlyScanningPlugin NOTIFY
      currentlyScanningPluginChanged FINAL)
  Q_PROPERTY (bool scanning READ isScanning NOTIFY scanningChanged FINAL)
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  using Protocol = zrythm::plugins::Protocol;
  using PluginConfiguration = zrythm::plugins::PluginConfiguration;

  /**
   * @param plugin_paths_provider Returns the search paths of a protocol.
   * @param user_dirs Directories that hold the cache of scanned plugins.
   * @param directory_manager Supplies the directory of the plugin
   *   collections file.
   * @param parent Parent object.
   */
  PluginManager (
    zrythm::plugins::ProtocolPluginPathsProvider plugin_paths_provider,
    const utils::UserDirectories                &user_dirs,
    IDirectoryManager                           &directory_manager,
    QObject *                                    parent = nullptr);

  /**
   * @param plugin_paths_provider Returns the search paths of a protocol.
   * @param user_dirs Directories that hold the cache of scanned plugins.
   * @param directory_manager Supplies the directory of the plugin
   *   collections file.
   * @param plugin_scanner Scanner backend; when null, defaults to the
   *   out-of-process scanner.
   * @param parent Parent object.
   */
  PluginManager (
    zrythm::plugins::ProtocolPluginPathsProvider plugin_paths_provider,
    const utils::UserDirectories                &user_dirs,
    IDirectoryManager                           &directory_manager,
    std::unique_ptr<zrythm::plugins::discovery::PluginScanner> plugin_scanner,
    QObject * parent = nullptr);

  QString getCurrentlyScanningPlugin () const
  {
    return scanner_->getCurrentlyScanningPlugin ();
  }

  [[nodiscard]] bool isScanning () const { return scanner_->isScanning (); }

  ::zrythm::plugins::PluginScanManager * getScanner () const
  {
    return scanner_.get ();
  }

  zrythm::plugins::discovery::PluginCatalog * getPluginDescriptors () const
  {
    return catalog_.get ();
  }

  Q_INVOKABLE void beginScan ();

  /**
   * @brief Clears the failed-plugin blacklist and rescans every configured
   * plugin path, pruning non-built-in descriptors outside those paths on
   * completion.
   */
  Q_INVOKABLE void rescanAll ();

  std::shared_ptr<juce::AudioPluginFormatManager> get_format_manager () const
  {
    return scan_formats_->juce_format_manager ();
  }

  /**
   * @brief Returns the process-wide LV2 world owned by this manager,
   * shared by the scan format and instantiated LV2 plugins.
   */
  const std::shared_ptr<zrythm::plugins::Lv2World> &get_lv2_world () const
  {
    return lv2_world_;
  }

  void clear_plugins ();

  /**
   * @brief Returns the number of new plugins scanned this time (as opposed to
   * known ones).
   */
  int get_num_new_plugins () const { return num_new_plugins_; }

  Q_SIGNAL void scanFinished ();
  Q_SIGNAL void scanningChanged ();
  Q_SIGNAL void currentlyScanningPluginChanged (const QString &plugin);

  /**
   * @brief Called by the scanner when it has finished scanning.
   */
  Q_SLOT void onScannerScanFinished ();

private:
  /**
   * @brief Adds the given category and author to the lists of plugin categories
   * and authors, if not already present.
   */
  void add_category_and_author (
    const utils::Utf8String &category,
    const utils::Utf8String &author);

  std::filesystem::path get_known_plugins_json_path () const;
  void                  serialize_known_plugins ();
  void                  deserialize_known_plugins ();

  /**
   * @brief Adds descriptors for bundled internal (Faust) plugins to the
   * catalog, if not already present.
   */
  void add_internal_plugins_to_catalog ();

private:
  /** Plugin categories. */
  std::vector<utils::Utf8String> plugin_categories_;

  /** Plugin authors. */
  std::vector<utils::Utf8String> plugin_authors_;

  std::shared_ptr<zrythm::plugins::PluginScanFormatManager> scan_formats_;

  std::shared_ptr<zrythm::plugins::Lv2World> lv2_world_;

  /** Catalog of scanned plugin descriptors exposed to QML. */
  std::shared_ptr<zrythm::plugins::discovery::PluginCatalog> catalog_;

  /** Plugin collections. */
  std::unique_ptr<PluginCollections> collections_;

  utils::UserDirectories user_dirs_;

  std::unique_ptr<::zrythm::plugins::PluginScanManager> scanner_;

  /** Whether known_plugins.json has already been loaded into the catalog. */
  bool known_plugins_loaded_{ false };

  /** Number of newly scanned (newly cached) plugins. */
  int num_new_plugins_{};
};

} // namespace zrythm::bootstrap
