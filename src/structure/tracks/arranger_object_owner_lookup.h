// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "structure/arrangement/arranger_object_fwd.h"
#include "structure/arrangement/arranger_object_owner_variant.h"
#include "structure/tracks/track_fwd.h"

namespace zrythm::structure::arrangement
{
class TempoObjectManager;
}

namespace zrythm::structure::tracks
{

class TrackCollection;
class SingletonTracks;

/**
 * The owner of an arranger object that a track holds, and the track
 * that holds the owner.
 *
 * The owner is the track itself, one of its lanes or one of its
 * automation tracks.
 */
struct ArrangerObjectTrackOwner
{
  /** The track that holds the owner; null when no track holds it. */
  Track * track{};
  /** The owner; a null pointer when no track holds it. */
  arrangement::ArrangerObjectOwnerPtrVariant owner;
};

/**
 * Returns the owner of @p object that one of the tracks holds, with
 * the track that holds it.
 *
 * The tracks are those of @p singleton_tracks and then those of @p
 * tracks, in order. A MIDI clip or an audio clip is owned by the lane
 * that holds it, an automation clip by the automation track that holds
 * it, and a chord clip, a scale object or a marker by the track that
 * holds it.
 *
 * @return A null track and a null owner when no track holds the owner
 * of @p object: for a clip held by a clip slot, for an object inside a
 * clip and for a tempo event.
 */
[[nodiscard]] ArrangerObjectTrackOwner
find_arranger_object_owner_in_tracks (
  const TrackCollection                       &tracks,
  const SingletonTracks                       &singleton_tracks,
  const arrangement::ArrangerObjectPtrVariant &object);

/**
 * Returns the owner of @p object among the tracks, the tempo object
 * manager and the parent clips.
 *
 * A clip, a scale object or a marker is owned as
 * find_arranger_object_owner_in_tracks() describes. A tempo event or a
 * time signature event is owned by @p tempo_object_manager. An object
 * inside a clip (a MIDI note, a MIDI control event, a chord object, an
 * automation point, an audio source object) is owned by its parent
 * clip.
 *
 * The owner holds @p object. The answer is a null pointer when no
 * candidate holds it, for example for an object that is attached to
 * nothing.
 *
 * @return The owner as a pointer to the owner base of the type of @p
 * object; a null pointer when @p object has no owner.
 */
[[nodiscard]] arrangement::ArrangerObjectOwnerPtrVariant
find_arranger_object_owner (
  const TrackCollection                       &tracks,
  const SingletonTracks                       &singleton_tracks,
  arrangement::TempoObjectManager             &tempo_object_manager,
  const arrangement::ArrangerObjectPtrVariant &object);

} // namespace zrythm::structure::tracks
