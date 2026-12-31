// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "structure/scenes/scene.h"
#include "structure/tracks/track_fwd.h"

#include <QtQmlIntegration/qqmlintegration.h>

#include <nlohmann/json_fwd.hpp>

namespace zrythm::structure::scenes
{
class ClipLauncher : public QObject
{
  Q_OBJECT
  Q_PROPERTY (zrythm::structure::scenes::SceneList * scenes READ scenes CONSTANT)
  Q_PROPERTY (
    zrythm::structure::tracks::ClipQuantizeOption launchQuantization READ
      launchQuantization WRITE setLaunchQuantization NOTIFY
        launchQuantizationChanged)
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  ClipLauncher (
    utils::IObjectRegistry        &registry,
    const tracks::TrackCollection &track_collection,
    QObject *                      parent = nullptr);

  SceneList * scenes () const { return scene_list_.get (); }

  /**
   * @brief Returns the quantization that the project stores as the default
   * for launching clips and scenes.
   */
  [[nodiscard]] tracks::ClipQuantizeOption launchQuantization () const
  {
    return launch_quantization_;
  }

  void setLaunchQuantization (tracks::ClipQuantizeOption quantize);

  Q_SIGNAL void launchQuantizationChanged (tracks::ClipQuantizeOption quantize);

  // Scene management
  Q_INVOKABLE Scene * addScene ();

private:
  static constexpr auto kScenesKey = "scenes"sv;
  static constexpr auto kLaunchQuantizationKey = "launchQuantization"sv;
  friend void to_json (nlohmann::json &j, const ClipLauncher &launcher);
  friend void from_json (const nlohmann::json &j, ClipLauncher &launcher);

private:
  utils::QObjectUniquePtr<SceneList> scene_list_;
  tracks::ClipQuantizeOption         launch_quantization_{
    tracks::ClipQuantizeOption::NextBar
  };

  utils::IObjectRegistry        &registry_;
  const tracks::TrackCollection &track_collection_;
};

} // namespace zrythm::structure::scenes
