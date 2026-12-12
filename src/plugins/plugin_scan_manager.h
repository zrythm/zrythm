// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense
/*
 * This file incorporates work covered by the following copyright and
 * permission notice:
 * ---
 *
 * This file is part of the JUCE framework.
 * Copyright (c) Raw Material Software Limited
 *
 * JUCE is an open source framework subject to commercial or open source
 * licensing.
 *
 * By downloading, installing, or using the JUCE framework, or combining the
 * JUCE framework with any other source code, object code, content or any other
 * copyrightable work, you agree to the terms of the JUCE End User Licence
 * Agreement, and all incorporated terms including the JUCE Privacy Policy and
 * the JUCE Website Terms of Service, as applicable, which will bind you. If you
 * do not agree to the terms of these agreements, we will not license the JUCE
 * framework to you, and you must discontinue the installation or download
 * process and cease use of the JUCE framework.
 *
 * JUCE End User Licence Agreement: https://juce.com/legal/juce-8-licence/
 * JUCE Privacy Policy: https://juce.com/juce-privacy-policy
 * JUCE Website Terms of Service: https://juce.com/juce-website-terms-of-service/
 *
 * Or:
 *
 * You may also use this code under the terms of the AGPLv3:
 * https://www.gnu.org/licenses/agpl-3.0.en.html
 *
 * THE JUCE FRAMEWORK IS PROVIDED "AS IS" WITHOUT ANY WARRANTY, AND ALL
 * WARRANTIES, WHETHER EXPRESSED OR IMPLIED, INCLUDING WARRANTY OF
 * MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE, ARE DISCLAIMED.
 * ---
 * SPDX-FileCopyrightText: (c) Raw Material Software Limited
 * SPDX-License-Identifier: AGPL-3.0-only
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

#include "plugins/plugin_catalog.h"
#include "plugins/plugin_protocol.h"
#include "plugins/plugin_scan_format.h"
#include "plugins/plugin_scan_protocol.h"
#include "utils/file_path_list.h"
#include "utils/qt.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QThread>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::plugins
{

using discovery::PluginCatalog;
using discovery::PluginScanner;

//==============================================================================

using ProtocolPluginPathsProvider =
  std::function<std::unique_ptr<utils::FilePathList> (Protocol::ProtocolType)>;

using SearchPathsByProtocol =
  std::unordered_map<Protocol::ProtocolType, std::vector<std::filesystem::path>>;

class PluginScanManager;

namespace scanner_private
{
/**
 * @brief Worker that scans plugin identifiers outside the main thread.
 */
class Worker final : public QObject
{
  Q_OBJECT

public:
  Worker (
    PluginScanManager                       &scanner_,
    std::shared_ptr<PluginCatalog>           catalog,
    std::shared_ptr<PluginScanFormatManager> format_manager,
    SearchPathsByProtocol                    search_paths_by_protocol,
    PluginScanner *                          plugin_scanner,
    std::uint64_t                            scan_generation,
    bool                                     full_rescan);

public:
  Q_SLOT void process ();

  void requestStop ();

  Q_SIGNAL void finished ();

private:
  void process_scan ();

  PluginScanManager                       &scanner_;
  std::shared_ptr<PluginCatalog>           catalog_;
  std::shared_ptr<PluginScanFormatManager> format_manager_;
  SearchPathsByProtocol                    search_paths_by_protocol_;
  PluginScanner *                          plugin_scanner_;
  std::uint64_t                            scan_generation_;
  bool                                     full_rescan_{ false };
  std::atomic<bool>                        should_stop_{ false };
};
} // namespace scanner_private

//==============================================================================

/**
 * @brief Scans for plugins and manages the scanning process.
 *
 * The PluginScanManager class is responsible for scanning the system for
 * available plugins and managing the scanning process. It uses a worker thread
 * to perform the actual scanning, in order to avoid blocking the main thread.
 *
 * The PluginScanManager class provides a QML-friendly API for initiating the
 * scanning process and retrieving information about the currently scanning
 * plugin. It also emits signals to notify the rest of the application when the
 * scanning process has finished and when new plugins have been discovered.
 *
 * The PluginScanManager class is designed to be used in a Qt/QML-based
 * application, and it uses the Qt threading and signal/slot mechanisms to
 * manage the scanning process.
 */
class PluginScanManager final : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  Q_PROPERTY (
    QString currentlyScanningPlugin READ getCurrentlyScanningPlugin NOTIFY
      currentlyScanningPluginChanged FINAL)
  Q_PROPERTY (bool scanning READ isScanning NOTIFY scanningChanged FINAL)
  QML_UNCREATABLE ("")

  Q_DISABLE_COPY_MOVE (PluginScanManager)

public:
  PluginScanManager (
    std::shared_ptr<PluginCatalog>           catalog,
    std::shared_ptr<PluginScanFormatManager> format_manager,
    ProtocolPluginPathsProvider              plugin_paths_provider,
    std::unique_ptr<PluginScanner>           plugin_scanner,
    QObject *                                parent = nullptr);

  ~PluginScanManager () override;

  /**
   * @brief Request the worker thread to stop gracefully.
   */
  Q_INVOKABLE void requestStop ();

  friend class scanner_private::Worker;

  /**
   * @brief Starts an incremental plugin scan, skipping unchanged and
   * blacklisted plugins.
   */
  Q_INVOKABLE void beginScan ();

  /**
   * @brief Clears the blacklist and rescans every plugin found in the
   * configured search paths, pruning non-built-in descriptors that are no
   * longer present in those paths when the scan completes.
   */
  Q_INVOKABLE void beginFullRescan ();

  /**
   * @brief Returns whether a plugin scan is currently running.
   */
  [[nodiscard]] bool isScanning () const;

  /**
   * @brief Get the currently scanning plugin (property accessor).
   */
  QString getCurrentlyScanningPlugin () const;

  Q_SIGNAL void scanningFinished ();

  Q_SIGNAL void scanningChanged ();

  Q_SIGNAL void currentlyScanningPluginChanged (const QString &plugin);

private:
  enum class LifecycleState : std::uint8_t
  {
    Idle,
    Starting,
    Running,
    Finishing,
  };

  enum class ScanMode : std::uint8_t
  {
    Incremental,
    FullRescan,
  };

  static ScanMode merge_scan_modes (ScanMode a, ScanMode b);

  void set_currently_scanning_plugin (const QString &plugin);

  Q_SLOT void scan_finished ();

  /** Starts a scan now or schedules one after the active scan finishes. */
  void request_scan (ScanMode mode);

  /** Starts a new scan generation. Must be called with no scan thread active. */
  void start_scan (ScanMode mode);

  /** Cleans up a finished scan generation, notifies observers, and starts any
   * queued restart.
   */
  void finish_scan (std::uint64_t scan_generation);

private:
  std::shared_ptr<PluginCatalog>           catalog_;
  ProtocolPluginPathsProvider              plugin_paths_provider_;
  std::shared_ptr<PluginScanFormatManager> format_manager_;
  std::unique_ptr<PluginScanner>           plugin_scanner_;

  QString currently_scanning_plugin_;

  std::uint64_t           active_generation_{};
  LifecycleState          state_{ LifecycleState::Idle };
  ScanMode                active_scan_mode_{ ScanMode::Incremental };
  std::optional<ScanMode> pending_scan_mode_;

  // Temporaries
  utils::QObjectUniquePtr<QThread>                 scan_thread_;
  utils::QObjectUniquePtr<scanner_private::Worker> worker_;
};

} // namespace zrythm::plugins
