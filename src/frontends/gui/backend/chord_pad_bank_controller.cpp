// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <optional>
#include <utility>
#include <vector>

#include "dsp/chord_descriptor.h"
#include "dsp/chord_preset.h"
#include "dsp/musical_scale.h"
#include "frontends/gui/backend/chord_pad_bank_controller.h"
#include "frontends/gui/backend/operation_reporter.h"

#include "operations/chord_pad_operations.h"
#include "operations/operation_dispatcher.h"

namespace zrythm::frontends::gui
{

ChordPadBankController::ChordPadBankController (
  operations::OperationDispatcher &operation_dispatcher,
  OperationReporter               &reporter,
  QObject *                        parent)
    : QObject (parent), operation_dispatcher_ (operation_dispatcher),
      reporter_ (reporter)
{
}

void
ChordPadBankController::editPad (
  int              index,
  dsp::MusicalNote rootNote,
  dsp::ChordType   type,
  dsp::ChordAccent accent,
  int              inversion,
  bool             hasBass,
  dsp::MusicalNote bassNote)
{
  const auto bass = hasBass ? std::optional (bassNote) : std::nullopt;
  const auto report = operation_dispatcher_.invoke (
    operations::chord_pad_set_descriptor_operation (), index, rootNote, type,
    accent, bass, inversion);
  reporter_.log ("Editing a chord pad", report);
}

void
ChordPadBankController::addPad (
  dsp::MusicalNote rootNote,
  dsp::ChordType   type,
  dsp::ChordAccent accent,
  int              inversion,
  bool             hasBass,
  dsp::MusicalNote bassNote)
{
  const auto bass = hasBass ? std::optional (bassNote) : std::nullopt;
  const auto report = operation_dispatcher_.invoke (
    operations::chord_pad_add_operation (), rootNote, type,
    std::optional{ accent }, bass, std::optional{ inversion },
    std::optional<int>{});
  reporter_.log ("Adding a chord pad", report);
}

void
ChordPadBankController::removePad (int index)
{
  const auto report = operation_dispatcher_.invoke (
    operations::chord_pad_remove_operation (), index);
  reporter_.log ("Removing a chord pad", report);
}

void
ChordPadBankController::movePad (int from, int to)
{
  const auto report = operation_dispatcher_.invoke (
    operations::chord_pad_move_operation (), from, to);
  reporter_.log ("Moving a chord pad", report);
}

void
ChordPadBankController::transposePads (bool up)
{
  const auto report = operation_dispatcher_.invoke (
    operations::chord_pad_transpose_operation (), up ? 1 : -1);
  reporter_.log ("Transposing the chord pads", report);
}

void
ChordPadBankController::applyPresetFromScale (
  dsp::MusicalScale::ScaleType scale,
  dsp::MusicalNote             rootNote)
{
  const auto report = operation_dispatcher_.invoke (
    operations::chord_pad_apply_scale_operation (), scale, rootNote);
  reporter_.log ("Applying the scale preset", report);
}

void
ChordPadBankController::applyPreset (ChordPreset * preset)
{
  if (preset == nullptr)
    {
      return;
    }
  std::vector<operations::ChordPadSpec> pads;
  pads.reserve (preset->descriptors ().size ());
  for (const auto &descriptor : preset->descriptors ())
    {
      pads.push_back (
        operations::ChordPadSpec{
          .root_note = descriptor->rootNote (),
          .chord_type = descriptor->chordType (),
          .chord_accent = descriptor->chordAccent (),
          .bass_note =
            descriptor->hasBass ()
              ? std::optional (descriptor->bassNote ())
              : std::nullopt,
          .inversion = descriptor->inversion (),
        });
    }
  const auto report = operation_dispatcher_.invoke (
    operations::chord_pad_set_chords_operation (), std::move (pads));
  reporter_.log ("Applying the chord preset", report);
}

} // namespace zrythm::frontends::gui
