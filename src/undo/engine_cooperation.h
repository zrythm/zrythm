// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "undo/undo_stack.h"

namespace zrythm::dsp
{
class AudioEngine;
}

namespace zrythm::undo
{

/**
 * @brief Makes the engine cooperation requester of an undo stack over
 * @p engine.
 *
 * The requester runs an action with the cooperation its requirement
 * asks for: with processing paused, with a processing graph rebuild
 * after the action, or with both. An action that needs no cooperation
 * runs as it is. When an offline render owns processing, the engine
 * drops the action, with a warning.
 */
[[nodiscard]] UndoStack::EngineCooperationRequester
make_engine_cooperation_requester (dsp::AudioEngine &engine);

} // namespace zrythm::undo
