// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <type_traits>
#include <variant>

#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/arrangement/tempo_object_manager.h"
#include "structure/tracks/arranger_object_owner_lookup.h"
#include "structure/tracks/automation_tracklist.h"
#include "structure/tracks/chord_track.h"
#include "structure/tracks/marker_track.h"
#include "structure/tracks/master_track.h"
#include "structure/tracks/singleton_tracks.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_lane.h"
#include "structure/tracks/track_lane_list.h"
#include "utils/traits.h"

namespace zrythm::structure::tracks
{

namespace
{

/**
 * Returns the owner of the object with @p id among the tracks, as the
 * owner base of @p ObjectT, with the track that holds it.
 */
template <arrangement::FinalArrangerObjectSubclass ObjectT>
ArrangerObjectTrackOwner
owner_in_tracks (
  const TrackCollection                   &tracks,
  const SingletonTracks                   &singleton_tracks,
  const arrangement::ArrangerObject::Uuid &id)
{
  using Owner = arrangement::ArrangerObjectOwner<ObjectT>;

  // The track itself, then its lanes, then its automation tracks
  const auto owner_holding = [&] (Track &track) -> Owner * {
    const auto holds = [&] (auto * candidate) -> Owner * {
      auto * owner = dynamic_cast<Owner *> (candidate);
      return owner != nullptr && owner->contains_object (id) ? owner : nullptr;
    };
    if (auto * owner = holds (&track))
      return owner;
    if (auto * lanes = track.lanes (); lanes != nullptr)
      {
        for (auto * lane : lanes->lanes_view ())
          {
            if (auto * owner = holds (lane))
              return owner;
          }
      }
    if (
      auto * automation_tracks = track.automationTracklist ();
      automation_tracks != nullptr)
      {
        for (auto * automation_track : automation_tracks->automation_tracks ())
          {
            if (auto * owner = holds (automation_track))
              return owner;
          }
      }
    return nullptr;
  };

  const std::array<Track *, 3> singleton_candidates{
    singleton_tracks.chordTrack (), singleton_tracks.markerTrack (),
    singleton_tracks.masterTrack ()
  };
  for (auto * track : singleton_candidates)
    {
      if (track == nullptr)
        continue;
      if (auto * owner = owner_holding (*track))
        return ArrangerObjectTrackOwner{ .track = track, .owner = owner };
    }
  for (const auto &track_ref : tracks.tracks ())
    {
      if (auto * owner = owner_holding (*track_ref.get ()))
        {
          return ArrangerObjectTrackOwner{
            .track = track_ref.get (), .owner = owner
          };
        }
    }
  return ArrangerObjectTrackOwner{
    .track = nullptr, .owner = static_cast<Owner *> (nullptr)
  };
}

} // namespace

ArrangerObjectTrackOwner
find_arranger_object_owner_in_tracks (
  const TrackCollection                       &tracks,
  const SingletonTracks                       &singleton_tracks,
  const arrangement::ArrangerObjectPtrVariant &object)
{
  return std::visit (
    [&] (auto * arranger_object) -> ArrangerObjectTrackOwner {
      using ObjectT = utils::base_type<decltype (arranger_object)>;
      using Owner = arrangement::ArrangerObjectOwner<ObjectT>;
      if constexpr (arrangement::TimelineObject<ObjectT>)
        {
          if (arranger_object != nullptr)
            {
              return owner_in_tracks<ObjectT> (
                tracks, singleton_tracks, arranger_object->get_uuid ());
            }
        }
      return ArrangerObjectTrackOwner{
        .track = nullptr, .owner = static_cast<Owner *> (nullptr)
      };
    },
    object);
}

arrangement::ArrangerObjectOwnerPtrVariant
find_arranger_object_owner (
  const TrackCollection                       &tracks,
  const SingletonTracks                       &singleton_tracks,
  arrangement::TempoObjectManager             &tempo_object_manager,
  const arrangement::ArrangerObjectPtrVariant &object)
{
  return std::visit (
    [&] (auto * arranger_object) -> arrangement::ArrangerObjectOwnerPtrVariant {
      using ObjectT = utils::base_type<decltype (arranger_object)>;
      using Owner = arrangement::ArrangerObjectOwner<ObjectT>;
      if (arranger_object == nullptr)
        return static_cast<Owner *> (nullptr);

      if constexpr (
        std::is_same_v<ObjectT, arrangement::TempoObject>
        || std::is_same_v<ObjectT, arrangement::TimeSignatureObject>)
        {
          auto * owner = dynamic_cast<Owner *> (&tempo_object_manager);
          if (
            owner != nullptr
            && owner->contains_object (arranger_object->get_uuid ()))
            return owner;
          return static_cast<Owner *> (nullptr);
        }
      else if constexpr (arrangement::EditorObject<ObjectT>)
        {
          auto * parent =
            dynamic_cast<Owner *> (arranger_object->parentObject ());
          if (
            parent != nullptr
            && parent->contains_object (arranger_object->get_uuid ()))
            return parent;
          return static_cast<Owner *> (nullptr);
        }
      else
        {
          return owner_in_tracks<ObjectT> (
                   tracks, singleton_tracks, arranger_object->get_uuid ())
            .owner;
        }
    },
    object);
}

} // namespace zrythm::structure::tracks
