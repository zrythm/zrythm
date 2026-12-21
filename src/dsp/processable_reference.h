// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "utils/uuid_reference.h"

namespace zrythm::dsp::graph
{
class IProcessable;
}

namespace zrythm::dsp
{

/**
 * @brief Returns a reference on @p processable in the registry that holds
 * it.
 *
 * While the reference lives, the registry keeps @p processable.
 *
 * @pre The calling thread is the thread of the registry of @p
 * processable.
 *
 * @throw std::runtime_error When @p processable is not a registered
 * object.
 */
[[nodiscard]] utils::UuidReference
acquire_processable_reference (graph::IProcessable &processable);

}
