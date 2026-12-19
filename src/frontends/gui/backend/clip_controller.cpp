// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <optional>

#include "frontends/gui/backend/clip_controller.h"
#include "frontends/gui/backend/operation_reporter.h"
#include "utils/units.h"

#include "operations/arranger_object_operations.h"

namespace zrythm::frontends::gui
{

ClipController::ClipController (
  operations::OperationDispatcher &operation_dispatcher,
  OperationReporter               &reporter,
  QObject *                        parent)
    : QObject (parent), operation_dispatcher_ (operation_dispatcher),
      reporter_ (reporter)
{
}

void
ClipController::setClip (structure::arrangement::Clip * clip)
{
  if (clip_ != clip)
    {
      // Finalize an in-flight gesture against the (still-valid) old clip
      // before switching, so no stale command is left referencing it.
      if (drag_active_)
        endClipLoopPointsDrag ();
      clip_ = clip;
      Q_EMIT clipChanged ();
    }
}

void
ClipController::beginClipLoopPointsDrag ()
{
  if (clip_ == nullptr)
    return;
  drag_before_ = commands::SetClipLoopPointsCommand::snapshot_of (*clip_);
  drag_active_ = true;
}

void
ClipController::updateClipLoopPointsDrag (
  double clipStartTicks,
  double loopStartTicks,
  double loopEndTicks)
{
  if (!drag_active_ || clip_ == nullptr)
    return;
  commands::SetClipLoopPointsCommand::apply_to_clip (
    *clip_, dsp::ContentTick{ units::ticks (clipStartTicks) },
    dsp::ContentTick{ units::ticks (loopStartTicks) },
    dsp::ContentTick{ units::ticks (loopEndTicks) });
}

void
ClipController::endClipLoopPointsDrag ()
{
  if (!drag_active_ || clip_ == nullptr)
    {
      drag_active_ = false;
      return;
    }

  // Snapshot the post-drag state, then restore the clip to the pre-drag state
  // so the operation records the pre-drag origin.
  const auto after = commands::SetClipLoopPointsCommand::snapshot_of (*clip_);
  drag_active_ = false;
  commands::SetClipLoopPointsCommand::restore_snapshot (*clip_, drag_before_);

  // No-op gesture: nothing to undo.
  if (after == drag_before_)
    return;

  const auto report = operation_dispatcher_.invoke (
    operations::clip_set_loop_points_operation (), clip_,
    std::optional{ after.clip_start }, std::optional{ after.loop_start },
    std::optional{ after.loop_end });
  if (!report.applied ())
    {
      reporter_.log ("Setting the clip loop points", report);
    }
}

void
ClipController::abortClipLoopPointsDrag ()
{
  if (!drag_active_ || clip_ == nullptr)
    {
      drag_active_ = false;
      return;
    }
  // Revert the live preview to the pre-drag state.
  commands::SetClipLoopPointsCommand::restore_snapshot (*clip_, drag_before_);
  drag_active_ = false;
}

} // namespace zrythm::frontends::gui
