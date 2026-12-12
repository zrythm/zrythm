// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "operations/clipboard_operations.h"

namespace zrythm::operations
{

std::vector<Operation>
make_clipboard_operations ()
{
  return {
    Operation{ clipboard_get_operation () },
  };
}

} // namespace zrythm::operations
