// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <utility>

#include "dsp/engine.h"
#include "undo/engine_cooperation.h"
#include "utils/inplace_function.h"
#include "utils/logger.h"

namespace zrythm::undo
{

UndoStack::EngineCooperationRequester
make_engine_cooperation_requester (dsp::AudioEngine &engine)
{
  return
    [&engine] (
      utils::InplaceCallback               action,
      commands::Command::EngineRequirement requirement) {
      switch (requirement)
        {
        case commands::Command::EngineRequirement::PauseProcessing:
          engine.with_paused_processing (std::move (action));
          break;
        case commands::Command::EngineRequirement::RebuildGraph:
          engine.run_then_rebuild_graph (std::move (action));
          break;
        case commands::Command::EngineRequirement::PauseProcessingAndRebuildGraph:
          // The graph is published in the pause. The first cycle after
          // the resume installs it
          engine.with_paused_processing ([&engine, &action] () {
            action ();
            engine.graph_dispatcher ().rebuild_graph ();
          });
          break;
        case commands::Command::EngineRequirement::None:
          action ();
          break;
        default:
          z_critical (
            "unknown engine requirement {}; the action was dropped",
            std::to_underlying (requirement));
          break;
        }
    };
}

} // namespace zrythm::undo
