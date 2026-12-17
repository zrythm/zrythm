// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "actions/chord_pad_bank_operator.h"
#include "dsp/chord_descriptor.h"
#include "dsp/chord_preset.h"
#include "dsp/musical_scale.h"
#include "utils/logger.h"

#include "operations/chord_pad_operations.h"
#include "operations/operation_dispatcher.h"

namespace zrythm::actions
{

namespace
{

void
log_refusal (std::string_view action, const operations::OperationReport &report)
{
  if (!report.applied ())
    {
      z_warning ("refused to {}: {}", action, report.message);
    }
}

} // namespace

ChordPadBankOperator::ChordPadBankOperator (
  operations::OperationDispatcher &operation_dispatcher,
  QObject *                        parent)
    : QObject (parent), operation_dispatcher_ (operation_dispatcher)
{
}

void
ChordPadBankOperator::editPad (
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
  log_refusal ("edit a chord pad", report);
}

void
ChordPadBankOperator::addPad (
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
  log_refusal ("add a chord pad", report);
}

void
ChordPadBankOperator::removePad (int index)
{
  const auto report = operation_dispatcher_.invoke (
    operations::chord_pad_remove_operation (), index);
  log_refusal ("remove a chord pad", report);
}

void
ChordPadBankOperator::movePad (int from, int to)
{
  const auto report = operation_dispatcher_.invoke (
    operations::chord_pad_move_operation (), from, to);
  log_refusal ("move a chord pad", report);
}

void
ChordPadBankOperator::transposePads (bool up)
{
  const auto report = operation_dispatcher_.invoke (
    operations::chord_pad_transpose_operation (), up ? 1 : -1);
  log_refusal ("transpose the chord pads", report);
}

void
ChordPadBankOperator::applyPresetFromScale (
  dsp::MusicalScale::ScaleType scale,
  dsp::MusicalNote             rootNote)
{
  const auto report = operation_dispatcher_.invoke (
    operations::chord_pad_apply_scale_operation (), scale, rootNote);
  log_refusal ("apply the scale preset", report);
}

void
ChordPadBankOperator::applyPreset (ChordPreset * preset)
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
  log_refusal ("apply the chord preset", report);
}

} // namespace zrythm::actions
