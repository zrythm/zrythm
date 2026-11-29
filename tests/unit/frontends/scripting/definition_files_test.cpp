// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <filesystem>
#include <string>

#include "frontends/scripting/definition_files.h"
#include "frontends/scripting/typescript_definitions.h"
#include "utils/io_utils.h"
#include "utils/qt.h"
#include "utils/utf8_string.h"

#include "operations/builtin_operations.h"
#include "operations/operation_registry.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::frontends::scripting
{

// The files are the registry as JSON and the declarations of the
// script surface
TEST (DefinitionFilesTest, GivesTheRegistryAsJsonAndTheDeclarations)
{
  const auto files = make_definition_files ();
  ASSERT_EQ (files.size (), 2u);
  EXPECT_EQ (files.at (0).name, "operations.json");
  EXPECT_EQ (files.at (1).name, "zrythm.d.ts");

  operations::OperationRegistry registry;
  operations::register_builtin_operations (registry);
  const auto dump = nlohmann::json::parse (files.at (0).text);
  EXPECT_EQ (dump.at ("operations").size (), registry.operations ().size ());
  EXPECT_EQ (files.at (1).text, make_typescript_definitions (dump));
  // Each file ends with exactly one line break
  for (const auto &file : files)
    {
      EXPECT_TRUE (file.text.ends_with ('\n')) << file.name;
      EXPECT_FALSE (file.text.ends_with ("\n\n")) << file.name;
    }
}

// The definition files of the source tree are the ones the operation
// registry produces
TEST (DefinitionFilesTest, CommittedFilesMatchTheRegistry)
{
  const auto committed_dir =
    utils::Utf8String::from_utf8_encoded_string (ZRYTHM_SCRIPTING_DIR).to_path ();
  for (const auto &file : make_definition_files ())
    {
      const auto path =
        committed_dir
        / utils::Utf8String::from_utf8_encoded_string (file.name).to_path ();
      auto committed =
        utils::to_std_string (utils::io::read_file_contents (path));
      // a checkout with CRLF line breaks turns each line break into CR LF
      std::erase (committed, '\r');
      EXPECT_EQ (committed, file.text)
        << file.name << " differs from what the operation registry produces.\n"
        << "Run: zrythm-operation-dump " << ZRYTHM_SCRIPTING_DIR << '\n';
    }
}

} // namespace zrythm::frontends::scripting
