// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <vector>

#include "dsp/tick_types.h"
#include "dsp/transport.h"

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"

namespace zrythm::operations
{

/**
 * Sets the transport play state. Control; takes the requested state.
 */
inline const auto &
transport_set_play_state_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, { "transport", "set_play_state" },
    "Set the transport play state (rolling, pause requested, ...)",
    std::array<ParamSpec, 1>{ { { "state", "Requested play state" } } },
    [] (OperationContext &ctx, EnumParam<dsp::Transport::PlayState> state)
      -> OperationReport {
      auto * transport = ctx.environment ().transport ();
      if (transport == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable, "this session has no transport");
        }
      transport->setPlayState (state.value ());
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
    [] (
      OperationContext &ctx, TickParam<dsp::TimelineTick, 0.0, 1e12> ticks,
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
      transport->move_playhead (
        ticks.value ().asQuantity (), set_cue_point.value ());
      return ctx.applied ();
    });
  return operation;
}

/** The transport.* operations. */
std::vector<Operation>
make_transport_operations ();

} // namespace zrythm::operations
