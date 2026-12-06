// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "dsp/playhead.h"
#include "dsp/tick_types.h"
#include "utils/qt.h"

#include <QTimer>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::dsp
{
/**
 * @brief Publishes the position of a Playhead to QML.
 *
 * QML reads @ref ticks. A move of the playhead goes through set_ticks().
 */
class PlayheadQmlWrapper : public QObject
{
  Q_OBJECT
  Q_PROPERTY (double ticks READ ticks NOTIFY ticksChanged)
  QML_NAMED_ELEMENT (Playhead)
  QML_UNCREATABLE ("")

public:
  explicit PlayheadQmlWrapper (Playhead &playhead, QObject * parent = nullptr);

  double ticks () const;

  /**
   * @brief Moves the playhead to a position on the timeline and
   * publishes the new position to QML at once.
   *
   * @param ticks The position on the timeline to move the playhead to.
   */
  void set_ticks (TimelineTick ticks);

  Q_SIGNAL void ticksChanged ();

  auto &playhead () const { return playhead_; }

private:
  Q_SLOT void updateTicks ();

private:
  Playhead                       &playhead_;
  double                          last_ticks_ = 0.0;
  utils::QObjectUniquePtr<QTimer> timer_;
};

} // namespace zrythm::dsp
