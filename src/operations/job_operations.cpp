// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "operations/job_operations.h"

namespace zrythm::operations
{

std::vector<Operation>
make_job_operations ()
{
  return {
    Operation{ job_get_operation () },
    Operation{ job_list_operation () },
  };
}

} // namespace zrythm::operations
