// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "commands/command.h"
#include "dsp/tick_types.h"
#include "structure/arrangement/clip.h"
#include "utils/typed_uuid_reference.h"

#include <QObject>
#include <QString>

namespace zrythm::commands
{

/**
 * @brief Sets a clip's clip-start / loop-start / loop-end to absolute content
 * positions, undoably.
 *
 * The command is immutable once constructed: it captures the clip's current
 * state as @c before_ at construction and applies the given target on
 * @c redo(). Live dragging updates the clip directly during the gesture and
 * pushes a single command at the end.
 *
 * The clip is held by a reference-counted @ref TypedUuidReference, so it stays
 * alive while the command is on the undo stack.
 */
class SetClipLoopPointsCommand : public Command
{
public:
  /// Snapshot of the three loop positions plus the track-bounds flag.
  struct Snapshot
  {
    dsp::ContentTick clip_start;
    dsp::ContentTick loop_start;
    dsp::ContentTick loop_end;
    bool             track_bounds{ true };

    bool operator== (const Snapshot &) const = default;
  };

  /// Capture @c before_ from @p clip's current state; @p redo() moves it
  /// to the given target.
  SetClipLoopPointsCommand (
    utils::TypedUuidReference<structure::arrangement::Clip> clip,
    dsp::ContentTick                                        new_clip_start,
    dsp::ContentTick                                        new_loop_start,
    dsp::ContentTick                                        new_loop_end,
    QString text = QObject::tr ("Change Clip Loop Points"));

  void undo () override;
  void redo () override;

  /// Returns whether the given positions match @p clip's default loop range
  /// (0, 0, content length), which re-engages length-tracking.
  static bool is_default_range (
    const structure::arrangement::Clip &clip,
    dsp::ContentTick                    clip_start,
    dsp::ContentTick                    loop_start,
    dsp::ContentTick                    loop_end);

  /// Apply a loop-points target to @p clip directly: length-tracking is
  /// disabled, the three positions are written atomically (no per-set
  /// clamping via @ref Clip::set_loop_range), and tracking is re-engaged when
  /// the result is the default range (0, 0, length).
  static void apply_to_clip (
    structure::arrangement::Clip &clip,
    dsp::ContentTick              clip_start,
    dsp::ContentTick              loop_start,
    dsp::ContentTick              loop_end);

  /// Restore a previously captured snapshot to @p clip, preserving its
  /// exact positions and length-tracking flag.
  static void
  restore_snapshot (structure::arrangement::Clip &clip, const Snapshot &snapshot);

  /// Read a snapshot of @p clip's current loop-points state.
  static Snapshot snapshot_of (const structure::arrangement::Clip &clip);

private:
  utils::TypedUuidReference<structure::arrangement::Clip> clip_;
  Snapshot                                                before_;
  Snapshot                                                after_;
};

} // namespace zrythm::commands
