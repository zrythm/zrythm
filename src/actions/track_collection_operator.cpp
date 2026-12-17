// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "utils/format_qt.h"

#include "actions/track_collection_operator.h"
#include "services/clipboard.h"
#include "structure/tracks/track.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include "operations/job.h"
#include "operations/operation.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/track_operations.h"

namespace zrythm::actions
{

namespace
{

/** The tracks of @p tracks that are not null. */
std::vector<structure::tracks::Track *>
live_tracks_of (const QList<structure::tracks::Track *> &tracks)
{
  return tracks | std::views::filter ([] (const auto * track) {
           return track != nullptr;
         })
         | std::ranges::to<std::vector> ();
}

/** The message of @p report. */
QString
message_of (const operations::OperationReport &report)
{
  return utils::Utf8String::from_utf8_encoded_string (report.message)
    .to_qstring ();
}

/** The UUID strings in the array @p key of the result of @p report. */
QStringList
uuid_strings_of_result (
  const operations::OperationReport &report,
  std::string_view                   key)
{
  QStringList uuid_strings;
  if (!report.result.is_object ())
    {
      return uuid_strings;
    }
  const auto it = report.result.find (std::string (key));
  if (it == report.result.end () || !it->is_array ())
    {
      return uuid_strings;
    }
  for (const auto &entry : *it)
    {
      if (entry.is_string ())
        {
          uuid_strings.append (
            utils::Utf8String::from_utf8_encoded_string (
              entry.get_ref<const std::string &> ())
              .to_qstring ());
        }
    }
  return uuid_strings;
}

/** The integer @p key of the result of @p report, or 0 when absent. */
int
result_int (const operations::OperationReport &report, const char * key)
{
  if (!report.result.is_object ())
    {
      return 0;
    }
  const auto it = report.result.find (std::string (key));
  if (it == report.result.end () || !it->is_number_integer ())
    {
      return 0;
    }
  return it->get<int> ();
}

/** Whether the result of @p report carries @p key as true. */
bool
result_bool (const operations::OperationReport &report, const char * key)
{
  if (!report.result.is_object ())
    {
      return false;
    }
  const auto it = report.result.find (std::string (key));
  return it != report.result.end () && it->is_boolean () && it->get<bool> ();
}

} // namespace

TrackCollectionOperator::TrackCollectionOperator (
  operations::OperationDispatcher &operation_dispatcher,
  QObject *                        parent)
    : QObject (parent), operation_dispatcher_ (operation_dispatcher)
{
  auto * clipboard = operation_dispatcher_.environment ().clipboard ();
  if (clipboard != nullptr)
    {
      QObject::connect (
        clipboard, &services::Clipboard::payloadChanged, this,
        &TrackCollectionOperator::canPasteTracksChanged);
    }
}

bool
TrackCollectionOperator::canPasteTracks () const
{
  const auto * clipboard = operation_dispatcher_.environment ().clipboard ();
  return clipboard != nullptr && clipboard->has_tracks ();
}

void
TrackCollectionOperator::moveTracks (
  const QList<structure::tracks::Track *> &tracks,
  int                                      targetPosition,
  structure::tracks::Track *               targetFolder)
{
  auto live = live_tracks_of (tracks);
  if (live.empty ())
    {
      return;
    }
  std::optional<structure::tracks::Track *> target_folder;
  if (targetFolder != nullptr)
    {
      target_folder = targetFolder;
    }
  report_operation_problem (
    "Moving tracks",
    operation_dispatcher_.invoke (
      operations::track_move_operation (), std::move (live), targetPosition,
      target_folder));
}

void
TrackCollectionOperator::unsoloAllTracks ()
{
  report_operation_problem (
    "Unsoloing all tracks",
    operation_dispatcher_.invoke (operations::track_unsolo_all_operation ()));
}

void
TrackCollectionOperator::unmuteAllTracks ()
{
  report_operation_problem (
    "Unmuting all tracks",
    operation_dispatcher_.invoke (operations::track_unmute_all_operation ()));
}

void
TrackCollectionOperator::unlistenAllTracks ()
{
  report_operation_problem (
    "Unlistening all tracks",
    operation_dispatcher_.invoke (operations::track_unlisten_all_operation ()));
}

void
TrackCollectionOperator::deleteTracks (
  const QList<structure::tracks::Track *> &tracks)
{
  auto live = live_tracks_of (tracks);
  if (live.empty ())
    {
      return;
    }
  report_operation_problem (
    "Removing tracks",
    operation_dispatcher_.invoke (
      operations::track_remove_operation (), std::move (live)));
}

void
TrackCollectionOperator::deleteLane (structure::tracks::TrackLane * lane)
{
  if (lane == nullptr)
    {
      return;
    }
  report_operation_problem (
    "Deleting the lane",
    operation_dispatcher_.invoke (
      operations::track_remove_lane_operation (), lane));
}

bool
TrackCollectionOperator::copyTracks (
  const QList<structure::tracks::Track *> &tracks)
{
  auto live = live_tracks_of (tracks);
  if (live.empty ())
    {
      z_debug ("copyTracks: nothing selected");
      return false;
    }
  const auto report = operation_dispatcher_.invoke (
    operations::track_copy_operation (), std::move (live));
  if (report.applied ())
    {
      return true;
    }
  report_operation_problem ("Copying tracks", report);
  return false;
}

bool
TrackCollectionOperator::cutTracks (
  const QList<structure::tracks::Track *> &tracks)
{
  auto live = live_tracks_of (tracks);
  if (live.empty ())
    {
      z_debug ("cutTracks: nothing selected");
      return false;
    }
  const auto report = operation_dispatcher_.invoke (
    operations::track_cut_operation (), std::move (live));
  if (report.applied ())
    {
      return true;
    }
  report_operation_problem ("Cutting tracks", report);
  return false;
}

void
TrackCollectionOperator::pasteTracks (int target_position)
{
  const std::optional<int> position =
    target_position >= 0 ? std::optional<int> (target_position) : std::nullopt;
  const auto report = operation_dispatcher_.invoke (
    operations::track_paste_operation (), position);
  report_when_attached (report, true);
}

void
TrackCollectionOperator::duplicateTracks (
  const QList<structure::tracks::Track *> &tracks)
{
  auto live = live_tracks_of (tracks);
  if (live.empty ())
    {
      z_debug ("duplicateTracks: nothing selected");
      return;
    }
  const auto report = operation_dispatcher_.invoke (
    operations::track_duplicate_operation (), std::move (live));
  report_when_attached (report, false);
}

void
TrackCollectionOperator::report_operation_problem (
  std::string_view                   what,
  const operations::OperationReport &report)
{
  if (report.failed ())
    {
      z_error ("{} failed: {}", what, report.message);
    }
  else
    {
      z_warning ("{} refused: {}", what, report.message);
    }
  refuse_operation (message_of (report));
}

void
TrackCollectionOperator::report_when_attached (
  const operations::OperationReport &report,
  bool                               report_content_modified)
{
  if (!report.job.has_value ())
    {
      report_tracks_attached (report, report_content_modified);
      return;
    }
  operations::call_when_job_ends (
    operation_dispatcher_.environment ().jobs (), report.job->id, *this,
    [this, report_content_modified] (const operations::OperationReport &ended) {
      report_tracks_attached (ended, report_content_modified);
    });
}

void
TrackCollectionOperator::report_tracks_attached (
  const operations::OperationReport &report,
  bool                               report_content_modified)
{
  if (!report.applied ())
    {
      report_operation_problem ("Pasting or duplicating tracks", report);
      return;
    }
  const auto uuid_strings = uuid_strings_of_result (report, "tracks");
  if (uuid_strings.isEmpty ())
    {
      z_warning ("A track operation applied without naming tracks");
      return;
    }
  Q_EMIT tracksAttached (uuid_strings);
  if (!report_content_modified)
    {
      return;
    }
  const auto dropped = result_int (report, "dropped_audio_objects");
  const auto severed = result_int (report, "severed_references");
  if (dropped <= 0 && severed <= 0)
    {
      return;
    }
  QStringList parts;
  if (dropped > 0)
    {
      parts << tr ("%n audio item(s) were dropped", nullptr, dropped);
    }
  if (severed > 0)
    {
      parts << tr ("%n external reference(s) were severed", nullptr, severed);
    }
  const auto summary =
    parts.join (QStringLiteral (" · "))
    + (result_bool (report, "cross_project") ? tr (" (content from another project could not be resolved here)") : tr (" (content deleted after the copy could not be restored)"));
  z_warning ("Paste modified content: {}", summary);
  Q_EMIT pasteContentModified (summary);
}

void
TrackCollectionOperator::refuse_operation (const QString &reason)
{
  z_warning ("Refusing operation: {}", reason);
  Q_EMIT operationRefused (reason);
}

} // namespace zrythm::actions
