// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <functional>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "actions/plugin_operator.h"
#include "plugins/plugin.h"
#include "services/clipboard.h"
#include "structure/tracks/plugin_owner_lookup.h"
#include "structure/tracks/track.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include <QPointer>

#include "operations/job.h"
#include "operations/operation_dispatcher.h"
#include "operations/plugin_operations.h"
#include <nlohmann/json.hpp>

namespace zrythm::actions
{

namespace
{

/** The plugins of @p plugins that are not null. */
std::vector<plugins::Plugin *>
live_plugins_of (const QList<plugins::Plugin *> &plugins)
{
  return plugins | std::views::filter ([] (const auto * plugin) {
           return plugin != nullptr;
         })
         | std::ranges::to<std::vector> ();
}

/** The UUIDs in the `plugins` array of the result of @p report. */
QStringList
pasted_uuid_strings_of (const operations::OperationReport &report)
{
  QStringList uuid_strings;
  for (const auto &uuid : report.result.at ("plugins"))
    {
      uuid_strings.append (
        utils::Utf8String::from_utf8_encoded_string (uuid.get<std::string> ())
          .to_qstring ());
    }
  return uuid_strings;
}

/** The message of @p report, which is not an applied report. */
QString
message_of (const operations::OperationReport &report)
{
  return utils::Utf8String::from_utf8_encoded_string (report.message)
    .to_qstring ();
}

} // namespace

PluginOperator::PluginOperator (
  operations::OperationDispatcher &operation_dispatcher,
  QObject *                        parent)
    : QObject (parent), operation_dispatcher_ (operation_dispatcher)
{
  auto * clipboard = operation_dispatcher_.environment ().clipboard ();
  if (clipboard != nullptr)
    {
      connect (
        clipboard, &services::Clipboard::payloadChanged, this,
        &PluginOperator::canPastePluginsChanged);
    }
}

bool
PluginOperator::canPastePlugins () const
{
  const auto * clipboard = operation_dispatcher_.environment ().clipboard ();
  return clipboard != nullptr && clipboard->has_plugins ();
}

void
PluginOperator::movePlugins (
  QList<plugins::Plugin *>   plugins,
  plugins::PluginGroup *     target_group,
  structure::tracks::Track * target_track,
  int                        target_start_index)
{
  if (target_group == nullptr)
    {
      z_warning ("movePlugins: no group to move the plugins to");
      return;
    }
  auto      &env = operation_dispatcher_.environment ();
  const auto track =
    target_track != nullptr
      ? std::optional (std::ref (*target_track))
      : structure::tracks::find_track_holding (
          *target_group, env.track_collection (), env.singleton_tracks ());
  report_result (operation_dispatcher_.invoke (
    operations::plugin_move_operation (), live_plugins_of (plugins),
    track.has_value ()
      ? std::optional<structure::tracks::Track *> (&track->get ())
      : std::nullopt,
    target_group->type (),
    target_start_index >= 0
      ? std::optional<int> (target_start_index)
      : std::nullopt));
}

void
PluginOperator::removePlugins (QList<plugins::Plugin *> plugins)
{
  report_result (operation_dispatcher_.invoke (
    operations::plugin_remove_operation (), live_plugins_of (plugins)));
}

bool
PluginOperator::copyPlugins (QList<plugins::Plugin *> plugins)
{
  const auto report = operation_dispatcher_.invoke (
    operations::plugin_copy_operation (), live_plugins_of (plugins));
  report_result (report);
  return report.applied ();
}

bool
PluginOperator::cutPlugins (QList<plugins::Plugin *> plugins)
{
  const auto report = operation_dispatcher_.invoke (
    operations::plugin_cut_operation (), live_plugins_of (plugins));
  report_result (report);
  return report.applied ();
}

void
PluginOperator::pastePlugins (plugins::PluginGroup * target_group, int index)
{
  if (target_group == nullptr)
    {
      z_warning ("pastePlugins: no group to paste the plugins into");
      return;
    }
  auto      &env = operation_dispatcher_.environment ();
  const auto track = structure::tracks::find_track_holding (
    *target_group, env.track_collection (), env.singleton_tracks ());
  report_when_attached (
    operation_dispatcher_.invoke (
      operations::plugin_paste_operation (),
      track.has_value ()
        ? std::optional<structure::tracks::Track *> (&track->get ())
        : std::nullopt,
      target_group->type (),
      index >= 0 ? std::optional<int> (index) : std::nullopt),
    target_group);
}

void
PluginOperator::duplicatePlugins (
  QList<plugins::Plugin *> plugins,
  plugins::PluginGroup *   group)
{
  if (group == nullptr)
    {
      z_warning ("duplicatePlugins: no group to duplicate the plugins in");
      return;
    }
  report_when_attached (
    operation_dispatcher_.invoke (
      operations::plugin_duplicate_operation (), live_plugins_of (plugins)),
    group);
}

void
PluginOperator::report_result (const operations::OperationReport &report)
{
  if (!report.applied ())
    {
      refuse_operation (message_of (report));
    }
}

void
PluginOperator::report_when_attached (
  const operations::OperationReport &report,
  plugins::PluginGroup *             group)
{
  if (!report.job.has_value ())
    {
      report_plugins_attached (report, group);
      return;
    }

  // The plugins join their group when their job ends. The track of the
  // group may be removed while the job runs
  const QPointer<plugins::PluginGroup> group_guard (group);
  operations::call_when_job_ends (
    operation_dispatcher_.environment ().jobs (), report.job->id, *this,
    [this, group_guard] (const operations::OperationReport &ended) {
      if (group_guard.isNull ())
        {
          z_warning (
            "The plugin group that was to hold the pasted plugins was "
            "removed while they instantiated");
          return;
        }
      report_plugins_attached (ended, group_guard.data ());
    });
}

void
PluginOperator::report_plugins_attached (
  const operations::OperationReport &report,
  plugins::PluginGroup *             group)
{
  if (!report.applied ())
    {
      refuse_operation (message_of (report));
      return;
    }
  if (
    !report.result.is_object () || !report.result.contains ("plugins")
    || !report.result.at ("plugins").is_array ())
    {
      z_warning ("An operation that attaches plugins returned no plugins");
      return;
    }
  Q_EMIT pluginsAttached (group, pasted_uuid_strings_of (report));
}

void
PluginOperator::refuse_operation (const QString &reason)
{
  z_warning ("Refusing operation: {}", utils::Utf8String::from_qstring (reason));
  Q_EMIT operationRefused (reason);
}

} // namespace zrythm::actions
