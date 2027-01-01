// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <vector>

#include "dsp/tick_types.h"
#include "dsp/transport.h"

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"

namespace zrythm::operations
{

/**
 * Starts playback through Transport::request_roll: with the count-in of
 * the settings, and from the start of the recording preroll while
 * recording is armed. Control; pushes no command.
 */
inline const auto &
transport_play_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, { "transport", "play" }, "Start playback",
    std::array<ParamSpec, 0>{}, "Returns nothing.",
    [] (OperationContext &ctx) -> OperationReport {
      auto * transport = ctx.environment ().transport ();
      if (transport == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable, "this session has no transport");
        }
      transport->request_roll ();
      return ctx.applied ();
    });
  return operation;
}

/**
 * Pauses playback through Transport::request_pause: the playhead moves
 * back to the cue point when the return-to-cue setting is on. Control;
 * pushes no command.
 */
inline const auto &
transport_pause_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, { "transport", "pause" }, "Pause playback",
    std::array<ParamSpec, 0>{}, "Returns nothing.",
    [] (OperationContext &ctx) -> OperationReport {
      auto * transport = ctx.environment ().transport ();
      if (transport == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable, "this session has no transport");
        }
      transport->request_pause ();
      return ctx.applied ();
    });
  return operation;
}

/**
 * Moves the playhead to a position in ticks. Control; takes the
 * position and whether the cue point moves with it. Refuses while the
 * transport records.
 */
inline const auto &
transport_set_playhead_position_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control,
    OperationId{
      "transport", "set_playhead_position"
  },
    "Move the playhead to a position in ticks",
    std::array<ParamSpec, 2>{
      { { "ticks", "Target position in ticks; 960 ticks per quarter note" },
        { "set_cue_point", "Whether the cue point moves with the playhead" } } },
    "Returns nothing.",
    [] (
      OperationContext &ctx, TickParam<dsp::TimelineTick, 0.0, kMaxTicks> ticks,
      BoolParam set_cue_point) -> OperationReport {
      auto * transport = ctx.environment ().transport ();
      if (transport == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable, "this session has no transport");
        }
      if (!transport->can_user_move_playhead ())
        {
          return ctx.refused (
            utils::RefusalKind::InvalidState, "the transport is recording");
        }
      transport->move_playhead (ticks.value (), set_cue_point.value ());
      return ctx.applied ();
    });
  return operation;
}

/** The transport.* operations. */
std::vector<Operation>
make_transport_operations ();

} // namespace zrythm::operations
