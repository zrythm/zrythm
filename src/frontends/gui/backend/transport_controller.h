// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "bootstrap/recording_mode.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "structure/arrangement/tempo_object.h"
#include "structure/arrangement/time_signature_object.h"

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
 * Moves the playhead through the session's
 * transport.set_playhead_position operation: between the snap points
 * of a snap grid, or to a given position. A move between snap points
 * also sets the cue point to the new position. Starts and stops
 * playback through the transport.play and transport.pause operations.
 * Edits the tempo map through the tempo.set_base_bpm,
 * tempo.set_base_time_signature, tempo.set_tempo, tempo.set_curve and
 * tempo.set_time_signature operations.
 */
class TransportController : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("")
  QML_EXTENDED_NAMESPACE (zrythm::bootstrap)

public:
  /**
   * @param operation_dispatcher Dispatches the playhead moves, and the
   * play and pause requests. Its environment holds the transport whose
   * playhead moves.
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

  /**
   * @brief Moves the playhead to a position on the timeline.
   *
   * The cue point moves to the same position when @p setCuePoint is
   * true. A move that the operation refuses leaves the playhead where
   * it is; the refusal is logged.
   *
   * @param ticks The position on the timeline to move the playhead to.
   * @param setCuePoint Whether the cue point moves with the playhead.
   */
  Q_INVOKABLE void moveTo (double ticks, bool setCuePoint) [[clang::blocking]];

  /**
   * @brief Starts playback.
   *
   * A request that the operation refuses changes nothing; the
   * refusal is logged.
   */
  Q_INVOKABLE void play () [[clang::blocking]];

  /**
   * @brief Pauses playback.
   *
   * A request that the operation refuses changes nothing; the refusal
   * is logged.
   */
  Q_INVOKABLE void pause () [[clang::blocking]];

  /**
   * @brief Sets the base tempo of the tempo map.
   *
   * The base tempo holds from tick 0 up to the first tempo event. A
   * request that the operation refuses changes nothing; the refusal
   * is logged.
   *
   * @param bpm The tempo in beats per minute, from 1 to 1000.
   */
  Q_INVOKABLE void setBaseBpm (double bpm) [[clang::blocking]];

  /**
   * @brief Sets the base time signature of the tempo map.
   *
   * The base time signature holds from tick 0 up to the first time
   * signature event. A part equal to the current one keeps its value.
   * A request that the operation refuses changes nothing; the
   * refusal is logged.
   *
   * @param numerator The number of beats per bar, from 1 to 255.
   * @param denominator The note value of one beat, a power of two
   * from 1 to 128.
   */
  Q_INVOKABLE void
  setBaseTimeSignature (int numerator, int denominator) [[clang::blocking]];

  /**
   * @brief Sets the tempo of a tempo event.
   *
   * A request that the operation refuses changes nothing; the
   * refusal is logged.
   *
   * @param tempoEvent The tempo event.
   * @param bpm The tempo in beats per minute, from 1 to 1000.
   */
  Q_INVOKABLE void
  setTempo (structure::arrangement::TempoObject * tempoEvent, double bpm)
    [[clang::blocking]];

  /**
   * @brief Sets the curve from a tempo event to the next one.
   *
   * A request that the operation refuses changes nothing; the
   * refusal is logged.
   *
   * @param tempoEvent The tempo event.
   * @param curve The curve: Constant or Linear.
   */
  Q_INVOKABLE void setTempoCurve (
    structure::arrangement::TempoObject * tempoEvent,
    dsp::TempoEventWrapper::CurveType     curve) [[clang::blocking]];

  /**
   * @brief Sets the time signature of a time signature event.
   *
   * A part equal to the current one keeps its value. A request that
   * the operation refuses changes nothing; the refusal is logged.
   *
   * @param timeSignatureEvent The time signature event.
   * @param numerator The number of beats per bar, from 1 to 255.
   * @param denominator The note value of one beat, a power of two
   * from 1 to 128.
   */
  Q_INVOKABLE void setTimeSignature (
    structure::arrangement::TimeSignatureObject * timeSignatureEvent,
    int                                           numerator,
    int denominator) [[clang::blocking]];

private:
  operations::OperationDispatcher &operation_dispatcher_;
  dsp::SnapGrid                   &snap_grid_;
};

} // namespace zrythm::frontends::gui
