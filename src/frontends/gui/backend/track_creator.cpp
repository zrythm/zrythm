// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "frontends/gui/backend/operation_reporter.h"
#include "frontends/gui/backend/track_creator.h"
#include "utils/logger.h"

#include "operations/operation_dispatcher.h"
#include "operations/track_operations.h"

namespace zrythm::frontends::gui
{

TrackCreator::TrackCreator (
  operations::OperationDispatcher &operation_dispatcher,
  OperationReporter               &reporter,
  QObject *                        parent)
    : QObject (parent), operation_dispatcher_ (operation_dispatcher),
      reporter_ (reporter)
{
}

structure::tracks::Track *
TrackCreator::addEmptyTrackFromType (
  structure::tracks::Track::Type trackType) const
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
} // namespace zrythm::frontends::gui
