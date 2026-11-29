// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "frontends/scripting/definition_files.h"
#include "frontends/scripting/typescript_definitions.h"

#include "operations/builtin_operations.h"
#include "operations/registry_dump.h"

namespace zrythm::frontends::scripting
{

namespace
{

/** The file that holds the registry as JSON. */
constexpr auto kRegistryFile = "operations.json";

/** The file that holds the TypeScript declarations. */
constexpr auto kDefinitionsFile = "zrythm.d.ts";

} // namespace

std::vector<DefinitionFile>
make_definition_files ()
{
  operations::OperationRegistry registry;
  operations::register_builtin_operations (registry);
  const auto dump = operations::dump_registry (registry);
  return {
    DefinitionFile{ .name = kRegistryFile,   .text = dump.dump (2) + "\n"               },
    DefinitionFile{
                   .name = kDefinitionsFile, .text = make_typescript_definitions (dump) },
  };
}

} // namespace zrythm::frontends::scripting
