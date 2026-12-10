// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <exception>

#include "structure/tracks/detached_lanes.h"
#include "utils/logger.h"

namespace zrythm::structure::tracks
{

DetachedLanes::DetachedLanes (
  const std::optional<TrackLaneUuidReference> &lane_ref)
    : owner_lane_ (lane_ref.has_value () ? record_of (*lane_ref) : std::nullopt)
{
}

void
DetachedLanes::reattach ()
{
  for (const auto &record : trimmed_lanes_)
    {
      reattach_lane (record);
    }
  trimmed_lanes_.clear ();
  if (owner_lane_.has_value ())
    {
      reattach_lane (*owner_lane_);
    }
}

std::optional<DetachedLanes::LaneRecord>
DetachedLanes::record_of (const TrackLaneUuidReference &lane_ref)
{
  const auto * lane = lane_ref.get ();
  const auto * list = lane != nullptr ? lane->owner_list () : nullptr;
  auto *       track = list != nullptr ? list->track () : nullptr;
  if (track == nullptr)
    {
      return std::nullopt;
    }
  const auto lane_index = list->indexOfLane (lane);
  if (!lane_index.has_value ())
    {
      return std::nullopt;
    }
  return LaneRecord{
    .track = TrackUuidReference{ track->get_uuid (), lane_ref.get_registry () },
    .lane = lane_ref,
    .index = *lane_index
  };
}

void
DetachedLanes::reattach_lane (const LaneRecord &record)
{
  auto * track = record.track.get ();
  auto * lane = record.lane.get ();
  auto * lanes = track != nullptr ? track->lanes () : nullptr;
  if (lane == nullptr || lanes == nullptr)
    {
      return;
    }
  if (const auto * attached_list = lane->owner_list (); attached_list != nullptr)
    {
      if (attached_list != lanes)
        {
          z_warning (
            "Lane is attached to another lane list: not reattaching it to its track's list");
        }
      return;
    }
  try
    {
      lanes->reinsert_lane (record.index, record.lane);
    }
  catch (const std::exception &e)
    {
      z_error ("Failed to reattach lane: {}", e.what ());
    }
}

} // namespace zrythm::structure::tracks
