// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "plugins/plugin_all.h"
#include "plugins/plugin_group.h"
#include "structure/tracks/track_all.h"

#include <QStringList>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::operations
{
class OperationDispatcher;
struct OperationReport;
}

namespace zrythm::actions
{

/**
 * @brief Moves, removes, copies, cuts, pastes and duplicates the
 * plugins of the project through the plugin.* operations.
 *
 * A call that its operation refuses, or that fails, emits
 * operationRefused(). A paste or a duplication whose plugins
 * instantiate asynchronously emits pluginsAttached() when they joined
 * their group.
 */
class PluginOperator : public QObject
{
  Q_OBJECT
  Q_PROPERTY (
    bool canPastePlugins READ canPastePlugins NOTIFY canPastePluginsChanged FINAL)
  QML_ELEMENT
  QML_UNCREATABLE ("Needs an operation dispatcher")

public:
  explicit PluginOperator (
    operations::OperationDispatcher &operation_dispatcher,
    QObject *                        parent = nullptr);

  /** Whether the clipboard holds plugins that can be pasted. */
  [[nodiscard]] bool canPastePlugins () const;

  /**
   * @brief Moves one or more plugins to @p target_group.
   *
   * The group of each plugin is found from its UUID.
   *
   * @param plugins Plugins to move.
   * @param target_group Group to move the plugins into.
   * @param target_track Track owning @p target_group, or null to look
   * it up; the lookup gives no track for the rack of the modulators
   * that belong to no track.
   * @param target_start_index Position of the first plugin in the
   * target group. -1 puts the plugins at the end.
   */
  Q_INVOKABLE void movePlugins (
    QList<plugins::Plugin *>   plugins,
    plugins::PluginGroup *     target_group,
    structure::tracks::Track * target_track,
    int                        target_start_index = -1);

  /**
   * @brief Removes one or more plugins from the project.
   *
   * @param plugins Plugins to remove.
   */
  Q_INVOKABLE void removePlugins (QList<plugins::Plugin *> plugins);

  /**
   * @brief Copies @p plugins to the clipboard.
   *
   * @return False when the copy was refused; operationRefused() then
   * carries the reason and the clipboard keeps its previous contents.
   */
  Q_INVOKABLE bool copyPlugins (QList<plugins::Plugin *> plugins);

  /**
   * @brief Copies @p plugins to the clipboard, then removes them in
   * one undo step.
   *
   * @return False when the call was refused; the project and the
   * clipboard are then unchanged.
   */
  Q_INVOKABLE bool cutPlugins (QList<plugins::Plugin *> plugins);

  /**
   * @brief Pastes the plugins of the clipboard into @p target_group.
   *
   * A paste that the operation refuses emits operationRefused(). The
   * pasted plugins emit pluginsAttached() when they joined the group,
   * which is during this call when every plugin instantiated at once.
   *
   * @param target_group Group to paste into.
   * @param index Position to insert at (-1 appends).
   */
  Q_INVOKABLE void
  pastePlugins (plugins::PluginGroup * target_group, int index = -1);

  /**
   * @brief Duplicates @p plugins inside @p group, inserting after the
   * last duplicated plugin. The clipboard stays as it is.
   *
   * A duplication that the operation refuses emits operationRefused().
   * The copies emit pluginsAttached() when they joined the group.
   *
   * @param plugins Plugins to duplicate; they must be in one group.
   * @param group The group that holds @p plugins, reported by
   * pluginsAttached() when the copies joined it.
   */
  Q_INVOKABLE void duplicatePlugins (
    QList<plugins::Plugin *> plugins,
    plugins::PluginGroup *   group);

Q_SIGNALS:
  /**
   * @brief Emitted when an operation was refused or failed, with the
   * reason.
   */
  void operationRefused (const QString &reason);

  /**
   * @brief Emitted when the plugins of a paste or a duplication joined
   * @p group.
   *
   * @param group The group the plugins joined.
   * @param uuidStrings The UUIDs of the plugins, without braces.
   */
  void
  pluginsAttached (plugins::PluginGroup * group, const QStringList &uuidStrings);

  void canPastePluginsChanged ();

private:
  /**
   * @brief Reports @p report of a call that attaches no plugins: emits
   * operationRefused() when the call was refused or failed.
   */
  void report_result (const operations::OperationReport &report);

  /**
   * @brief Reports @p report of a call that attaches plugins to @p
   * group: when its plugins joined the group, which is in the call
   * when the report has no job and when the job ended otherwise.
   */
  void report_when_attached (
    const operations::OperationReport &report,
    plugins::PluginGroup *             group);

  /**
   * @brief Reports the end of a call that attached plugins to @p
   * group: emits pluginsAttached() when they joined, and
   * operationRefused() when the call failed.
   */
  void report_plugins_attached (
    const operations::OperationReport &report,
    plugins::PluginGroup *             group);

  /** Logs @p reason and emits operationRefused(). */
  void refuse_operation (const QString &reason);

  operations::OperationDispatcher &operation_dispatcher_;
};

} // namespace zrythm::actions
