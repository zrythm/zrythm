// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "operations/plugin_operations.h"

namespace zrythm::operations
{

std::vector<Operation>
make_plugin_operations ()
{
  return {
    Operation{ plugin_list_operation () },
  };
}

} // namespace zrythm::operations
