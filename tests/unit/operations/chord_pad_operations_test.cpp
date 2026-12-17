// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "dsp/chord_descriptor.h"
#include "dsp/musical_scale.h"
#include "undo/undo_stack.h"
#include "utils/refusal.h"

#include "helpers/chord_pad_fixture.h"

#include "operations/chord_pad_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

namespace
{

class ChordPadOperationsTest : public test_helpers::ChordPadFixture
{
protected:
  OperationReport
  dispatch (OperationId id, const nlohmann::json &args, bool with_revision = true)
    const
  {
    std::optional<std::uint64_t> revision;
    if (with_revision)
      {
        revision = undo_stack_->revision ();
      }
    return operations_->dispatcher ().dispatch (
      id, args, DispatchOptions{ .expected_revision = revision });
  }

  OperationReport add_pad (
    dsp::MusicalNote                root_note,
    dsp::ChordType                  chord_type,
    std::optional<dsp::ChordAccent> chord_accent = std::nullopt,
    std::optional<dsp::MusicalNote> bass_note = std::nullopt,
    std::optional<int>              inversion = std::nullopt,
    std::optional<int>              index = std::nullopt) const
  {
    return operations_->dispatcher ().invoke (
      chord_pad_add_operation (), root_note, chord_type, chord_accent,
      bass_note, inversion, index);
  }

  OperationReport set_chord_pad (
    int                             index,
    dsp::MusicalNote                root_note,
    dsp::ChordType                  chord_type,
    dsp::ChordAccent                chord_accent,
    std::optional<dsp::MusicalNote> bass_note,
    int                             inversion) const
  {
    return operations_->dispatcher ().invoke (
      chord_pad_set_descriptor_operation (), index, root_note, chord_type,
      chord_accent, bass_note, inversion);
  }

  static ChordPadSpec pad_spec (
    dsp::MusicalNote                root_note,
    dsp::ChordType                  chord_type,
    dsp::ChordAccent                chord_accent = dsp::ChordAccent::None,
    int                             inversion = 0,
    std::optional<dsp::MusicalNote> bass_note = std::nullopt)
  {
    return ChordPadSpec{
      .root_note = root_note,
      .chord_type = chord_type,
      .chord_accent = chord_accent,
      .bass_note = bass_note,
      .inversion = inversion,
    };
  }

  static void expect_pad (
    const dsp::ChordDescriptor     &pad,
    dsp::MusicalNote                root_note,
    dsp::ChordType                  chord_type,
    dsp::ChordAccent                chord_accent = dsp::ChordAccent::None,
    int                             inversion = 0,
    std::optional<dsp::MusicalNote> bass_note = std::nullopt)
  {
    EXPECT_EQ (pad.rootNote (), root_note);
    EXPECT_EQ (pad.chordType (), chord_type);
    EXPECT_EQ (pad.chordAccent (), chord_accent);
    EXPECT_EQ (pad.inversion (), inversion);
    EXPECT_EQ (pad.hasBass (), bass_note.has_value ());
    if (bass_note.has_value ())
      {
        EXPECT_EQ (pad.bassNote (), *bass_note);
      }
  }
};

TEST_F (ChordPadOperationsTest, ListEmptyBank)
{
  const auto report =
    dispatch (kChordPadListId, nlohmann::json::object (), false);

  ASSERT_TRUE (report.applied ());
  EXPECT_TRUE (report.result.at ("items").empty ());
  EXPECT_EQ (report.result.at ("total_count").get<std::uint64_t> (), 0uz);
  EXPECT_TRUE (report.result.at ("next_cursor").is_null ());
  EXPECT_FALSE (report.result.at ("revision_changed").get<bool> ());
}

TEST_F (ChordPadOperationsTest, ListReturnsPadsAndPagesThem)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  bank_->addChord (
    dsp::MusicalNote::A, dsp::ChordType::Minor, dsp::ChordAccent::Seventh, 1,
    dsp::MusicalNote::G);
  bank_->addChord (dsp::MusicalNote::F, dsp::ChordType::Major);

  const auto first = dispatch (
    kChordPadListId,
    nlohmann::json{
      { "limit", 2 }
  },
    false);

  ASSERT_TRUE (first.applied ());
  const auto &items = first.result.at ("items");
  ASSERT_EQ (items.size (), 2uz);
  EXPECT_EQ (items[0].at ("index").get<int> (), 0);
  EXPECT_EQ (items[0].at ("root_note").get<std::string> (), "C");
  EXPECT_EQ (items[0].at ("chord_type").get<std::string> (), "Major");
  EXPECT_EQ (items[0].at ("chord_accent").get<std::string> (), "None");
  EXPECT_EQ (items[0].at ("inversion").get<int> (), 0);
  EXPECT_TRUE (items[0].at ("bass_note").is_null ());
  EXPECT_EQ (items[1].at ("index").get<int> (), 1);
  EXPECT_EQ (items[1].at ("root_note").get<std::string> (), "A");
  EXPECT_EQ (items[1].at ("chord_type").get<std::string> (), "Minor");
  EXPECT_EQ (items[1].at ("chord_accent").get<std::string> (), "Seventh");
  EXPECT_EQ (items[1].at ("inversion").get<int> (), 1);
  EXPECT_EQ (items[1].at ("bass_note").get<std::string> (), "G");
  EXPECT_EQ (first.result.at ("total_count").get<std::uint64_t> (), 3uz);
  ASSERT_TRUE (first.result.at ("next_cursor").is_string ());
  EXPECT_FALSE (first.result.at ("revision_changed").get<bool> ());

  const auto cursor = first.result.at ("next_cursor").get<std::string> ();
  const auto second = dispatch (
    kChordPadListId,
    nlohmann::json{
      { "limit",  2      },
      { "cursor", cursor }
  },
    false);

  ASSERT_TRUE (second.applied ());
  ASSERT_EQ (second.result.at ("items").size (), 1uz);
  EXPECT_EQ (second.result.at ("items")[0].at ("index").get<int> (), 2);
  EXPECT_TRUE (second.result.at ("next_cursor").is_null ());
  EXPECT_FALSE (second.result.at ("revision_changed").get<bool> ());
}

TEST_F (ChordPadOperationsTest, ListReportsRevisionChange)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  bank_->addChord (dsp::MusicalNote::D, dsp::ChordType::Minor);
  const auto first = dispatch (
    kChordPadListId,
    nlohmann::json{
      { "limit", 1 }
  },
    false);
  ASSERT_TRUE (first.applied ());
  ASSERT_TRUE (first.result.at ("next_cursor").is_string ());
  const auto cursor = first.result.at ("next_cursor").get<std::string> ();

  const auto added = add_pad (dsp::MusicalNote::E, dsp::ChordType::Diminished);
  ASSERT_TRUE (added.applied ());

  const auto next = dispatch (
    kChordPadListId,
    nlohmann::json{
      { "limit",  1      },
      { "cursor", cursor }
  },
    false);
  ASSERT_TRUE (next.applied ());
  EXPECT_TRUE (next.result.at ("revision_changed").get<bool> ());
}

TEST_F (ChordPadOperationsTest, RefusesEveryOperationWhenTheSessionHasNoBank)
{
  const auto operations = make_operations_without_bank ();

  // every operation takes the smallest arguments it accepts
  const nlohmann::json pad{
    { "root_note",    "C"     },
    { "chord_type",   "Major" },
    { "chord_accent", "None"  },
    { "inversion",    0       },
  };
  auto pad_at_zero = pad;
  pad_at_zero["index"] = 0;
  struct Call
  {
    OperationId    id;
    nlohmann::json args;
    bool           edit;
  };
  const Call calls[]{
    { .id = kChordPadListId, .args = nlohmann::json::object (), .edit = false },
    { .id = kChordPadAddId, .args = pad, .edit = true },
    { .id = kChordPadSetDescriptorId, .args = pad_at_zero, .edit = true },
    {
     .id = kChordPadRemoveId,
     .args = nlohmann::json{ { "index", 0 } },
     .edit = true,
     },
    {
     .id = kChordPadMoveId,
     .args = nlohmann::json{ { "from", 0 }, { "to", 0 } },
     .edit = true,
     },
    {
     .id = kChordPadTransposeId,
     .args = nlohmann::json{ { "semitones", 1 } },
     .edit = true,
     },
    {
     .id = kChordPadApplyScaleId,
     .args = nlohmann::json{ { "scale_type", "Major" }, { "root_note", "C" } },
     .edit = true,
     },
    {
     .id = kChordPadSetChordsId,
     .args = nlohmann::json{ { "chords", nlohmann::json::array ({ pad }) } },
     .edit = true,
     },
  };

  for (const auto &call : calls)
    {
      SCOPED_TRACE (call.id.to_string ());
      const auto report = operations->dispatcher ().dispatch (
        call.id, call.args,
        DispatchOptions{
          .expected_revision =
            call.edit ? std::optional (undo_stack_->revision ()) : std::nullopt });
      EXPECT_TRUE (report.refused ());
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
    }
}

TEST_F (ChordPadOperationsTest, AddAppendsAndUndoes)
{
  const auto report = add_pad (dsp::MusicalNote::C, dsp::ChordType::Major);

  ASSERT_TRUE (report.applied ());
  EXPECT_EQ (report.result.at ("index").get<int> (), 0);
  ASSERT_EQ (bank_->rowCount (), 1);
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
  ASSERT_EQ (report.command_texts.size (), 1uz);
  EXPECT_EQ (report.command_texts[0], "Add Chord Pad");
  EXPECT_TRUE (report.affected_objects.empty ());

  undo_stack_->undo ();
  EXPECT_EQ (bank_->rowCount (), 0);
  undo_stack_->redo ();
  ASSERT_EQ (bank_->rowCount (), 1);
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
}

TEST_F (ChordPadOperationsTest, AddAtPositionWithChordFields)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  bank_->addChord (dsp::MusicalNote::E, dsp::ChordType::Minor);

  const auto report = add_pad (
    dsp::MusicalNote::D, dsp::ChordType::Diminished, dsp::ChordAccent::Seventh,
    dsp::MusicalNote::F, 1, 1);

  ASSERT_TRUE (report.applied ());
  EXPECT_EQ (report.result.at ("index").get<int> (), 1);
  ASSERT_EQ (bank_->rowCount (), 3);
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
  expect_pad (
    *bank_->chordAt (1), dsp::MusicalNote::D, dsp::ChordType::Diminished,
    dsp::ChordAccent::Seventh, 1, dsp::MusicalNote::F);
  expect_pad (*bank_->chordAt (2), dsp::MusicalNote::E, dsp::ChordType::Minor);

  undo_stack_->undo ();
  ASSERT_EQ (bank_->rowCount (), 2);
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
  expect_pad (*bank_->chordAt (1), dsp::MusicalNote::E, dsp::ChordType::Minor);
}

TEST_F (ChordPadOperationsTest, AddRefusesBadPositionAndInversion)
{
  const auto bad_position = add_pad (
    dsp::MusicalNote::C, dsp::ChordType::Major, std::nullopt, std::nullopt,
    std::nullopt, 1);
  EXPECT_TRUE (bad_position.refused ());
  EXPECT_EQ (bad_position.refusal_kind, utils::RefusalKind::OutOfRange);

  const auto high_inversion = add_pad (
    dsp::MusicalNote::C, dsp::ChordType::Major, std::nullopt, std::nullopt, 3);
  EXPECT_TRUE (high_inversion.refused ());
  EXPECT_EQ (high_inversion.refusal_kind, utils::RefusalKind::OutOfRange);

  const auto low_inversion = add_pad (
    dsp::MusicalNote::C, dsp::ChordType::Major, std::nullopt, std::nullopt, -3);
  EXPECT_TRUE (low_inversion.refused ());
  EXPECT_EQ (low_inversion.refusal_kind, utils::RefusalKind::OutOfRange);

  EXPECT_FALSE (undo_stack_->canUndo ());
}

TEST_F (ChordPadOperationsTest, SetDescriptorUpdatesAndUndoes)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);

  const auto report = set_chord_pad (
    0, dsp::MusicalNote::A, dsp::ChordType::Minor, dsp::ChordAccent::Seventh,
    dsp::MusicalNote::D, 1);

  ASSERT_TRUE (report.applied ());
  ASSERT_EQ (bank_->rowCount (), 1);
  expect_pad (
    *bank_->chordAt (0), dsp::MusicalNote::A, dsp::ChordType::Minor,
    dsp::ChordAccent::Seventh, 1, dsp::MusicalNote::D);
  ASSERT_EQ (report.command_texts.size (), 1uz);
  EXPECT_EQ (report.command_texts[0], "Edit Chord Pad");

  undo_stack_->undo ();
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
  undo_stack_->redo ();
  expect_pad (
    *bank_->chordAt (0), dsp::MusicalNote::A, dsp::ChordType::Minor,
    dsp::ChordAccent::Seventh, 1, dsp::MusicalNote::D);
}

TEST_F (ChordPadOperationsTest, SetDescriptorAcceptsNegativeInversion)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);

  const auto report = set_chord_pad (
    0, dsp::MusicalNote::C, dsp::ChordType::Major, dsp::ChordAccent::None,
    std::nullopt, -1);

  ASSERT_TRUE (report.applied ());
  expect_pad (
    *bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major,
    dsp::ChordAccent::None, -1);
}

TEST_F (ChordPadOperationsTest, SetDescriptorSkipsUnchangedPad)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);

  const auto report = set_chord_pad (
    0, dsp::MusicalNote::C, dsp::ChordType::Major, dsp::ChordAccent::None,
    std::nullopt, 0);

  EXPECT_TRUE (report.applied ());
  EXPECT_TRUE (report.command_texts.empty ());
  EXPECT_FALSE (undo_stack_->canUndo ());
}

TEST_F (ChordPadOperationsTest, SetDescriptorRefusesBadPositionAndInversion)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);

  const auto bad_position = set_chord_pad (
    1, dsp::MusicalNote::C, dsp::ChordType::Major, dsp::ChordAccent::None,
    std::nullopt, 0);
  EXPECT_TRUE (bad_position.refused ());
  EXPECT_EQ (bad_position.refusal_kind, utils::RefusalKind::OutOfRange);

  const auto bad_inversion = set_chord_pad (
    0, dsp::MusicalNote::C, dsp::ChordType::Major, dsp::ChordAccent::None,
    std::nullopt, 3);
  EXPECT_TRUE (bad_inversion.refused ());
  EXPECT_EQ (bad_inversion.refusal_kind, utils::RefusalKind::OutOfRange);

  EXPECT_FALSE (undo_stack_->canUndo ());
}

TEST_F (ChordPadOperationsTest, RemoveDeletesAndUndoes)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  bank_->addChord (
    dsp::MusicalNote::D, dsp::ChordType::Minor, dsp::ChordAccent::None, 0,
    dsp::MusicalNote::A);

  const auto report =
    operations_->dispatcher ().invoke (chord_pad_remove_operation (), 0);

  ASSERT_TRUE (report.applied ());
  ASSERT_EQ (bank_->rowCount (), 1);
  expect_pad (
    *bank_->chordAt (0), dsp::MusicalNote::D, dsp::ChordType::Minor,
    dsp::ChordAccent::None, 0, dsp::MusicalNote::A);
  ASSERT_EQ (report.command_texts.size (), 1uz);
  EXPECT_EQ (report.command_texts[0], "Remove Chord Pad");

  undo_stack_->undo ();
  ASSERT_EQ (bank_->rowCount (), 2);
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
}

TEST_F (ChordPadOperationsTest, RemoveRefusesBadPosition)
{
  const auto empty_report =
    operations_->dispatcher ().invoke (chord_pad_remove_operation (), 0);
  EXPECT_TRUE (empty_report.refused ());
  EXPECT_EQ (empty_report.refusal_kind, utils::RefusalKind::OutOfRange);

  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  const auto out_of_range =
    operations_->dispatcher ().invoke (chord_pad_remove_operation (), 1);
  EXPECT_TRUE (out_of_range.refused ());
  EXPECT_EQ (out_of_range.refusal_kind, utils::RefusalKind::OutOfRange);
}

TEST_F (ChordPadOperationsTest, MoveReordersAndUndoes)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  bank_->addChord (dsp::MusicalNote::D, dsp::ChordType::Minor);
  bank_->addChord (dsp::MusicalNote::E, dsp::ChordType::Diminished);

  const auto report =
    operations_->dispatcher ().invoke (chord_pad_move_operation (), 0, 2);

  ASSERT_TRUE (report.applied ());
  ASSERT_EQ (bank_->rowCount (), 3);
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::D, dsp::ChordType::Minor);
  expect_pad (
    *bank_->chordAt (1), dsp::MusicalNote::E, dsp::ChordType::Diminished);
  expect_pad (*bank_->chordAt (2), dsp::MusicalNote::C, dsp::ChordType::Major);
  ASSERT_EQ (report.command_texts.size (), 1uz);
  EXPECT_EQ (report.command_texts[0], "Move Chord Pad");

  undo_stack_->undo ();
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
  expect_pad (*bank_->chordAt (1), dsp::MusicalNote::D, dsp::ChordType::Minor);
  expect_pad (
    *bank_->chordAt (2), dsp::MusicalNote::E, dsp::ChordType::Diminished);
}

TEST_F (ChordPadOperationsTest, MoveSkipsUnchangedPositionAndRefusesBadOnes)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  bank_->addChord (dsp::MusicalNote::D, dsp::ChordType::Minor);

  const auto no_op =
    operations_->dispatcher ().invoke (chord_pad_move_operation (), 1, 1);
  EXPECT_TRUE (no_op.applied ());
  EXPECT_TRUE (no_op.command_texts.empty ());
  EXPECT_FALSE (undo_stack_->canUndo ());

  const auto bad_from =
    operations_->dispatcher ().invoke (chord_pad_move_operation (), 2, 0);
  EXPECT_TRUE (bad_from.refused ());
  EXPECT_EQ (bad_from.refusal_kind, utils::RefusalKind::OutOfRange);

  const auto bad_to =
    operations_->dispatcher ().invoke (chord_pad_move_operation (), 0, 2);
  EXPECT_TRUE (bad_to.refused ());
  EXPECT_EQ (bad_to.refusal_kind, utils::RefusalKind::OutOfRange);
}

TEST_F (ChordPadOperationsTest, TransposeShiftsRootsAndBasses)
{
  bank_->addChord (
    dsp::MusicalNote::C, dsp::ChordType::Major, dsp::ChordAccent::Seventh, 1,
    dsp::MusicalNote::G);
  bank_->addChord (dsp::MusicalNote::E, dsp::ChordType::Minor);

  const auto report =
    operations_->dispatcher ().invoke (chord_pad_transpose_operation (), 1);

  ASSERT_TRUE (report.applied ());
  // the accents and the inversions stay
  expect_pad (
    *bank_->chordAt (0), dsp::MusicalNote::CSharp, dsp::ChordType::Major,
    dsp::ChordAccent::Seventh, 1, dsp::MusicalNote::GSharp);
  expect_pad (*bank_->chordAt (1), dsp::MusicalNote::F, dsp::ChordType::Minor);
  ASSERT_EQ (report.command_texts.size (), 1uz);
  EXPECT_EQ (report.command_texts[0], "Transpose Chord Pads");

  undo_stack_->undo ();
  expect_pad (
    *bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major,
    dsp::ChordAccent::Seventh, 1, dsp::MusicalNote::G);
}

TEST_F (ChordPadOperationsTest, TransposeWrapsAndSkipsNoOps)
{
  bank_->addChord (dsp::MusicalNote::B, dsp::ChordType::Major);

  const auto up =
    operations_->dispatcher ().invoke (chord_pad_transpose_operation (), 1);
  ASSERT_TRUE (up.applied ());
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);

  const auto down =
    operations_->dispatcher ().invoke (chord_pad_transpose_operation (), -1);
  ASSERT_TRUE (down.applied ());
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::B, dsp::ChordType::Major);

  const auto revision_before = undo_stack_->revision ();
  const auto octave =
    operations_->dispatcher ().invoke (chord_pad_transpose_operation (), 12);
  EXPECT_TRUE (octave.applied ());
  EXPECT_TRUE (octave.command_texts.empty ());
  EXPECT_EQ (undo_stack_->revision (), revision_before);
}

TEST_F (ChordPadOperationsTest, TransposeEmptyBankIsNoOp)
{
  const auto empty =
    operations_->dispatcher ().invoke (chord_pad_transpose_operation (), 1);
  EXPECT_TRUE (empty.applied ());
  EXPECT_TRUE (empty.command_texts.empty ());
}

TEST_F (ChordPadOperationsTest, ApplyScaleReplacesPadsAndUndoes)
{
  bank_->addChord (
    dsp::MusicalNote::C, dsp::ChordType::Major, dsp::ChordAccent::Seventh, 1,
    dsp::MusicalNote::G);

  const auto report = operations_->dispatcher ().invoke (
    chord_pad_apply_scale_operation (), dsp::MusicalScale::ScaleType::Major,
    dsp::MusicalNote::C);

  ASSERT_TRUE (report.applied ());
  ASSERT_EQ (bank_->rowCount (), 7);
  // every new pad has no accent, no bass and inversion 0
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
  expect_pad (*bank_->chordAt (1), dsp::MusicalNote::D, dsp::ChordType::Minor);
  expect_pad (
    *bank_->chordAt (6), dsp::MusicalNote::B, dsp::ChordType::Diminished);
  ASSERT_EQ (report.command_texts.size (), 1uz);
  EXPECT_EQ (report.command_texts[0], "Apply Scale Preset");

  const auto revision_before = undo_stack_->revision ();
  const auto repeated = operations_->dispatcher ().invoke (
    chord_pad_apply_scale_operation (), dsp::MusicalScale::ScaleType::Major,
    dsp::MusicalNote::C);
  EXPECT_TRUE (repeated.applied ());
  EXPECT_TRUE (repeated.command_texts.empty ());
  EXPECT_EQ (undo_stack_->revision (), revision_before);

  undo_stack_->undo ();
  ASSERT_EQ (bank_->rowCount (), 1);
  expect_pad (
    *bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major,
    dsp::ChordAccent::Seventh, 1, dsp::MusicalNote::G);
}

TEST_F (
  ChordPadOperationsTest,
  ApplyScaleOffsetsByRootAndRefusesScalesWithoutTriads)
{
  const auto report = operations_->dispatcher ().invoke (
    chord_pad_apply_scale_operation (), dsp::MusicalScale::ScaleType::Major,
    dsp::MusicalNote::D);
  ASSERT_TRUE (report.applied ());
  ASSERT_EQ (bank_->rowCount (), 7);
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::D, dsp::ChordType::Major);

  // Blues has no notes in the scale tables; Chromatic has notes and no
  // triads
  const auto revision_before = undo_stack_->revision ();
  for (
    const auto scale_type : {
      dsp::MusicalScale::ScaleType::Blues,
      dsp::MusicalScale::ScaleType::Chromatic,
    })
    {
      const auto unsupported = operations_->dispatcher ().invoke (
        chord_pad_apply_scale_operation (), scale_type, dsp::MusicalNote::C);
      EXPECT_TRUE (unsupported.refused ());
      EXPECT_EQ (unsupported.refusal_kind, utils::RefusalKind::Unsupported);
    }
  ASSERT_EQ (bank_->rowCount (), 7);
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::D, dsp::ChordType::Major);
  EXPECT_EQ (undo_stack_->revision (), revision_before);
}

TEST_F (ChordPadOperationsTest, SetChordsReplacesAndUndoes)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);

  const std::vector<ChordPadSpec> pads{
    pad_spec (
      dsp::MusicalNote::A, dsp::ChordType::Minor, dsp::ChordAccent::Seventh, 1,
      dsp::MusicalNote::D),
    pad_spec (dsp::MusicalNote::F, dsp::ChordType::Major),
  };
  const auto report =
    operations_->dispatcher ().invoke (chord_pad_set_chords_operation (), pads);

  ASSERT_TRUE (report.applied ());
  ASSERT_EQ (bank_->rowCount (), 2);
  expect_pad (
    *bank_->chordAt (0), dsp::MusicalNote::A, dsp::ChordType::Minor,
    dsp::ChordAccent::Seventh, 1, dsp::MusicalNote::D);
  expect_pad (*bank_->chordAt (1), dsp::MusicalNote::F, dsp::ChordType::Major);
  ASSERT_EQ (report.command_texts.size (), 1uz);
  EXPECT_EQ (report.command_texts[0], "Replace Chord Pads");

  undo_stack_->undo ();
  ASSERT_EQ (bank_->rowCount (), 1);
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
}

TEST_F (ChordPadOperationsTest, SetChordsClearsAndSkipsUnchanged)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);
  bank_->addChord (dsp::MusicalNote::D, dsp::ChordType::Minor);

  const auto unchanged = operations_->dispatcher ().invoke (
    chord_pad_set_chords_operation (),
    std::vector<ChordPadSpec>{
      pad_spec (dsp::MusicalNote::C, dsp::ChordType::Major),
      pad_spec (dsp::MusicalNote::D, dsp::ChordType::Minor),
    });
  EXPECT_TRUE (unchanged.applied ());
  EXPECT_TRUE (unchanged.command_texts.empty ());
  EXPECT_FALSE (undo_stack_->canUndo ());

  const auto cleared = operations_->dispatcher ().invoke (
    chord_pad_set_chords_operation (), std::vector<ChordPadSpec>{});
  ASSERT_TRUE (cleared.applied ());
  EXPECT_EQ (bank_->rowCount (), 0);
  ASSERT_EQ (cleared.command_texts.size (), 1uz);
  EXPECT_EQ (cleared.command_texts[0], "Replace Chord Pads");

  undo_stack_->undo ();
  ASSERT_EQ (bank_->rowCount (), 2);
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);
  expect_pad (*bank_->chordAt (1), dsp::MusicalNote::D, dsp::ChordType::Minor);
}

TEST_F (ChordPadOperationsTest, SetChordsRefusesBadInversion)
{
  bank_->addChord (dsp::MusicalNote::C, dsp::ChordType::Major);

  const auto report = operations_->dispatcher ().invoke (
    chord_pad_set_chords_operation (),
    std::vector<ChordPadSpec>{
      pad_spec (
        dsp::MusicalNote::C, dsp::ChordType::Major, dsp::ChordAccent::None, 3),
    });

  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_FALSE (undo_stack_->canUndo ());
}

TEST_F (ChordPadOperationsTest, JsonDispatchAddsAndValidatesArguments)
{
  const auto report = dispatch (
    kChordPadAddId,
    nlohmann::json{
      { "root_note",  "C"     },
      { "chord_type", "Major" }
  });

  ASSERT_TRUE (report.applied ());
  EXPECT_EQ (report.result.at ("index").get<int> (), 0);
  ASSERT_EQ (bank_->rowCount (), 1);
  expect_pad (*bank_->chordAt (0), dsp::MusicalNote::C, dsp::ChordType::Major);

  const auto unknown = dispatch (
    kChordPadAddId,
    nlohmann::json{
      { "root_note",  "D"     },
      { "chord_type", "Minor" },
      { "extra",      1       },
  });
  EXPECT_TRUE (unknown.refused ());
  EXPECT_EQ (unknown.refusal_kind, utils::RefusalKind::InvalidParameter);

  const auto no_revision = dispatch (
    kChordPadAddId,
    nlohmann::json{
      { "root_note",  "E"     },
      { "chord_type", "Minor" }
  },
    false);
  EXPECT_TRUE (no_revision.refused ());
  EXPECT_EQ (no_revision.refusal_kind, utils::RefusalKind::MissingRevision);
}

TEST_F (ChordPadOperationsTest, JsonDispatchTakesTheSharpAndFlatSpellingsOfANote)
{
  const auto added = dispatch (
    kChordPadAddId,
    nlohmann::json{
      { "root_note",  "Bb"    },
      { "chord_type", "Major" }
  });
  ASSERT_TRUE (added.applied ());
  ASSERT_EQ (bank_->rowCount (), 1);
  expect_pad (
    *bank_->chordAt (0), dsp::MusicalNote::ASharp, dsp::ChordType::Major);

  // the list names the note by its enumerator
  const auto listed =
    dispatch (kChordPadListId, nlohmann::json::object (), false);
  ASSERT_TRUE (listed.applied ());
  EXPECT_EQ (
    listed.result.at ("items")[0].at ("root_note").get<std::string> (),
    "ASharp");

  const auto edited = dispatch (
    kChordPadSetDescriptorId,
    nlohmann::json{
      { "index",        0       },
      { "root_note",    "F#"    },
      { "chord_type",   "Minor" },
      { "chord_accent", "None"  },
      { "inversion",    0       }
  });
  ASSERT_TRUE (edited.applied ());
  expect_pad (
    *bank_->chordAt (0), dsp::MusicalNote::FSharp, dsp::ChordType::Minor);
}

TEST_F (ChordPadOperationsTest, JsonDispatchSetChordsParsesAndValidates)
{
  const nlohmann::json pad{
    { "root_note",    "A"       },
    { "chord_type",   "Minor"   },
    { "chord_accent", "Seventh" },
    { "inversion",    1         },
    { "bass_note",    "D"       },
  };
  const auto report = dispatch (
    kChordPadSetChordsId,
    nlohmann::json{
      { "chords", nlohmann::json::array ({ pad }) }
  });

  ASSERT_TRUE (report.applied ());
  ASSERT_EQ (bank_->rowCount (), 1);
  expect_pad (
    *bank_->chordAt (0), dsp::MusicalNote::A, dsp::ChordType::Minor,
    dsp::ChordAccent::Seventh, 1, dsp::MusicalNote::D);

  const nlohmann::json bad_pad{
    { "root_note",    "C"     },
    { "chord_type",   "Major" },
    { "chord_accent", "None"  },
    { "inversion",    3       },
  };
  const auto bad = dispatch (
    kChordPadSetChordsId,
    nlohmann::json{
      { "chords", nlohmann::json::array ({ bad_pad }) }
  });
  EXPECT_TRUE (bad.refused ());
  EXPECT_EQ (bad.refusal_kind, utils::RefusalKind::OutOfRange);
  ASSERT_EQ (bank_->rowCount (), 1);
  expect_pad (
    *bank_->chordAt (0), dsp::MusicalNote::A, dsp::ChordType::Minor,
    dsp::ChordAccent::Seventh, 1, dsp::MusicalNote::D);
}

} // namespace

} // namespace zrythm::operations
