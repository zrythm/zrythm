// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "operations/app_operations.h"

namespace zrythm::operations
{

std::vector<Operation>
make_app_operations ()
{
  return {
    Operation{ app_log_operation () },
    Operation{ app_notify_operation () },
    Operation{ app_check_script_operation () },
    Operation{ app_run_script_operation () },
    Operation{ app_quit_operation () },
  };
}

} // namespace zrythm::operations
