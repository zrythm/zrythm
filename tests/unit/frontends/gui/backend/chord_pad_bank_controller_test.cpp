// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/chord_preset.h"
#include "frontends/gui/backend/chord_pad_bank_controller.h"
#include "undo/undo_stack.h"
#include "utils/qt.h"

#include "helpers/chord_pad_fixture.h"

#include "unit/frontends/gui/backend/operation_reporter_test.h"
#include <gtest/gtest.h>

namespace zrythm::frontends::gui
{

class ChordPadBankControllerTest : public test_helpers::ChordPadFixture
{
protected:
  void SetUp () override
  {
    ChordPadFixture::SetUp ();
    reporter_harness_ =
      std::make_unique<OperationReporterHarness> (*undo_stack_);
    controller_ = std::make_unique<ChordPadBankController> (
      operations_->dispatcher (), *reporter_harness_->reporter ());
  }

  void TearDown () override
  {
    controller_.reset ();
    reporter_harness_.reset ();
    ChordPadFixture::TearDown ();
  }

  static void expect_descriptor_equals (
    const dsp::ChordDescriptor &desc,
    dsp::MusicalNote            root,
    dsp::ChordType              type,
    dsp::ChordAccent            accent = dsp::ChordAccent::None,
    int                         inversion = 0,
    bool                        has_bass = false)
  {
    EXPECT_EQ (desc.rootNote (), root);
    EXPECT_EQ (desc.chordType (), type);
    EXPECT_EQ (desc.chordAccent (), accent);
    EXPECT_EQ (desc.inversion (), inversion);
    EXPECT_EQ (desc.hasBass (), has_bass);
  }

  std::unique_ptr<OperationReporterHarness> reporter_harness_;
  std::unique_ptr<ChordPadBankController>   controller_;
};

// --- editPad ---

TEST_F (ChordPadBankControllerTest, EditPadChangesDescriptor)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  ASSERT_EQ (bank_->rowCount (), 1);

  controller_->editPad (
    0, dsp::MusicalNote::A, dsp::ChordType::Minor, dsp::ChordAccent::Seventh, 1,
    true, dsp::MusicalNote::D);

  ASSERT_EQ (bank_->rowCount (), 1);
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::A, dsp::ChordType::Minor,
    dsp::ChordAccent::Seventh, 1, true);
  EXPECT_EQ (bank_->chordAt (0)->bassNote (), dsp::MusicalNote::D);
}

TEST_F (ChordPadBankControllerTest, EditPadIsUndoable)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  controller_->editPad (
    0, dsp::MusicalNote::D, dsp::ChordType::Minor, dsp::ChordAccent::None, 0,
    false, dsp::MusicalNote::C);

  ASSERT_TRUE (undo_stack_->canUndo ());
  undo_stack_->undo ();
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
}

TEST_F (ChordPadBankControllerTest, EditAndRemoveWithAStalePositionKeepTheBank)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  bank_->addChord (dsp::MusicalNote::D, dsp::ChordType::Minor);

  // a position past the last pad names no pad
  controller_->removePad (2);
  controller_->editPad (
    2, dsp::MusicalNote::A, dsp::ChordType::Minor, dsp::ChordAccent::None, 0,
    false, dsp::MusicalNote::C);

  ASSERT_EQ (bank_->rowCount (), 2);
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
  expect_descriptor_equals (
    *bank_->chordAt (1), dsp::MusicalNote::D, dsp::ChordType::Minor);
  EXPECT_FALSE (undo_stack_->canUndo ());
}

// --- addPad ---

TEST_F (ChordPadBankControllerTest, AddPadAppendsDescriptor)
{
  controller_->addPad (
    dsp::MusicalNote::E, dsp::ChordType::Minor, dsp::ChordAccent::Ninth, -1,
    true, dsp::MusicalNote::G);

  ASSERT_EQ (bank_->rowCount (), 1);
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::E, dsp::ChordType::Minor,
    dsp::ChordAccent::Ninth, -1, true);
  EXPECT_EQ (bank_->chordAt (0)->bassNote (), dsp::MusicalNote::G);
}

TEST_F (ChordPadBankControllerTest, AddPadDefaultsHaveNoAccentNoBass)
{
  controller_->addPad (dsp::MusicalNote::C, dsp::ChordType::Major);

  ASSERT_EQ (bank_->rowCount (), 1);
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
}

TEST_F (ChordPadBankControllerTest, AddPadIsUndoable)
{
  controller_->addPad (dsp::MusicalNote::C, dsp::ChordType::Major);
  ASSERT_EQ (bank_->rowCount (), 1);

  undo_stack_->undo ();
  EXPECT_EQ (bank_->rowCount (), 0);
}

// --- removePad ---

TEST_F (ChordPadBankControllerTest, RemovePadDeletesAtindex)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  bank_->addChord (dsp::MusicalNote::D, dsp::ChordType::Minor);
  ASSERT_EQ (bank_->rowCount (), 2);

  controller_->removePad (0);

  ASSERT_EQ (bank_->rowCount (), 1);
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::D, dsp::ChordType::Minor);
}

TEST_F (ChordPadBankControllerTest, RemovePadIsUndoable)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  controller_->removePad (0);
  EXPECT_EQ (bank_->rowCount (), 0);

  undo_stack_->undo ();
  ASSERT_EQ (bank_->rowCount (), 1);
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
}

// --- movePad ---

TEST_F (ChordPadBankControllerTest, MovePadReorders)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  bank_->addChord (dsp::MusicalNote::D, dsp::ChordType::Minor);
  bank_->addChord (dsp::MusicalNote::E, dsp::ChordType::Diminished);

  controller_->movePad (0, 2);

  ASSERT_EQ (bank_->rowCount (), 3);
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::D, dsp::ChordType::Minor);
  expect_descriptor_equals (
    *bank_->chordAt (1), dsp::MusicalNote::E, dsp::ChordType::Diminished);
  expect_descriptor_equals (
    *bank_->chordAt (2), dsp::MusicalNote::C, dsp::ChordType::Major);
}

TEST_F (ChordPadBankControllerTest, MovePadIsUndoable)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  bank_->addChord (dsp::MusicalNote::D, dsp::ChordType::Minor);

  controller_->movePad (0, 1);
  undo_stack_->undo ();

  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
  expect_descriptor_equals (
    *bank_->chordAt (1), dsp::MusicalNote::D, dsp::ChordType::Minor);
}

// --- transposePads ---

TEST_F (ChordPadBankControllerTest, TransposeUpShiftsRootNotes)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  bank_->addChord (dsp::MusicalNote::E, dsp::ChordType::Minor);

  controller_->transposePads (true);

  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::CSharp, dsp::ChordType::Major);
  expect_descriptor_equals (
    *bank_->chordAt (1), dsp::MusicalNote::F, dsp::ChordType::Minor);
}

TEST_F (ChordPadBankControllerTest, TransposeUpWrapsAround)
{
  bank_->addChord (dsp::MusicalNote::B, dsp::ChordType::Major);

  controller_->transposePads (true);

  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
}

TEST_F (ChordPadBankControllerTest, TransposeDownShiftsRootNotes)
{
  bank_->addChord (dsp::MusicalNote::D, dsp::ChordType::Major);

  controller_->transposePads (false);

  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::CSharp, dsp::ChordType::Major);
}

TEST_F (ChordPadBankControllerTest, TransposeDownWrapsAround)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);

  // Down from C wraps to B (11 semitones down mod 12).
  controller_->transposePads (false);

  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::B, dsp::ChordType::Major);
}

TEST_F (ChordPadBankControllerTest, TransposeShiftsBassNote)
{
  bank_->addChord (
    dsp::MusicalNote::C, dsp::ChordType::Major, dsp::ChordAccent::None, 0,
    dsp::MusicalNote::G);

  controller_->transposePads (true);

  ASSERT_TRUE (bank_->chordAt (0)->hasBass ());
  EXPECT_EQ (bank_->chordAt (0)->bassNote (), dsp::MusicalNote::GSharp);
}

TEST_F (ChordPadBankControllerTest, TransposeEmptyBankIsNoOp)
{
  controller_->transposePads (true);

  EXPECT_EQ (bank_->rowCount (), 0);
  EXPECT_FALSE (undo_stack_->canUndo ());
}

TEST_F (ChordPadBankControllerTest, TransposeIsUndoable)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  controller_->transposePads (true);
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::CSharp, dsp::ChordType::Major);

  undo_stack_->undo ();
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
}

// --- applyPresetFromScale ---

TEST_F (ChordPadBankControllerTest, ApplyPresetFromScalePopulatesDiatonicTriads)
{
  // C Major scale: notes C D E F G A B (7 notes).
  controller_->applyPresetFromScale (
    dsp::MusicalScale::ScaleType::Major, dsp::MusicalNote::C);

  ASSERT_EQ (bank_->rowCount (), 7);

  // Diatonic triads for a major scale:
  // I=Major, ii=Minor, iii=Minor, IV=Major, V=Major, vi=Minor, vii°=Diminished
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
  expect_descriptor_equals (
    *bank_->chordAt (1), dsp::MusicalNote::D, dsp::ChordType::Minor);
  expect_descriptor_equals (
    *bank_->chordAt (2), dsp::MusicalNote::E, dsp::ChordType::Minor);
  expect_descriptor_equals (
    *bank_->chordAt (3), dsp::MusicalNote::F, dsp::ChordType::Major);
  expect_descriptor_equals (
    *bank_->chordAt (4), dsp::MusicalNote::G, dsp::ChordType::Major);
  expect_descriptor_equals (
    *bank_->chordAt (5), dsp::MusicalNote::A, dsp::ChordType::Minor);
  expect_descriptor_equals (
    *bank_->chordAt (6), dsp::MusicalNote::B, dsp::ChordType::Diminished);
}

TEST_F (ChordPadBankControllerTest, ApplyPresetFromScaleOffsetsByRoot)
{
  // D Major scale starts on D.
  controller_->applyPresetFromScale (
    dsp::MusicalScale::ScaleType::Major, dsp::MusicalNote::D);

  ASSERT_EQ (bank_->rowCount (), 7);
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::D, dsp::ChordType::Major);
}

TEST_F (ChordPadBankControllerTest, ApplyPresetFromScaleIsUndoable)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  controller_->applyPresetFromScale (
    dsp::MusicalScale::ScaleType::Major, dsp::MusicalNote::C);
  ASSERT_EQ (bank_->rowCount (), 7);

  undo_stack_->undo ();
  ASSERT_EQ (bank_->rowCount (), 1);
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
}

// --- applyPreset ---

TEST_F (ChordPadBankControllerTest, ApplyPresetReplacesWithPresetDescriptors)
{
  ChordPreset preset;
  preset.addDescriptor (
    utils::make_qobject_unique<dsp::ChordDescriptor> (
      dsp::MusicalNote::A, dsp::ChordType::Minor, dsp::ChordAccent::Seventh, 1,
      dsp::MusicalNote::D));
  preset.addDescriptor (
    utils::make_qobject_unique<dsp::ChordDescriptor> (
      dsp::MusicalNote::F, dsp::ChordType::Major));

  controller_->applyPreset (&preset);

  ASSERT_EQ (bank_->rowCount (), 2);
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::A, dsp::ChordType::Minor,
    dsp::ChordAccent::Seventh, 1, true);
  EXPECT_EQ (bank_->chordAt (0)->bassNote (), dsp::MusicalNote::D);
  expect_descriptor_equals (
    *bank_->chordAt (1), dsp::MusicalNote::F, dsp::ChordType::Major);
}

TEST_F (ChordPadBankControllerTest, ApplyPresetNullIsNoOp)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);

  controller_->applyPreset (nullptr);

  ASSERT_EQ (bank_->rowCount (), 1);
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
  EXPECT_FALSE (undo_stack_->canUndo ());
}

TEST_F (ChordPadBankControllerTest, ApplyPresetIsUndoable)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);

  ChordPreset preset;
  preset.addDescriptor (
    utils::make_qobject_unique<dsp::ChordDescriptor> (
      dsp::MusicalNote::G, dsp::ChordType::Major));

  controller_->applyPreset (&preset);
  ASSERT_EQ (bank_->rowCount (), 1);
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::G, dsp::ChordType::Major);

  undo_stack_->undo ();
  ASSERT_EQ (bank_->rowCount (), 1);
  expect_descriptor_equals (
    *bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
}

} // namespace zrythm::frontends::gui
