// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <string_view>

#include "dsp/snap_grid.h"
#include "dsp/tick_types.h"
#include "dsp/transport.h"
#include "frontends/gui/backend/transport_controller.h"
#include "utils/logger.h"
#include "utils/units.h"

#include "operations/arranger_object_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/transport_operations.h"

namespace zrythm::frontends::gui
{

namespace
{

/** Time after passing a snap point during which a backward move goes to
 * the point before it. */
constexpr auto REPEATED_BACKWARD_MS = au::milli (units::seconds) (240);

/** Logs the message of a request that did not apply. */
void
log_failed (std::string_view what, const operations::OperationReport &report)
{
  if (!report.applied ())
    {
      z_warning ("{} failed: {}", what, report.message);
    }
}

} // namespace

TransportController::TransportController (
  operations::OperationDispatcher &operation_dispatcher,
  dsp::SnapGrid                   &snap_grid,
  QObject *                        parent)
    : QObject (parent), operation_dispatcher_ (operation_dispatcher),
      snap_grid_ (snap_grid)
{
}

void
TransportController::moveBackward ()
{
  auto * transport = operation_dispatcher_.environment ().transport ();
  if (transport == nullptr)
    {
      z_warning ("Moving the playhead backward needs a transport");
      return;
    }

  const auto &playhead = transport->playhead ()->playhead ();
  const auto &tempo_map = playhead.get_tempo_map ();

  auto       pos_ticks = dsp::TimelineTick{ units::ticks (
    snap_grid_.prevSnapPoint (playhead.position_ticks ().asDouble ())) };
  const auto pos_frames = tempo_map.tick_to_samples_rounded (pos_ticks);

  // Go back one more point when the previous snap point is after the
  // start of the timeline and is at the playhead, or, while rolling,
  // the playhead passed it less than REPEATED_BACKWARD_MS ago
  const auto playhead_ticks = playhead.position_ticks ();
  const auto playhead_frames =
    tempo_map.tick_to_samples_rounded (playhead_ticks);

  if (
    pos_frames > units::samples (0)
    && (pos_frames == playhead_frames
        || (transport->isRolling ()
            && (tempo_map.tick_to_seconds (playhead_ticks)
                - tempo_map.tick_to_seconds (pos_ticks))
                 < REPEATED_BACKWARD_MS)))
    {
      pos_ticks = dsp::TimelineTick{ units::ticks (snap_grid_.prevSnapPoint (
        (pos_ticks - dsp::TimelineTick{ units::ticks (1.0) }).asDouble ())) };
    }

  log_failed (
    "Moving the playhead",
    operation_dispatcher_.invoke (
      operations::transport_set_playhead_position_operation (), pos_ticks, true));
}

void
TransportController::moveForward ()
{
  auto * transport = operation_dispatcher_.environment ().transport ();
  if (transport == nullptr)
    {
      z_warning ("Moving the playhead forward needs a transport");
      return;
    }

  const auto &playhead = transport->playhead ()->playhead ();
  const auto  pos_ticks = dsp::TimelineTick{ units::ticks (
    snap_grid_.nextSnapPoint (playhead.position_ticks ().asDouble ())) };
  log_failed (
    "Moving the playhead",
    operation_dispatcher_.invoke (
      operations::transport_set_playhead_position_operation (), pos_ticks, true));
}

void
TransportController::moveTo (double ticks, bool setCuePoint)
{
  log_failed (
    "Moving the playhead",
    operation_dispatcher_.invoke (
      operations::transport_set_playhead_position_operation (),
      dsp::TimelineTick{ units::ticks (ticks) }, setCuePoint));
}

void
TransportController::play ()
{
  log_failed (
    "Playing",
    operation_dispatcher_.invoke (operations::transport_play_operation ()));
}

void
TransportController::pause ()
{
  log_failed (
    "Pausing",
    operation_dispatcher_.invoke (operations::transport_pause_operation ()));
}

void
TransportController::setBaseBpm (double bpm)
{
  log_failed (
    "Setting the base tempo",
    operation_dispatcher_.invoke (
      operations::tempo_set_base_bpm_operation (), bpm));
}

void
TransportController::setBaseTimeSignature (int numerator, int denominator)
{
  log_failed (
    "Setting the base time signature",
    operation_dispatcher_.invoke (
      operations::tempo_set_base_time_signature_operation (), numerator,
      denominator));
}

void
TransportController::setTempo (
  structure::arrangement::TempoObject * tempoEvent,
  double                                bpm)
{
  log_failed (
    "Setting the tempo",
    operation_dispatcher_.invoke (
      operations::tempo_set_tempo_operation (), tempoEvent, bpm));
}

void
TransportController::setTempoCurve (
  structure::arrangement::TempoObject * tempoEvent,
  dsp::TempoEventWrapper::CurveType     curve)
{
  log_failed (
    "Setting the tempo curve",
    operation_dispatcher_.invoke (
      operations::tempo_set_curve_operation (), tempoEvent, curve));
}

void
TransportController::setTimeSignature (
  structure::arrangement::TimeSignatureObject * timeSignatureEvent,
  int                                           numerator,
  int                                           denominator)
{
  log_failed (
    "Setting the time signature",
    operation_dispatcher_.invoke (
      operations::tempo_set_time_signature_operation (), timeSignatureEvent,
      numerator, denominator));
}

} // namespace zrythm::frontends::gui
