// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cassert>
#include <optional>
#include <ranges>
#include <vector>

#include "structure/arrangement/arranger_object_owner.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_lane.h"
#include "structure/tracks/track_lane_list.h"
#include "utils/typed_uuid_reference.h"
#include "utils/views.h"

namespace zrythm::structure::tracks
{

/**
 * @brief The lanes that trims removed from the lane list of an owner
 * lane, kept so that they can be put back.
 *
 * trim () trims the trailing empty lanes of the owner's lane list and
 * remembers the lanes it removed, in the order of their positions.
 * reattach () puts the lanes of the last trim () back at their
 * positions and forgets them, then puts the owner lane back when it is
 * detached.
 */
class DetachedLanes
{
public:
  /**
   * @brief Takes the lane of an owner of the object.
   *
   * @param lane_ref The owner's lane; no value when the owner is not a
   * lane.
   */
  explicit DetachedLanes (const std::optional<TrackLaneUuidReference> &lane_ref);

  /**
   * @brief Trims the trailing empty lanes of the lane list that owns
   * @p owner and remembers the lanes the trim removed.
   *
   * No effect when @p owner is not a track lane, is detached from its
   * list, or its list has no track.
   *
   * A trim () must be followed by reattach () before the next trim ().
   */
  template <arrangement::FinalArrangerObjectSubclass ChildT>
  void trim (arrangement::ArrangerObjectOwner<ChildT> * owner)
  {
    assert (trimmed_lanes_.empty ());
    const auto * lane = dynamic_cast<TrackLane *> (owner);
    if (lane == nullptr)
      return;
    auto * list = lane->owner_list ();
    if (list == nullptr)
      return;
    auto * track = list->track ();
    if (track == nullptr)
      return;
    auto removed_lanes = list->trim_trailing_empty_lanes ();
    if (removed_lanes.empty ())
      return;
    // The removed lanes were the last lanes of the list
    const auto         first_index = list->size ();
    TrackUuidReference track_ref{
      track->get_uuid (), removed_lanes.front ().get_registry ()
    };
    trimmed_lanes_ =
      removed_lanes | utils::views::enumerate
      | std::views::transform ([&] (const auto &enumerated) {
          const auto &[offset, removed_lane] = enumerated;
          return LaneRecord{
            .track = track_ref, .lane = removed_lane, .index = first_index + offset
          };
        })
      | std::ranges::to<std::vector> ();
  }

  /**
   * @brief Puts the lanes of the last trim () back into their track's
   * lane list and forgets them, then puts the owner lane back when it
   * is detached.
   *
   * A lane that is attached to a list stays where it is. A failed
   * reinsertion is logged, and the lane stays detached.
   */
  void reattach ();

private:
  /** A lane and the position it belongs at in its track's lane list. */
  struct LaneRecord
  {
    TrackUuidReference     track; ///< Track whose lane list owns the lane
    TrackLaneUuidReference lane;  ///< The lane
    size_t                 index; ///< The lane's position in the track's list
  };

  /**
   * @brief The record of @p lane_ref's lane.
   *
   * @return No value when the lane is not attached to a track's lane
   * list.
   */
  static std::optional<LaneRecord>
  record_of (const TrackLaneUuidReference &lane_ref);

  /**
   * @brief Reinserts the lane of @p record into its track's lane list
   * when the lane is detached.
   *
   * A failure of the reinsertion is logged and skipped.
   */
  static void reattach_lane (const LaneRecord &record);

  /** The owner lane and its position in its list. */
  std::optional<LaneRecord> owner_lane_;
  /** The lanes trim () removed and reattach () has not put back yet,
   * in the order of their positions. */
  std::vector<LaneRecord> trimmed_lanes_;
};

} // namespace zrythm::structure::tracks
