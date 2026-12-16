// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <functional>
#include <optional>

#include "plugins/plugin.h"
#include "plugins/plugin_descriptor.h"
#include "plugins/plugin_group.h"
#include "structure/tracks/track.h"

#include <QObject>

#include "operations/operation.h"

namespace zrythm::operations
{
class OperationDispatcher;
}

namespace zrythm::actions
{

/**
 * @brief Adds installed plugins to the project through the plugin.add
 * operation and reports how each add ended.
 */
class PluginImporter : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  /**
   * @brief Handler invoked when an imported plugin has been instantiated
   * and added to the project.
   */
  using PluginImportedHandler =
    std::function<void (plugins::PluginUuidReference)>;

  explicit PluginImporter (
    operations::OperationDispatcher &operation_dispatcher,
    PluginImportedHandler            instantiation_finished_handler,
    QObject *                        parent = nullptr);

  /**
   * @brief Adds the plugin to a new track of the type it needs. A
   * modulator is added to the rack of the modulators that belong to no
   * track.
   *
   * @param descriptor The plugin descriptor to import.
   */
  Q_INVOKABLE void
  importPluginToNewTrack (const plugins::PluginDescriptor * descriptor);

  /**
   * @brief Adds the plugin to the track that owns @p group, in the
   * group of the track that fits the category of the plugin, at @p
   * index. The add is refused when that track has no such group. @p
   * group can also be the rack of the modulators that belong to no
   * track, which takes modulators only.
   *
   * @param descriptor The plugin descriptor to import.
   * @param group A plugin group of the track to add the plugin to, or
   * the rack of the modulators that belong to no track.
   * @param index Position to insert at in the group (-1 = append).
   */
  Q_INVOKABLE void importPluginToGroup (
    const plugins::PluginDescriptor * descriptor,
    plugins::PluginGroup *            group,
    int                               index = -1);

  /**
   * @brief Adds the plugin to the group of @p track that fits its
   * category. A null @p track adds the plugin to a new track.
   *
   * @param descriptor The plugin descriptor to import.
   * @param track The track to add the plugin to.
   */
  Q_INVOKABLE void importPluginToTrack (
    const plugins::PluginDescriptor * descriptor,
    structure::tracks::Track *        track);

  /**
   * @brief Emitted when the add of a plugin was refused, when the plugin
   * could not be created, or when it failed to instantiate.
   */
  Q_SIGNAL void
  instantiationFailed (const QString &pluginName, const QString &error);

private:
  /**
   * @brief Adds @p descriptor through plugin.add, to @p track and @p
   * index when they are given.
   */
  void import (
    const plugins::PluginDescriptor *         descriptor,
    std::optional<structure::tracks::Track *> track,
    std::optional<int>                        index);

  /**
   * @brief Reports the end of the add that returned @p report: in the
   * call when the report has no job, and when the job of the report
   * ended otherwise.
   */
  void report_when_ended (
    const operations::OperationReport &report,
    const QString                     &plugin_name);

  /**
   * @brief Reports the result of an add whose final report is @p report:
   * through the imported handler when the add applied, and through
   * instantiationFailed when it did not.
   */
  void report_result (
    const operations::OperationReport &report,
    const QString                     &plugin_name);

  /** Passes the plugin with the UUID @p plugin_uuid to the imported handler. */
  void report_plugin_added (const QString &plugin_uuid);

private:
  operations::OperationDispatcher &operation_dispatcher_;
  PluginImportedHandler            instantiation_finished_handler_;
};

} // namespace zrythm::actions
