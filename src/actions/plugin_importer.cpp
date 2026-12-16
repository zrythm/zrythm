// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <memory>
#include <optional>
#include <utility>

#include "actions/plugin_importer.h"
#include "structure/tracks/channel.h"
#include "structure/tracks/track_collection.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include <QMetaObject>

#include "operations/job.h"
#include "operations/operation_dispatcher.h"
#include "operations/plugin_operations.h"

namespace zrythm::actions
{

namespace
{

/**
 * The track that owns @p group, or no value when @p group is the rack
 * of the modulators that belong to no track.
 */
std::optional<structure::tracks::Track *>
owning_track_of (
  const plugins::PluginGroup               &group,
  const structure::tracks::TrackCollection &tracks)
{
  for (const auto &track_ref : tracks.tracks ())
    {
      auto *       track = track_ref.get ();
      const auto * channel = track->channel ();
      if (
        track->modulators () == &group
        || (channel != nullptr
            && (channel->instruments () == &group
                || channel->midiFx () == &group
                || channel->inserts () == &group)))
        {
          return track;
        }
    }
  return std::nullopt;
}

/** The message of @p report, which is not an applied report. */
QString
message_of (const operations::OperationReport &report)
{
  return utils::Utf8String::from_utf8_encoded_string (report.message)
    .to_qstring ();
}

} // namespace

PluginImporter::PluginImporter (
  operations::OperationDispatcher &operation_dispatcher,
  PluginImportedHandler            instantiation_finished_handler,
  QObject *                        parent)
    : QObject (parent), operation_dispatcher_ (operation_dispatcher),
      instantiation_finished_handler_ (std::move (instantiation_finished_handler))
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
  const auto owner = owning_track_of (
    *group, operation_dispatcher_.environment ().track_collection ());
  // plugin.add gives a plugin without a track a new track, unless it is
  // a modulator; the rack of the modulators that belong to no track is
  // the group that no track owns
  if (
    !owner.has_value () && descriptor != nullptr && !descriptor->isModulator ())
    {
      const auto reason = utils::Utf8String::from_utf8_encoded_string (
        "the rack of the modulators that belong to no track holds "
        "modulators only");
      z_warning (
        "Plugin '{}' could not be added: {}",
        utils::Utf8String::from_qstring (descriptor->name ()), reason);
      Q_EMIT instantiationFailed (descriptor->name (), reason.to_qstring ());
      return;
    }
  import (
    descriptor, owner, index >= 0 ? std::optional<int> (index) : std::nullopt);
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
      report_end (report, plugin_name);
      return;
    }

  // The plugin joins its group when its job ends. The lambda holds the
  // handle of its own connection and disconnects itself at that point.
  auto      &jobs = operation_dispatcher_.environment ().jobs ();
  const auto job_id =
    utils::Utf8String::from_utf8_encoded_string (report.job->id).to_qstring ();
  const auto connection = std::make_shared<QMetaObject::Connection> ();
  *connection = connect (
    &jobs, &operations::JobTracker::jobChanged, this,
    [this, &jobs, job_id, plugin_name, connection] (const QString &id) {
      if (id != job_id)
        {
          return;
        }
      const auto id_text = utils::Utf8String::from_qstring (id);
      const auto job = jobs.find (id_text.view ());
      if (!job.has_value () || !job->ended ())
        {
          return;
        }
      QObject::disconnect (*connection);
      const auto ended = jobs.report_of (id_text.view ());
      if (!ended.has_value ())
        {
          return;
        }
      report_end (*ended, plugin_name);
    });
}

void
PluginImporter::report_end (
  const operations::OperationReport &report,
  const QString                     &plugin_name)
{
  if (!report.applied ())
    {
      z_warning (
        "Plugin '{}' could not be added: {}",
        utils::Utf8String::from_qstring (plugin_name),
        utils::Utf8String::from_utf8_encoded_string (report.message));
      Q_EMIT instantiationFailed (plugin_name, message_of (report));
      return;
    }
  if (!report.result.is_object () || !report.result.contains ("plugin"))
    {
      z_warning (
        "plugin.add returned no plugin for '{}'",
        utils::Utf8String::from_qstring (plugin_name));
      return;
    }
  plugin_added (
    utils::Utf8String::from_utf8_encoded_string (
      report.result.at ("plugin").get<std::string> ())
      .to_qstring ());
}

void
PluginImporter::plugin_added (const QString &plugin_uuid)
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

} // namespace zrythm::actions
