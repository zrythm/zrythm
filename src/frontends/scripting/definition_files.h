// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <string>
#include <vector>

namespace zrythm::frontends::scripting
{

/** A definition file of the script surface: its name and its text. */
struct DefinitionFile
{
  std::string name;
  std::string text;
};

/**
 * @brief Gives the definition files of the builtin operations.
 *
 * @return Two files: the registry as JSON, named "operations.json",
 * and the TypeScript declarations of the script surface, named
 * "zrythm.d.ts".
 */
[[nodiscard]] std::vector<DefinitionFile>
make_definition_files ();

} // namespace zrythm::frontends::scripting
