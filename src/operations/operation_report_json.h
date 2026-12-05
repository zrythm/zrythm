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
 * revision_before and revision_after. A report of a call that started
 * asynchronous work also carries job.
 *
 * message, refusal_kind, result and job appear only when they carry
 * information: a non-empty message, a refusal, a non-null result, a
 * job.
 */
[[nodiscard]] nlohmann::json
report_to_json (const OperationReport &report);

/**
 * Renders @p job as the plain object that peers receive: id, kind,
 * state and, for a failed job, error.
 */
[[nodiscard]] nlohmann::json
job_to_json (const Job &job);

} // namespace zrythm::operations
