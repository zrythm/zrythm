// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "controllers/recording_mode.h"

#include <QObject>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::dsp
{
class SnapGrid;
}

namespace zrythm::operations
{
class OperationDispatcher;
}

namespace zrythm::frontends::gui
{

/**
 * @brief Controller for transport navigation.
 *
 * Moves the playhead between the snap points of a snap grid through the
 * session's transport.set_playhead_position operation. Each move also
 * sets the cue point to the new position.
 */
class TransportController : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("")
  QML_EXTENDED_NAMESPACE (zrythm::controllers::recording)

public:
  /**
   * @param operation_dispatcher Dispatches the playhead moves. Its
   * environment holds the transport whose playhead moves.
   * @param snap_grid The grid whose snap points the playhead moves
   * between.
   * @param parent The parent object.
   */
  TransportController (
    operations::OperationDispatcher &operation_dispatcher,
    dsp::SnapGrid                   &snap_grid,
    QObject *                        parent = nullptr);

  /**
   * @brief Moves the playhead backward to the previous snap point.
   *
   * When the playhead is on a snap point, it moves to the point
   * before that one. While the transport rolls, the same happens
   * when the playhead passed the previous snap point less than
   * `REPEATED_BACKWARD_MS` ago.
   */
  Q_INVOKABLE void moveBackward () [[clang::blocking]];

  /**
   * @brief Moves the playhead forward to the next snap point.
   */
  Q_INVOKABLE void moveForward () [[clang::blocking]];

private:
  operations::OperationDispatcher &operation_dispatcher_;
  dsp::SnapGrid                   &snap_grid_;
};

} // namespace zrythm::frontends::gui
