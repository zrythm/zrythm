// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "utils/format_qt.h"

#include "frontends/gui/backend/operation_reporter.h"
#include "frontends/gui/backend/track_collection_controller.h"
#include "services/clipboard.h"
#include "structure/tracks/track.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include "operations/job.h"
#include "operations/operation.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/track_operations.h"

namespace zrythm::frontends::gui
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

TrackCollectionController::TrackCollectionController (
  operations::OperationDispatcher &operation_dispatcher,
  OperationReporter               &reporter,
  QObject *                        parent)
    : QObject (parent), operation_dispatcher_ (operation_dispatcher),
      reporter_ (reporter)
{
  auto * clipboard = operation_dispatcher_.environment ().clipboard ();
  if (clipboard != nullptr)
    {
      QObject::connect (
        clipboard, &services::Clipboard::payloadChanged, this,
        &TrackCollectionController::canPasteTracksChanged);
    }
}

bool
TrackCollectionController::canPasteTracks () const
{
  const auto * clipboard = operation_dispatcher_.environment ().clipboard ();
  return clipboard != nullptr && clipboard->has_tracks ();
}

structure::tracks::Track *
TrackCollectionController::addTrack (structure::tracks::Track::Type trackType)
{
  const auto report = operation_dispatcher_.invoke (
    operations::track_add_operation (), trackType);
  if (!report.applied ())
    {
      reporter_.log ("Adding a track", report);
      return nullptr;
    }
  const auto uuid = report.added_uuid ("track");
  auto      &env = operation_dispatcher_.environment ();
  auto *     track = uuid.has_value () ? env.find_track (*uuid) : nullptr;
  if (track == nullptr)
    {
      z_warning ("track.add applied but names no track of the project");
    }
  return track;
}

void
TrackCollectionController::moveTracks (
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
  reporter_.report (
    "Moving the tracks",
    operation_dispatcher_.invoke (
      operations::track_move_operation (), std::move (live), targetPosition,
      target_folder));
}

void
TrackCollectionController::unsoloAllTracks ()
{
  reporter_.report (
    "Unsoloing all tracks",
    operation_dispatcher_.invoke (operations::track_unsolo_all_operation ()));
}

void
TrackCollectionController::unmuteAllTracks ()
{
  reporter_.report (
    "Unmuting all tracks",
    operation_dispatcher_.invoke (operations::track_unmute_all_operation ()));
}

void
TrackCollectionController::unlistenAllTracks ()
{
  reporter_.report (
    "Unlistening all tracks",
    operation_dispatcher_.invoke (operations::track_unlisten_all_operation ()));
}

void
TrackCollectionController::deleteTracks (
  const QList<structure::tracks::Track *> &tracks)
{
  auto live = live_tracks_of (tracks);
  if (live.empty ())
    {
      return;
    }
  reporter_.report (
    "Removing the tracks",
    operation_dispatcher_.invoke (
      operations::track_remove_operation (), std::move (live)));
}

void
TrackCollectionController::deleteLane (structure::tracks::TrackLane * lane)
{
  if (lane == nullptr)
    {
      return;
    }
  reporter_.report (
    "Deleting the lane",
    operation_dispatcher_.invoke (
      operations::track_remove_lane_operation (), lane));
}

bool
TrackCollectionController::copyTracks (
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
  reporter_.report ("Copying the tracks", report);
  return false;
}

bool
TrackCollectionController::cutTracks (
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
  reporter_.report ("Cutting the tracks", report);
  return false;
}

void
TrackCollectionController::pasteTracks (int target_position)
{
  const std::optional<int> position =
    target_position >= 0 ? std::optional<int> (target_position) : std::nullopt;
  report_when_attached (
    "Pasting the tracks",
    operation_dispatcher_.invoke (operations::track_paste_operation (), position),
    true);
}

void
TrackCollectionController::duplicateTracks (
  const QList<structure::tracks::Track *> &tracks)
{
  auto live = live_tracks_of (tracks);
  if (live.empty ())
    {
      z_debug ("duplicateTracks: nothing selected");
      return;
    }
  report_when_attached (
    "Duplicating the tracks",
    operation_dispatcher_.invoke (
      operations::track_duplicate_operation (), std::move (live)),
    false);
}

void
TrackCollectionController::report_when_attached (
  std::string_view                   what,
  const operations::OperationReport &report,
  bool                               report_content_modified)
{
  if (!report.job.has_value ())
    {
      report_tracks_attached (what, report, report_content_modified);
      return;
    }
  operations::call_when_job_ends (
    operation_dispatcher_.environment ().jobs (), report.job->id, *this,
    [this, what,
     report_content_modified] (const operations::OperationReport &ended) {
      report_tracks_attached (what, ended, report_content_modified);
    });
}

void
TrackCollectionController::report_tracks_attached (
  std::string_view                   what,
  const operations::OperationReport &report,
  bool                               report_content_modified)
{
  if (!report.applied ())
    {
      reporter_.report (what, report);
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
  reporter_.report_modified_paste (
    parts.join (QStringLiteral (" · "))
    + (result_bool (report, "cross_project") ? tr (" (content from another project could not be resolved here)") : tr (" (content deleted after the copy could not be restored)")));
}

} // namespace zrythm::frontends::gui
