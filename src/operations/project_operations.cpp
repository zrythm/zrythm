// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "operations/project_operations.h"

namespace zrythm::operations
{

std::vector<Operation>
make_project_operations ()
{
  return {
    Operation{ project_save_operation () },
    Operation{ project_save_as_operation () },
    Operation{ project_load_operation () },
  };
}

} // namespace zrythm::operations
