// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <stdexcept>
#include <utility>

#include "commands/arranger_object_owner_ref.h"
#include "commands/command.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/tracks/detached_lanes.h"
#include "structure/tracks/track_lane.h"

namespace zrythm::commands
{

template <structure::arrangement::FinalArrangerObjectSubclass ObjectT>
class RemoveArrangerObjectCommand : public Command
{
public:
  /**
   * @brief Tempo/time-signature objects change the tempo map, so the
   * engine must pause processing while the command runs — the tempo map's
   * RT-side data must not change while the audio thread is processing.
   */
  static constexpr EngineRequirement kEngineRequirement =
    structure::arrangement::affects_tempo_map<ObjectT>
      ? EngineRequirement::PauseProcessing
      : EngineRequirement::None;

  /**
   * @param object_owner handle to the owner; must resolve to an
   * ArrangerObjectOwner<ObjectT>.
   * @param object_ref reference to the object being removed.
   * @throw std::invalid_argument if the owner handle does not resolve to an
   * ArrangerObjectOwner<ObjectT>.
   */
  RemoveArrangerObjectCommand (
    ArrangerObjectOwnerRef                              object_owner,
    structure::arrangement::ArrangerObjectUuidReference object_ref)
      : Command (QObject::tr ("Remove Object"), kEngineRequirement),
        object_owner_ (std::move (object_owner)),
        object_ref_ (std::move (object_ref)),
        detached_lanes_ (object_owner_.typed_ref<structure::tracks::TrackLane> ())
  {
    object_owner_.resolve_or_throw<ObjectT> ();
  }

  /**
   * Convenience overload for owners that are not registry objects: the
   * owner is held as raw pointers and must outlive this command.
   */
  RemoveArrangerObjectCommand (
    structure::arrangement::ArrangerObjectOwner<ObjectT> &object_owner,
    structure::arrangement::ArrangerObjectUuidReference   object_ref)
      : RemoveArrangerObjectCommand (
          ArrangerObjectOwnerRef::from_owner_pointers (
            structure::arrangement::ArrangerObjectOwnerPtrVariant{ &object_owner }),
          std::move (object_ref))
  {
  }

  // The constructor validated this resolution, and the handle keeps the
  // owner alive for the command's lifetime (through its registry
  // keep-alive for registered owners, or the caller's ownership for
  // owners held as raw pointers), so these resolves cannot return null
  void undo () override
  {
    // The lanes of the trim of redo () come back first, so the list
    // ends with an empty lane when the object is added. The owner lane
    // comes back too when an earlier command of the same macro
    // detached it before this command's first redo
    detached_lanes_.reattach ();
    object_owner_.resolve_or_throw<ObjectT> ().add_object (object_ref_);
  }
  void redo () override
  {
    auto * owner = object_owner_.resolve<ObjectT> ();
    owner->remove_object (object_ref_.id ());
    // Leaves a single trailing empty lane in the list the object left
    detached_lanes_.trim (owner);
  }

private:
  ArrangerObjectOwnerRef                              object_owner_;
  structure::arrangement::ArrangerObjectUuidReference object_ref_;

  /** The lanes detached from the owner's lane list, for undo () to
   * put back. */
  structure::tracks::DetachedLanes detached_lanes_;
};

} // namespace zrythm::commands
