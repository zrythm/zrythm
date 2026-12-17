// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "commands/chord_pad_commands.h"
#include "dsp/chord_descriptor.h"
#include "dsp/musical_scale.h"
#include "structure/project/chord_pad_bank.h"
#include "utils/refusal.h"

#include <QObject>
#include <QString>

#include "operations/chord_pad_operations.h"
#include "operations/operation_context.h"
#include "operations/pagination.h"
#include "operations/param_types.h"
#include <fmt/format.h>
#include <nlohmann/json.hpp>

namespace zrythm::operations::detail
{

namespace
{

using structure::project::ChordPadBank;

nlohmann::json
describe_pad (const dsp::ChordDescriptor &pad, int index)
{
  auto described = nlohmann::json{
    { "index",        index                             },
    { "root_note",    enum_name_of (pad.rootNote ())    },
    { "chord_type",   enum_name_of (pad.chordType ())   },
    { "chord_accent", enum_name_of (pad.chordAccent ()) },
    { "inversion",    pad.inversion ()                  },
  };
  described["bass_note"] =
    pad.hasBass ()
      ? nlohmann::json (enum_name_of (pad.bassNote ()))
      : nlohmann::json (nullptr);
  return described;
}

std::optional<Refusal>
existing_index_refusal (std::string_view parameter, int count, int index)
{
  if (index < count)
    {
      return std::nullopt;
    }
  if (count == 0)
    {
      return Refusal{
        .kind = utils::RefusalKind::OutOfRange,
        .reason = fmt::format (
          "the chord pad bank is empty; {} names no pad", parameter),
      };
    }
  return Refusal{
    .kind = utils::RefusalKind::OutOfRange,
    .reason = fmt::format (
      "{} must be less than {}, the number of chord pads", parameter, count),
  };
}

std::optional<Refusal>
insert_index_refusal (std::string_view parameter, int count, int index)
{
  if (index <= count)
    {
      return std::nullopt;
    }
  return Refusal{
    .kind = utils::RefusalKind::OutOfRange,
    .reason = fmt::format (
      "{} must be at most {}, the number of chord pads", parameter, count),
  };
}

/** Passes the chord pad bank of the session to @p handler, or refuses
 * @p ctx when the session has none. */
template <typename Handler>
OperationReport
with_chord_pad_bank (OperationContext &ctx, Handler &&handler)
{
  auto * bank = ctx.environment ().chord_pad_bank ();
  if (bank == nullptr)
    {
      return ctx.refused (
        utils::RefusalKind::Unavailable, "this session has no chord pad bank");
    }
  return std::forward<Handler> (handler) (*bank);
}

std::optional<Refusal>
chord_refusal (
  dsp::MusicalNote root_note,
  dsp::ChordType   chord_type,
  dsp::ChordAccent chord_accent,
  int              inversion)
{
  return refusal_of (check_signed_chord_inversion (
    root_note, chord_type, chord_accent, inversion));
}

commands::ChordPadState
state_of (
  dsp::MusicalNote                root_note,
  dsp::ChordType                  chord_type,
  dsp::ChordAccent                chord_accent,
  std::optional<dsp::MusicalNote> bass_note,
  int                             inversion)
{
  return {
    .rootNote = root_note,
    .type = chord_type,
    .accent = chord_accent,
    .inversion = inversion,
    .bass = bass_note,
  };
}

OperationReport
replace_all_pads (
  OperationContext                    &ctx,
  ChordPadBank                        &bank,
  std::vector<commands::ChordPadState> after,
  const QString                       &text)
{
  const auto count = bank.rowCount ();
  bool       unchanged = static_cast<int> (after.size ()) == count;
  if (unchanged)
    {
      for (const auto index : std::views::iota (0, count))
        {
          const auto * pad = bank.chordAt (index);
          if (
            pad == nullptr
            || commands::ChordPadState::from_descriptor (*pad) != after[index])
            {
              unchanged = false;
              break;
            }
        }
    }
  if (unchanged)
    {
      return ctx.applied ();
    }
  std::ignore = ctx.push_command (
    std::make_unique<commands::ReplaceAllChordPadsCommand> (
      bank, std::move (after), text));
  return ctx.applied ();
}

} // namespace

OperationReport
list_chord_pads (
  OperationContext  &ctx,
  LimitParam         limit,
  const CursorParam &cursor)
{
  return with_chord_pad_bank (ctx, [&] (ChordPadBank &bank) {
    PageBuilder page (
      limit, cursor, ctx.environment ().undo_stack ().revision ());
    const auto count = bank.rowCount ();
    for (const auto index : std::views::iota (0, count))
      {
        const auto * pad = bank.chordAt (index);
        if (pad == nullptr)
          {
            continue;
          }
        page.consider (
          static_cast<std::uint64_t> (index), std::string{},
          [pad, index] { return describe_pad (*pad, index); });
      }
    return ctx.applied (page.finish (static_cast<std::uint64_t> (count)));
  });
}

OperationReport
add_chord_pad (
  OperationContext               &ctx,
  dsp::MusicalNote                root_note,
  dsp::ChordType                  chord_type,
  std::optional<dsp::ChordAccent> chord_accent,
  std::optional<dsp::MusicalNote> bass_note,
  std::optional<int>              inversion,
  std::optional<int>              index)
{
  return with_chord_pad_bank (ctx, [&] (ChordPadBank &bank) {
    const auto accent = chord_accent.value_or (dsp::ChordAccent::None);
    const auto pad_inversion = inversion.value_or (0);
    if (
      const auto refusal =
        chord_refusal (root_note, chord_type, accent, pad_inversion))
      {
        return ctx.refused (refusal->kind, refusal->reason);
      }
    int insert_index = bank.rowCount ();
    if (index.has_value ())
      {
        if (
          const auto refusal =
            insert_index_refusal ("index", bank.rowCount (), *index))
          {
            return ctx.refused (refusal->kind, refusal->reason);
          }
        insert_index = *index;
      }
    auto state =
      state_of (root_note, chord_type, accent, bass_note, pad_inversion);
    std::ignore = ctx.push_command (
      std::make_unique<commands::AddChordPadCommand> (
        bank, std::move (state), insert_index));
    return ctx.applied (
      nlohmann::json{
        { "index", insert_index }
    });
  });
}

OperationReport
set_chord_pad_descriptor (
  OperationContext               &ctx,
  int                             index,
  dsp::MusicalNote                root_note,
  dsp::ChordType                  chord_type,
  dsp::ChordAccent                chord_accent,
  std::optional<dsp::MusicalNote> bass_note,
  int                             inversion)
{
  return with_chord_pad_bank (ctx, [&] (ChordPadBank &bank) {
    if (
      const auto refusal =
        existing_index_refusal ("index", bank.rowCount (), index))
      {
        return ctx.refused (refusal->kind, refusal->reason);
      }
    if (
      const auto refusal =
        chord_refusal (root_note, chord_type, chord_accent, inversion))
      {
        return ctx.refused (refusal->kind, refusal->reason);
      }
    auto after =
      state_of (root_note, chord_type, chord_accent, bass_note, inversion);
    const auto * pad = bank.chordAt (index);
    if (
      pad != nullptr && commands::ChordPadState::from_descriptor (*pad) == after)
      {
        return ctx.applied ();
      }
    std::ignore = ctx.push_command (
      std::make_unique<commands::EditChordPadCommand> (
        bank, index, std::move (after)));
    return ctx.applied ();
  });
}

OperationReport
remove_chord_pad (OperationContext &ctx, int index)
{
  return with_chord_pad_bank (ctx, [&] (ChordPadBank &bank) {
    if (
      const auto refusal =
        existing_index_refusal ("index", bank.rowCount (), index))
      {
        return ctx.refused (refusal->kind, refusal->reason);
      }
    std::ignore = ctx.push_command (
      std::make_unique<commands::RemoveChordPadCommand> (bank, index));
    return ctx.applied ();
  });
}

OperationReport
move_chord_pad (OperationContext &ctx, int from, int to)
{
  return with_chord_pad_bank (ctx, [&] (ChordPadBank &bank) {
    if (
      const auto refusal =
        existing_index_refusal ("from", bank.rowCount (), from))
      {
        return ctx.refused (refusal->kind, refusal->reason);
      }
    if (const auto refusal = existing_index_refusal ("to", bank.rowCount (), to))
      {
        return ctx.refused (refusal->kind, refusal->reason);
      }
    if (from == to)
      {
        return ctx.applied ();
      }
    std::ignore = ctx.push_command (
      std::make_unique<commands::MoveChordPadCommand> (bank, from, to));
    return ctx.applied ();
  });
}

OperationReport
transpose_chord_pads (OperationContext &ctx, int semitones)
{
  return with_chord_pad_bank (ctx, [&] (ChordPadBank &bank) {
    std::vector<commands::ChordPadState> after;
    after.reserve (static_cast<std::size_t> (bank.rowCount ()));
    for (const auto index : std::views::iota (0, bank.rowCount ()))
      {
        const auto * pad = bank.chordAt (index);
        if (pad == nullptr)
          {
            continue;
          }
        auto state = commands::ChordPadState::from_descriptor (*pad);
        state.rootNote = dsp::chords::transpose_note (state.rootNote, semitones);
        if (state.bass.has_value ())
          {
            state.bass = dsp::chords::transpose_note (*state.bass, semitones);
          }
        after.push_back (std::move (state));
      }
    return replace_all_pads (
      ctx, bank, std::move (after), QObject::tr ("Transpose Chord Pads"));
  });
}

OperationReport
apply_scale_to_chord_pads (
  OperationContext            &ctx,
  dsp::MusicalScale::ScaleType scale_type,
  dsp::MusicalNote             root_note)
{
  return with_chord_pad_bank (ctx, [&] (ChordPadBank &bank) {
    const auto triads =
      dsp::MusicalScale::get_diatonic_triads (scale_type, root_note);
    if (triads.empty ())
      {
        return ctx.refused (
          utils::RefusalKind::Unsupported, "the scale has no diatonic triads");
      }
    std::vector<commands::ChordPadState> after;
    after.reserve (triads.size ());
    for (const auto &triad : triads)
      {
        after.push_back (state_of (
          triad.root_note, triad.chord_type, dsp::ChordAccent::None,
          std::nullopt, 0));
      }
    return replace_all_pads (
      ctx, bank, std::move (after), QObject::tr ("Apply Scale Preset"));
  });
}

OperationReport
set_chord_pads (OperationContext &ctx, std::span<const ChordPadSpec> pads)
{
  return with_chord_pad_bank (ctx, [&] (ChordPadBank &bank) {
    std::vector<commands::ChordPadState> after;
    after.reserve (pads.size ());
    for (const auto &pad : pads)
      {
        after.push_back (state_of (
          pad.root_note, pad.chord_type, pad.chord_accent, pad.bass_note,
          pad.inversion));
      }
    return replace_all_pads (
      ctx, bank, std::move (after), QObject::tr ("Replace Chord Pads"));
  });
}

} // namespace zrythm::operations::detail

namespace zrythm::operations
{

std::vector<Operation>
make_chord_pad_operations ()
{
  return {
    Operation{ chord_pad_list_operation () },
    Operation{ chord_pad_add_operation () },
    Operation{ chord_pad_set_descriptor_operation () },
    Operation{ chord_pad_remove_operation () },
    Operation{ chord_pad_move_operation () },
    Operation{ chord_pad_transpose_operation () },
    Operation{ chord_pad_apply_scale_operation () },
    Operation{ chord_pad_set_chords_operation () },
  };
}

} // namespace zrythm::operations
