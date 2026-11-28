// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "operations/operation.h"
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

/**
 * Renders @p report as the plain object that peers receive: status,
 * message, refusal_kind, result, command_texts, affected_objects,
 * revision_before and revision_after.
 *
 * message, refusal_kind and result appear only when they carry
 * information: a non-empty message, a refusal, a non-null result.
 */
[[nodiscard]] nlohmann::json
report_to_json (const OperationReport &report);

} // namespace zrythm::operations
