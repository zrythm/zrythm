// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "operations/selection_operations.h"

namespace zrythm::operations
{

std::vector<Operation>
make_selection_operations ()
{
  return {
    Operation{ selection_get_operation () },
  };
}

} // namespace zrythm::operations
