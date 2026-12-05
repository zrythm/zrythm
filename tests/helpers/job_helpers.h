// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <string>

#include <QDeadlineTimer>
#include <QTest>

#include "helpers/qt_helpers.h"

#include "operations/job.h"

namespace zrythm::test_helpers
{

/**
 * @brief Waits until the job with the id @p id of @p jobs ended.
 *
 * Uses QTest::qWaitFor() so the event loop keeps running: a job ends
 * on a turn of the event loop.
 *
 * @param jobs The tracker that holds the job.
 * @param id The id of the job.
 * @param timeout Maximum time to wait.
 * @return true if the job ended, false if it did not end in time.
 */
inline bool
wait_for_job_end (
  const operations::JobTracker &jobs,
  const std::string            &id,
  QDeadlineTimer                timeout = QDeadlineTimer (kFutureWaitTimeout))
{
  return QTest::qWaitFor (
    [&] {
      const auto job = jobs.find (id);
      return job.has_value () && job->ended ();
    },
    timeout);
}

} // namespace zrythm::test_helpers
