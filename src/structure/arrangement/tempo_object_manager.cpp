// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cmath>
#include <utility>

#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/tempo_object_manager.h"
#include "utils/units.h"

namespace zrythm::structure::arrangement
{
TempoObjectManager::TempoObjectManager (
  utils::IObjectRegistry &registry,
  QObject *               parent)
    : utils::UuidIdentifiableObject (parent),
      ArrangerObjectOwner<TempoObject> (registry, *this),
      ArrangerObjectOwner<TimeSignatureObject> (registry, *this)
{
}

void
TempoObjectManager::sync_to_tempo_map (dsp::TempoMapWrapper &wrapper)
{
  // The new map keeps the sample rate and the base values of the map
  const auto   &current = wrapper.get_tempo_map ();
  dsp::TempoMap map (current.get_sample_rate ());
  map.set_base_bpm (current.base_bpm ());
  map.set_base_time_signature (current.base_time_signature ().time_signature);
  for (
    const auto * obj :
    ArrangerObjectOwner<TimeSignatureObject>::get_sorted_children_view ())
    {
      map.add_time_signature_event (
        units::ticks (
          static_cast<int64_t> (std::round (obj->position ()->ticks ()))),
        dsp::TimeSignature{ obj->numerator (), obj->denominator () });
    }
  for (
    const auto * obj :
    ArrangerObjectOwner<TempoObject>::get_sorted_children_view ())
    {
      map.add_tempo_event (
        units::ticks (
          static_cast<int64_t> (std::round (obj->position ()->ticks ()))),
        units::bpm (obj->tempo ()),
        static_cast<dsp::TempoMap::CurveType> (obj->curve ()));
    }
  wrapper.replace_tempo_map (std::move (map));
}

void
init_from (
  TempoObjectManager       &obj,
  const TempoObjectManager &other,
  utils::ObjectCloneType    clone_type)
{
  init_from (
    static_cast<ArrangerObjectOwner<TempoObject> &> (obj),
    static_cast<const ArrangerObjectOwner<TempoObject> &> (other), clone_type);
  init_from (
    static_cast<ArrangerObjectOwner<TimeSignatureObject> &> (obj),
    static_cast<const ArrangerObjectOwner<TimeSignatureObject> &> (other),
    clone_type);
}

void
to_json (nlohmann::json &j, const TempoObjectManager &manager)
{
  to_json (j, static_cast<const ArrangerObjectOwner<TempoObject> &> (manager));
  to_json (
    j, static_cast<const ArrangerObjectOwner<TimeSignatureObject> &> (manager));
}

void
from_json (const nlohmann::json &j, TempoObjectManager &manager)
{
  from_json (j, static_cast<ArrangerObjectOwner<TempoObject> &> (manager));
  from_json (
    j, static_cast<ArrangerObjectOwner<TimeSignatureObject> &> (manager));
}

} // namespace zrythm::structure::arrangement
