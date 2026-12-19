// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "dsp/chord_descriptor.h"
#include "dsp/chord_preset.h"
#include "dsp/musical_scale.h"

#include <QObject>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::operations
{
class OperationDispatcher;
}

namespace zrythm::frontends::gui
{

class OperationReporter;

class ChordPadBankController : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("One instance per project")

public:
  /**
   * @brief Constructs a controller of the chord pads of the project.
   *
   * @p reporter receives the reports of the calls that did not apply.
   */
  explicit ChordPadBankController (
    operations::OperationDispatcher &operation_dispatcher,
    OperationReporter               &reporter,
    QObject *                        parent = nullptr);

  Q_INVOKABLE void editPad (
    int                      index,
    zrythm::dsp::MusicalNote rootNote,
    zrythm::dsp::ChordType   type,
    zrythm::dsp::ChordAccent accent,
    int                      inversion,
    bool                     hasBass,
    zrythm::dsp::MusicalNote bassNote);
  Q_INVOKABLE void addPad (
    zrythm::dsp::MusicalNote rootNote,
    zrythm::dsp::ChordType   type,
    zrythm::dsp::ChordAccent accent = zrythm::dsp::ChordAccent::None,
    int                      inversion = 0,
    bool                     hasBass = false,
    zrythm::dsp::MusicalNote bassNote = zrythm::dsp::MusicalNote::C);
  Q_INVOKABLE void removePad (int index);
  Q_INVOKABLE void movePad (int from, int to);
  Q_INVOKABLE void transposePads (bool up);
  Q_INVOKABLE void applyPresetFromScale (
    zrythm::dsp::MusicalScale::ScaleType scale,
    zrythm::dsp::MusicalNote             rootNote);
  Q_INVOKABLE void applyPreset (ChordPreset * preset);

private:
  operations::OperationDispatcher &operation_dispatcher_;
  OperationReporter               &reporter_;
};

} // namespace zrythm::frontends::gui
