// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "operations/operation_registry.h"
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

/**
 * @brief Describes the operations of a registry as plain data.
 *
 * @param registry The registry whose operations are described.
 *
 * @return An object with one member "operations": an array with one
 * object per operation, in registration order. An operation object
 * holds "id", "kind", "summary", "result", "requires_expected_revision"
 * and "parameters". "result" holds the "description" of what an applied
 * report returns. A parameter object holds "name", "required" and
 * "schema", the JSON schema of its values with their description.
 */
[[nodiscard]] nlohmann::json
dump_registry (const OperationRegistry &registry);

} // namespace zrythm::operations
