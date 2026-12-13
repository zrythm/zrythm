// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <memory>

#include "structure/arrangement/marker.h"
#include "structure/arrangement/midi_clip.h"

#include <QObject>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::frontends::gui::qml_tests
{

/**
 * @brief QML-creatable fixture that builds arranger objects backed by a local
 * registry and tempo map.
 */
class ArrangerObjectTestFixture : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  Q_DISABLE_COPY_MOVE (ArrangerObjectTestFixture)

public:
  explicit ArrangerObjectTestFixture (QObject * parent = nullptr);
  ~ArrangerObjectTestFixture () override;

  Q_INVOKABLE zrythm::structure::arrangement::MidiClip *
              createMidiClip (double start_ticks, double end_ticks);

  Q_INVOKABLE zrythm::structure::arrangement::Marker *
              createMarker (double start_ticks);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace zrythm::frontends::gui::qml_tests
