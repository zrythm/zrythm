// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>

#include "utils/utf8_string.h"

/**
 * @addtogroup bootstrap
 *
 * @{
 */

namespace zrythm::bootstrap
{

/**
 * @brief Checks that the data required at startup exists in the
 * installation being executed, resolving each location the same way
 * startup does.
 *
 * @return An error describing the first failed check, or success.
 */
[[nodiscard]] std::expected<void, utils::Utf8String>
verify_installation ();

} // namespace zrythm::bootstrap

/**
 * @}
 */
