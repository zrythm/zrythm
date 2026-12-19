// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "commands/set_clip_loop_points_command.h"
#include "dsp/tick_types.h"
#include "structure/arrangement/clip.h"

#include <QObject>
#include <QtQmlIntegration/qqmlintegration.h>

#include "operations/operation_dispatcher.h"

namespace zrythm::frontends::gui
{

class OperationReporter;

/**
 * @brief Edits the loop points of one clip.
 *
 * Loop-point dragging uses a preview-then-commit lifecycle: @ref
 * updateClipLoopPointsDrag mutates the clip directly for live visual feedback,
 * and @ref endClipLoopPointsDrag restores the pre-drag state and commits once
 * through @c clip.set_loop_points. @ref abortClipLoopPointsDrag reverts the
 * live preview without committing. A commit that did not apply is logged
 * through the reporter.
 */
class ClipController : public QObject
{
  Q_OBJECT
  Q_PROPERTY (
    zrythm::structure::arrangement::Clip * clip READ clip WRITE setClip NOTIFY
      clipChanged)
  QML_ELEMENT
  QML_UNCREATABLE ("One instance per project")

public:
  explicit ClipController (
    operations::OperationDispatcher &operation_dispatcher,
    OperationReporter               &reporter,
    QObject *                        parent = nullptr);

  structure::arrangement::Clip * clip () const { return clip_; }
  void                           setClip (structure::arrangement::Clip * clip);
  Q_SIGNAL void                  clipChanged ();

  /// Begin a loop-points drag gesture. Captures the pre-drag state; the command
  /// is pushed only on @ref endClipLoopPointsDrag.
  Q_INVOKABLE void beginClipLoopPointsDrag ();

  /// Live-update the clip's loop points to the given content-tick positions for
  /// visual feedback. The caller passes the pre-drag values for axes not being
  /// dragged.
  Q_INVOKABLE void updateClipLoopPointsDrag (
    double clipStartTicks,
    double loopStartTicks,
    double loopEndTicks);

  /// Commit the drag through @c clip.set_loop_points. A no-op gesture pushes
  /// nothing.
  Q_INVOKABLE void endClipLoopPointsDrag ();

  /// Revert the live preview to the pre-drag state without committing.
  Q_INVOKABLE void abortClipLoopPointsDrag ();

private:
  operations::OperationDispatcher             &operation_dispatcher_;
  OperationReporter                           &reporter_;
  structure::arrangement::Clip *               clip_{};
  bool                                         drag_active_{ false };
  commands::SetClipLoopPointsCommand::Snapshot drag_before_;
};

} // namespace zrythm::frontends::gui
