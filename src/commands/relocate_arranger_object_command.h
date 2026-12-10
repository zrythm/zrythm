// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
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
class RelocateArrangerObjectCommand : public Command
{
public:
  /**
   * @param clip_ref reference to the object being moved.
   * @param source_owner handle to the owner currently holding the object;
   * must resolve to an ArrangerObjectOwner<ObjectT> that contains the
   * object.
   * @param target_owner handle to the owner receiving the object; must
   * resolve to an ArrangerObjectOwner<ObjectT>.
   * @throw std::invalid_argument if either handle fails to resolve or the
   * source owner does not contain the object.
   */
  RelocateArrangerObjectCommand (
    structure::arrangement::ArrangerObjectUuidReference clip_ref,
    ArrangerObjectOwnerRef                              source_owner,
    ArrangerObjectOwnerRef                              target_owner)
      : Command (QObject::tr ("Relocate Object"), EngineRequirement::None),
        obj_ref_ (std::move (clip_ref)), target_owner_ (std::move (target_owner)),
        source_owner_ (std::move (source_owner)),
        target_detached_lanes_ (
          target_owner_.typed_ref<structure::tracks::TrackLane> ()),
        source_detached_lanes_ (
          source_owner_.typed_ref<structure::tracks::TrackLane> ())
  {
    const auto &source = source_owner_.resolve_or_throw<ObjectT> ();
    (void) target_owner_.resolve_or_throw<ObjectT> ();
    if (
      !std::ranges::contains (
        source.get_children_vector (), obj_ref_.id (),
        &structure::arrangement::ArrangerObjectUuidReference::id))
      {
        throw std::invalid_argument ("Source owner does not include the object");
      }
  }

  /**
   * Convenience overload for owners that are not registry objects: both
   * owners are held as raw pointers and must outlive this command.
   */
  RelocateArrangerObjectCommand (
    structure::arrangement::ArrangerObjectUuidReference   clip_ref,
    structure::arrangement::ArrangerObjectOwner<ObjectT> &source_owner,
    structure::arrangement::ArrangerObjectOwner<ObjectT> &target_owner)
      : RelocateArrangerObjectCommand (
          std::move (clip_ref),
          ArrangerObjectOwnerRef::from_owner_pointers (
            structure::arrangement::ArrangerObjectOwnerPtrVariant{ &source_owner }),
          ArrangerObjectOwnerRef::from_owner_pointers (
            structure::arrangement::ArrangerObjectOwnerPtrVariant{ &target_owner }))
  {
  }

  // The constructor validated these resolutions, and each handle keeps
  // its owner alive for the command's lifetime (through its registry
  // keep-alive for registered owners, or the caller's ownership for
  // owners held as raw pointers), so they cannot return null
  void undo () override
  {
    // The lanes of redo's trim of the source list come back first,
    // then the source lane when it is detached, and the object is
    // added to it
    auto * target = target_owner_.resolve<ObjectT> ();
    auto   clip_ref = target->remove_object (obj_ref_.id ());
    source_detached_lanes_.reattach ();
    source_owner_.resolve_or_throw<ObjectT> ().add_object (clip_ref);
    // Leaves a single trailing empty lane in the list the object left
    target_detached_lanes_.trim (target);
  }
  void redo () override
  {
    // The lanes of undo's trim of the target list come back first,
    // then the target lane when it is detached, and the object is
    // added to it
    auto * source = source_owner_.resolve<ObjectT> ();
    auto   clip_ref = source->remove_object (obj_ref_.id ());
    target_detached_lanes_.reattach ();
    target_owner_.resolve_or_throw<ObjectT> ().add_object (clip_ref);
    // Leaves a single trailing empty lane in the list the object left
    source_detached_lanes_.trim (source);
  }

private:
  structure::arrangement::ArrangerObjectUuidReference obj_ref_;
  ArrangerObjectOwnerRef                              target_owner_;
  ArrangerObjectOwnerRef                              source_owner_;

  /** The lanes detached from the target lane's list, for redo () to
   * put back. */
  structure::tracks::DetachedLanes target_detached_lanes_;

  /** The lanes detached from the source lane's list, for undo () to
   * put back. */
  structure::tracks::DetachedLanes source_detached_lanes_;
};

} // namespace zrythm::commands
