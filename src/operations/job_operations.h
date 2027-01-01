// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/operation_report_json.h"
#include "operations/pagination.h"
#include "operations/param_types.h"
#include <fmt/format.h>

namespace zrythm::operations
{

/** The id of job.get. */
inline constexpr OperationId kJobGetId{ "job", "get" };

/** The id of job.list. */
inline constexpr OperationId kJobListId{ "job", "list" };

/**
 * Returns the report of the call that started a job, as it is now.
 * Query; takes the UUID of the job.
 *
 * The result is the report of the call: applied while the job runs
 * and after it succeeded, with the data the call returned. After the
 * job failed, the result is an error report with the error as the
 * message; after it was canceled, an error report that says so. The
 * report of job.get carries the job in its current state. Refuses
 * with NotFound when the session holds no job with the UUID: the job
 * never existed, or the session dropped it after it ended.
 */
inline const auto &
job_get_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query, kJobGetId,
    "Return the report of the call that started a job, as it is now",
    std::array<ParamSpec, 1>{ { { "id", "UUID of the job" } } },
    "Returns the report of the call that started the job: `status` is "
    "`\"applied\"` while the job runs and after it succeeded, and "
    "`\"error\"` after the job failed or was canceled; `message` holds "
    "the reason after the job failed or was canceled; `result` holds "
    "the result of the call when it has one; `command_texts` lists "
    "the command texts; `affected_objects` lists the changed objects "
    "with `uuid` and `kind`; `revision_before` and `revision_after` "
    "are the revisions; and `job` holds the job's `id`, `kind`, "
    "`state` and, after failure, `error`.",
    [] (OperationContext &ctx, UuidParam id) -> OperationReport {
      const auto started =
        ctx.environment ().jobs ().report_of (id.uuid_string ());
      if (!started.has_value ())
        {
          return ctx.refused (
            utils::RefusalKind::NotFound,
            fmt::format ("no job with UUID {}", id.uuid_string ()));
        }
      auto report = ctx.applied (report_to_json (*started));
      report.job = started->job;
      return report;
    });
  return operation;
}

/**
 * Lists the jobs of the session. Query; takes an optional page limit
 * and an opaque cursor from a previous response's next_cursor.
 * Returns one page of jobs (id, kind, state and, for a failed job,
 * error) in start order, with the total job count and the cursor to
 * the next page. revision_changed states whether the jobs changed
 * since the cursor was made.
 */
inline const auto &
job_list_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query, kJobListId, "List the jobs of the session",
    std::array<ParamSpec, 2>{
      { { "limit", "Maximum number of jobs to return" },
       { "cursor",
          "Opaque pagination cursor from a previous response's next_cursor" } }
  },
    "Returns one page of jobs: `items` holds one object per job with "
    "`id`, `kind` and `state`, and `error` after the job failed; "
    "`total_count` is the number of jobs; `next_cursor` is the cursor "
    "of the next page, or null on the last page; `revision_changed` "
    "states whether the jobs changed since the cursor was made.",
    [] (OperationContext &ctx, LimitParam limit, CursorParam cursor)
      -> OperationReport {
      const auto &jobs = ctx.environment ().jobs ();
      PageBuilder page (limit, cursor, jobs.revision ());
      for (const auto &entry : jobs.jobs ())
        {
          page.consider (entry.ordinal, entry.job.id, [&entry] {
            return job_to_json (entry.job);
          });
        }
      return ctx.applied (
        page.finish (static_cast<std::uint64_t> (jobs.job_count ())));
    });
  return operation;
}

/** The job.* operations. */
std::vector<Operation>
make_job_operations ();

} // namespace zrythm::operations
