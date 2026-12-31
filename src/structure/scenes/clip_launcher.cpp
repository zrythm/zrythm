// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "structure/scenes/clip_launcher.h"
#include "structure/tracks/track_fwd.h"
#include "utils/serialization.h"

#include <nlohmann/json.hpp>

namespace zrythm::structure::scenes
{
ClipLauncher::ClipLauncher (
  utils::IObjectRegistry        &registry,
  const tracks::TrackCollection &track_collection,
  QObject *                      parent)
    : QObject (parent),
      scene_list_ (
        utils::make_qobject_unique<SceneList> (registry, track_collection, this)),
      registry_ (registry), track_collection_ (track_collection)
{
}

Scene *
ClipLauncher::addScene ()
{
  scene_list_->insert_scene (
    utils::make_qobject_unique<Scene> (registry_, track_collection_),
    scene_list_->rowCount ());
  return scene_list_->scenes ().back ().get ();
}

void
ClipLauncher::setLaunchQuantization (tracks::ClipQuantizeOption quantize)
{
  if (quantize == launch_quantization_)
    return;

  launch_quantization_ = quantize;
  Q_EMIT launchQuantizationChanged (quantize);
}

// ============================================================================
// Serialization
// ============================================================================

void
to_json (nlohmann::json &j, const ClipLauncher &launcher)
{
  j[ClipLauncher::kScenesKey] = *launcher.scene_list_;
  j[ClipLauncher::kLaunchQuantizationKey] = launcher.launch_quantization_;
}

void
from_json (const nlohmann::json &j, ClipLauncher &launcher)
{
  if (j.contains (ClipLauncher::kScenesKey))
    {
      j.at (ClipLauncher::kScenesKey).get_to (*launcher.scene_list_);
    }
  if (j.contains (ClipLauncher::kLaunchQuantizationKey))
    {
      j.at (ClipLauncher::kLaunchQuantizationKey)
        .get_to (launcher.launch_quantization_);
    }
}

}
