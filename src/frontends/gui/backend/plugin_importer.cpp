// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <optional>
#include <utility>

#include "frontends/gui/backend/operation_reporter.h"
#include "frontends/gui/backend/plugin_importer.h"
#include "structure/tracks/plugin_owner_lookup.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include "operations/job.h"
#include "operations/operation_dispatcher.h"
#include "operations/plugin_operations.h"

namespace zrythm::frontends::gui
{

PluginImporter::PluginImporter (
  operations::OperationDispatcher &operation_dispatcher,
  PluginImportedHandler            instantiation_finished_handler,
  OperationReporter               &reporter,
  QObject *                        parent)
    : QObject (parent), operation_dispatcher_ (operation_dispatcher),
      instantiation_finished_handler_ (std::move (instantiation_finished_handler)),
      reporter_ (reporter)
{
}

void
PluginImporter::importPluginToNewTrack (
  const plugins::PluginDescriptor * descriptor)
{
  import (descriptor, std::nullopt, std::nullopt);
}

void
PluginImporter::importPluginToGroup (
  const plugins::PluginDescriptor * descriptor,
  plugins::PluginGroup *            group,
  int                               index)
{
  if (group == nullptr)
    {
      z_warning ("Cannot import a plugin into no plugin group");
      return;
    }
  // plugin.add gives a plugin without a track a new track, unless it is
  // a modulator; the rack of the modulators that belong to no track is
  // the group that no track owns
  auto      &env = operation_dispatcher_.environment ();
  const auto owner = structure::tracks::find_track_holding (
    *group, env.track_collection (), env.singleton_tracks ());
  if (
    !owner.has_value () && descriptor != nullptr && !descriptor->isModulator ())
    {
      reporter_.report_plugin_not_added (
        descriptor->name (),
        QStringLiteral (
          "the rack of the modulators that belong to no track holds "
          "modulators only"));
      return;
    }
  import (
    descriptor,
    owner.has_value ()
      ? std::optional<structure::tracks::Track *> (&owner->get ())
      : std::nullopt,
    index >= 0 ? std::optional<int> (index) : std::nullopt);
}

void
PluginImporter::importPluginToTrack (
  const plugins::PluginDescriptor * descriptor,
  structure::tracks::Track *        track)
{
  import (
    descriptor,
    track != nullptr
      ? std::optional<structure::tracks::Track *> (track)
      : std::nullopt,
    std::nullopt);
}

void
PluginImporter::import (
  const plugins::PluginDescriptor *         descriptor,
  std::optional<structure::tracks::Track *> track,
  std::optional<int>                        index)
{
  if (descriptor == nullptr)
    {
      z_warning ("Cannot import a plugin without a descriptor");
      return;
    }
  const auto                            plugin_name = descriptor->name ();
  const operations::PluginDescriptorRef requested{
    .identity = descriptor->identity (),
    .path_or_id = descriptor->source_identifier ()
  };
  const auto report = operation_dispatcher_.invoke (
    operations::plugin_add_operation (), requested, track, index);
  report_when_ended (report, plugin_name);
}

void
PluginImporter::report_when_ended (
  const operations::OperationReport &report,
  const QString                     &plugin_name)
{
  if (!report.job.has_value ())
    {
      report_result (report, plugin_name);
      return;
    }

  // The plugin joins its group when its job ends
  operations::call_when_job_ends (
    operation_dispatcher_.environment ().jobs (), report.job->id, *this,
    [this, plugin_name] (const operations::OperationReport &ended) {
      report_result (ended, plugin_name);
    });
}

void
PluginImporter::report_result (
  const operations::OperationReport &report,
  const QString                     &plugin_name)
{
  if (!report.applied ())
    {
      reporter_.report_plugin_not_added (
        plugin_name,
        utils::Utf8String::from_utf8_encoded_string (report.message)
          .to_qstring ());
      return;
    }
  if (!report.result.is_object () || !report.result.contains ("plugin"))
    {
      z_warning (
        "plugin.add returned no plugin for '{}'",
        utils::Utf8String::from_qstring (plugin_name));
      return;
    }
  report_plugin_added (
    utils::Utf8String::from_utf8_encoded_string (
      report.result.at ("plugin").get<std::string> ())
      .to_qstring ());
}

void
PluginImporter::report_plugin_added (const QString &plugin_uuid)
{
  if (!instantiation_finished_handler_)
    {
      return;
    }
  auto  &registry = operation_dispatcher_.environment ().object_registry ();
  auto * plugin = qobject_cast<plugins::Plugin *> (
    registry.find_by_raw_uuid (QUuid (plugin_uuid)));
  if (plugin == nullptr)
    {
      z_warning (
        "The added plugin with UUID {} is not registered",
        utils::Utf8String::from_qstring (plugin_uuid));
      return;
    }
  instantiation_finished_handler_ (
    plugins::PluginUuidReference{ plugin->get_uuid (), registry });
}

} // namespace zrythm::frontends::gui
