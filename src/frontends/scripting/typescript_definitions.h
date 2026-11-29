// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace zrythm::frontends::scripting
{

/**
 * @brief Gives the TypeScript declarations of the script surface that
 * a registry dump describes.
 *
 * @param registry_dump The JSON of operations::dump_registry().
 *
 * @return The text of a declaration file: the global object `zrythm`
 * with one method per operation, and `zrythm.call`. A method of an
 * operation with parameters takes `args`, and a method of an operation
 * that requires the expected revision takes `expectedRevision` after
 * it. `args` is optional when every parameter is optional and no
 * expected revision follows; when one follows, `undefined` is also
 * allowed in its place. Every method returns the operation report.
 */
[[nodiscard]] std::string
make_typescript_definitions (const nlohmann::json &registry_dump);

} // namespace zrythm::frontends::scripting
