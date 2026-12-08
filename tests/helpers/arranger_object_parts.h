// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <memory>

#include "dsp/curve.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "structure/arrangement/arranger_object_factory.h"
#include "structure/arrangement/tempo_object_manager.h"
#include "structure/scenes/clip_launcher.h"
#include "structure/scenes/scene.h"
#include "structure/tracks/track_collection.h"
#include "utils/iobject_registry.h"
#include "utils/qt.h"
#include "utils/registry_utils.h"
#include "utils/units.h"

namespace zrythm::test_helpers
{

/**
 * @brief The parts of a project that operations on arranger objects
 * need: the tempo object manager, the object factory and the clip
 * launcher.
 */
class ArrangerObjectParts
{
public:
  /**
   * Constructs the parts. All of them register their objects in @p
   * registry, which must outlive them. A fixture holds this object
   * after its registry and after @p track_collection.
   *
   * @param tempo_map The tempo map the objects convert ticks with.
   * @param registry The registry the parts register their objects in.
   * @param track_collection The tracks the scenes of the clip launcher
   * hold a clip slot for.
   */
  ArrangerObjectParts (
    const dsp::TempoMapWrapper               &tempo_map,
    utils::IObjectRegistry                   &registry,
    const structure::tracks::TrackCollection &track_collection)
      : tempo_object_manager_ (
          utils::create_object<
            structure::arrangement::TempoObjectManager> (registry, registry)),
        arranger_object_factory_ (
          std::make_unique<structure::arrangement::ArrangerObjectFactory> (
            structure::arrangement::ArrangerObjectFactory::Dependencies{
              .tempo_map_ = tempo_map,
              .registry_ = registry,
              .last_timeline_obj_len_provider_ = [] { return 100.0; },
              .last_editor_obj_len_provider_ = [] { return 50.0; },
              .automation_curve_algorithm_provider_ =
                [] { return dsp::CurveOptions::Algorithm::Exponent; } },
            [] { return units::sample_rate (44100); },
            [] { return units::bpm (120.0); })),
        clip_launcher_ (
          utils::make_qobject_unique<
            structure::scenes::ClipLauncher> (registry, track_collection))
  {
  }

  /** The owner of the tempo and time signature events. */
  structure::arrangement::TempoObjectManager &tempo_object_manager () const
  {
    return *tempo_object_manager_.get ();
  }

  /** The factory that builds the arranger objects. */
  structure::arrangement::ArrangerObjectFactory &
  arranger_object_factory () const
  {
    return *arranger_object_factory_;
  }

  /** The scenes of the clip launcher; each holds one clip slot per track. */
  structure::scenes::SceneList &scenes () const
  {
    return *clip_launcher_->scenes ();
  }

  /** The clip launcher of the project. */
  structure::scenes::ClipLauncher &clip_launcher () const
  {
    return *clip_launcher_;
  }

private:
  structure::arrangement::TempoObjectManagerUuidReference tempo_object_manager_;
  std::unique_ptr<structure::arrangement::ArrangerObjectFactory>
    arranger_object_factory_;
  utils::QObjectUniquePtr<structure::scenes::ClipLauncher> clip_launcher_;
};

} // namespace zrythm::test_helpers
