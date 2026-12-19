// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "structure/tracks/track_all.h"

#include <QObject>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::operations
{
class OperationDispatcher;
}

namespace zrythm::frontends::gui
{

class OperationReporter;

/**
 * @brief Adds tracks to the project through the track.add operation.
 */
class TrackCreator : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("One instance per project")

public:
  explicit TrackCreator (
    operations::OperationDispatcher &operation_dispatcher,
    OperationReporter               &reporter,
    QObject *                        parent = nullptr);

  /**
   * Adds an empty track of @p trackType through track.add and returns
   * it, or null when the operation refused or failed. The reason is
   * logged.
   */
  Q_INVOKABLE structure::tracks::Track *
  addEmptyTrackFromType (structure::tracks::Track::Type trackType) const;

private:
  operations::OperationDispatcher &operation_dispatcher_;
  OperationReporter               &reporter_;
};
} // namespace zrythm::frontends::gui
