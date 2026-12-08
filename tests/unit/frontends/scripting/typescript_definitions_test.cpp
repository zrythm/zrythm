// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <string>
#include <string_view>
#include <utility>

#include "frontends/scripting/typescript_definitions.h"

#include "operations/builtin_operations.h"
#include "operations/operation_registry.h"
#include "operations/registry_dump.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::frontends::scripting
{

namespace
{

/** The description of a parameter, as a registry dump holds it. */
nlohmann::json
described_parameter (std::string name, bool required, nlohmann::json schema)
{
  return {
    { "name",     std::move (name)   },
    { "required", required           },
    { "schema",   std::move (schema) },
  };
}

/** The description of an operation, as a registry dump holds it. */
nlohmann::json
described_operation (
  std::string    id,
  std::string    kind,
  bool           requires_expected_revision,
  std::string    summary,
  nlohmann::json parameters)
{
  return {
    { "id",                         std::move (id)             },
    { "kind",                       std::move (kind)           },
    { "summary",                    std::move (summary)        },
    { "requires_expected_revision", requires_expected_revision },
    { "parameters",                 std::move (parameters)     },
  };
}

/**
 * A registry dump that holds @p operations.
 *
 * Build @p operations with nlohmann::json::array(): a braced list with
 * one element that is a json object names that object itself on MSVC.
 */
nlohmann::json
dump_of (nlohmann::json operations)
{
  return {
    { "operations", std::move (operations) }
  };
}

/** The dump of track.set_name, an edit that requires the revision. */
nlohmann::json
track_set_name_dump ()
{
  return dump_of (
    nlohmann::json::array (
      {
        described_operation (
          "track.set_name", "edit", true, "Rename a track",
          nlohmann::json::array (
            { described_parameter (
                "track", true,
                            { { "type", "string" },
                  { "format", "uuid" },
                  { "description", "UUID of the track to rename" } }),
                            described_parameter (
                "new_name", true,
                            { { "type", "string" },
                  { "minLength", 1 },
                  { "maxLength", 128 },
                  { "description", "New track name\n(1 to 128 bytes)" } }) }
             ))
  }));
}

/** Checks that @p text holds @p part. Prints @p text when it does not. */
void
expect_holds (const std::string &text, std::string_view part)
{
  EXPECT_NE (text.find (part), std::string::npos) << text;
}

} // namespace

// The arguments of an operation form one interface, with the
// description of each parameter as a doc comment
TEST (TypeScriptDefinitionsTest, DeclaresTheArgumentsOfAnOperation)
{
  const auto text = make_typescript_definitions (track_set_name_dump ());
  expect_holds (text, R"ts(/** The arguments of `track.set_name`. */
interface ZrythmTrackSetNameArgs {
  /** UUID of the track to rename */
  track: string;
  /** New track name (1 to 128 bytes) */
  new_name: string;
}

)ts");
}

// An edit takes its arguments and the expected revision
TEST (TypeScriptDefinitionsTest, DeclaresTheMethodOfAnEdit)
{
  const auto text = make_typescript_definitions (track_set_name_dump ());
  expect_holds (text, R"ts(  track: {
    /** Rename a track. Kind: edit. */
    set_name (args: ZrythmTrackSetNameArgs, expectedRevision: number): ZrythmOperationReport;
  };
)ts");
}

// An operation without parameters has no interface for arguments, and
// its method takes the expected revision alone
TEST (TypeScriptDefinitionsTest, DeclaresTheMethodOfAnOperationWithoutParameters)
{
  const auto text = make_typescript_definitions (dump_of (
    nlohmann::json::array (
      { described_operation (
        "history.undo", "control", true, "Undo the last edit.",
        nlohmann::json::array ()) })));
  expect_holds (text, R"ts(  history: {
    /** Undo the last edit. Kind: control. */
    undo (expectedRevision: number): ZrythmOperationReport;
  };
)ts");
  EXPECT_EQ (text.find ("Args"), std::string::npos) << text;
}

// A query takes no expected revision, and its optional arguments are
// optional; a parameter without a description gets no doc comment
TEST (TypeScriptDefinitionsTest, DeclaresTheMethodOfAQueryWithOptionalArguments)
{
  const auto text = make_typescript_definitions (dump_of (
    nlohmann::json::array (
      {
        described_operation (
          "track.list", "query", false, "List the project's tracks",
          nlohmann::json::array (
            { described_parameter (
                "limit", false,
                            { { "type", "integer" },
                  { "default", 1000 },
                  { "description", "Maximum number of tracks to return" } }),
                            described_parameter (
                "cursor", false,
                            { { "type", "string" }, { "maxLength", 512 } }) }
             ))
  })));
  expect_holds (text, R"ts(interface ZrythmTrackListArgs {
  /** Maximum number of tracks to return */
  limit?: number;
  cursor?: string;
}

)ts");
  expect_holds (text, R"ts(    /** List the project's tracks. Kind: query. */
    list (args?: ZrythmTrackListArgs): ZrythmOperationReport;
)ts");
}

// An edit whose parameters are all optional takes the expected
// revision after args, and args allows undefined
TEST (TypeScriptDefinitionsTest, DeclaresAnEditWithOptionalArguments)
{
  const auto text = make_typescript_definitions (dump_of (
    nlohmann::json::array (
      {
        described_operation (
          "track.set_color", "edit", true, "Set the color of a track",
          nlohmann::json::array (
            { described_parameter (
              "color", false,
                            { { "type", "string" },
                { "description", "New color as a hex string" } }) }
             ))
  })));
  expect_holds (text, R"ts(    /** Set the color of a track. Kind: edit. */
    set_color (args: ZrythmTrackSetColorArgs | undefined, expectedRevision: number): ZrythmOperationReport;
)ts");
}

// Each schema type has its TypeScript type, a list of types and an
// enumeration become unions, an array takes the type of its items, an
// object takes an inline type of its properties and anyOf a union of the
// distinct types of its branches
TEST (TypeScriptDefinitionsTest, TypesTheValuesOfEachSchema)
{
  const auto text = make_typescript_definitions (dump_of (
    nlohmann::json::array (
      {
        described_operation (
          "demo.values", "control", false, "Show the types",
          nlohmann::json::array (
            { described_parameter ("name", false, { { "type", "string" } }),
                            described_parameter ("count", false, { { "type", "integer" } }),
                            described_parameter ("gain", false, { { "type", "number" } }),
                            described_parameter ("on", false, { { "type", "boolean" } }),
                            described_parameter (
                "items", false,
                            { { "type", "array" }, { "items", { { "type", "string" } } } }),
                            described_parameter (
                "tags", false,
                            { { "type", "array" },
                  { "items", { { "type", { "string", "null" } } } } }),
                            described_parameter (
                "maybe", false, { { "type", { "string", "null" } } }),
                            described_parameter ("selection", false, { { "type", "null" } }),
                            described_parameter ("anything", false, nlohmann::json::object ()),
                            described_parameter (
                "timebase", true,
                            { { "type", "string" }, { "enum", { "Musical", "Absolute" } } }),
                            described_parameter (
                "notes", true,
                            { { "type", "array" },
                  { "items",
                    { { "type", "object" },
                      { "properties",
                        { { "pitch", { { "type", "integer" } } },
                          { "velocity", { { "type", "integer" } } } } },
                      { "required", { "pitch" } } } } }),
                            described_parameter (
                "owner", true,
                            { { "anyOf",
                    nlohmann::json::array (
                      {
                        nlohmann::json{ { "type", "string" }, { "format", "uuid" } },
                        nlohmann::json{ { "type", "string" }, { "format", "uuid" } },
                      }) } }),
                            described_parameter (
                "target", false,
                            { { "anyOf",
                    nlohmann::json::array (
                      {
                        nlohmann::json{ { "type", "string" } },
                        nlohmann::json{ { "type", "integer" } },
                      }) } }) }
             ))
  })));
  expect_holds (text, R"ts(interface ZrythmDemoValuesArgs {
  name?: string;
  count?: number;
  gain?: number;
  on?: boolean;
  items?: string[];
  tags?: (string | null)[];
  maybe?: string | null;
  selection?: null;
  anything?: unknown;
  timebase: "Musical" | "Absolute";
  notes: { pitch: number; velocity?: number }[];
  owner: string;
  target?: string | number;
}
)ts");
}

// The groups come in alphabetical order with a blank line between them,
// and the methods of a group come in registration order
TEST (TypeScriptDefinitionsTest, OrdersTheGroupsAndTheirMethods)
{
  const auto text = make_typescript_definitions (dump_of (
    nlohmann::json::array (
      {
        described_operation (
          "track.set_name", "edit", true, "Rename a track",
          nlohmann::json::array (
            { described_parameter ("track",   true, { { "type", "string" } }) }
             )),
        described_operation (
          "app.log", "control", false, "Write a message to the log",
          nlohmann::json::array (
            { described_parameter ("message", true, { { "type", "string" } }) }
             )),
        described_operation (
          "track.list", "query", false, "List the project's tracks",
          nlohmann::json::array ())
  })));
  const auto set_name = text.find ("\n    set_name (");
  const auto log = text.find ("\n    log (");
  const auto list = text.find ("\n    list (");
  ASSERT_NE (set_name, std::string::npos) << text;
  ASSERT_NE (log, std::string::npos) << text;
  ASSERT_NE (list, std::string::npos) << text;
  EXPECT_LT (log, set_name) << text;
  EXPECT_LT (set_name, list) << text;
  expect_holds (text, "  };\n\n  track: {\n");
}

// The file starts with its license, declares the report, the global
// object and the method call
TEST (TypeScriptDefinitionsTest, DeclaresTheReportTheGlobalObjectAndCall)
{
  const auto text =
    make_typescript_definitions (dump_of (nlohmann::json::array ()));
  // The tags are split over two literals, so that REUSE reads no
  // license in this file
  EXPECT_TRUE (text.starts_with (
    "// SPDX-FileCopyright"
    "Text: © 2026 Alexandros Theodotou "
    "<alex@zrythm.org>\n// SPDX-License-"
    "Identifier: LicenseRef-ZrythmLicense\n"))
    << text;
  expect_holds (text, "interface ZrythmOperationReport {\n");
  expect_holds (text, "interface ZrythmJob {\n");
  expect_holds (text, "  job?: ZrythmJob;\n");
  expect_holds (text, "declare const zrythm: {\n");
  EXPECT_TRUE (text.ends_with (R"ts(  call (
    id: string,
    args?: Record<string, unknown>,
    expectedRevision?: number
  ): ZrythmOperationReport;
};
)ts"))
    << text;
}

// The same dump always gives the same text
TEST (TypeScriptDefinitionsTest, GivesTheSameTextForTheSameDump)
{
  const auto dump = track_set_name_dump ();
  EXPECT_EQ (
    make_typescript_definitions (dump), make_typescript_definitions (dump));
}

// Every builtin operation is a method inside the object of its group
TEST (TypeScriptDefinitionsTest, DeclaresEveryBuiltinOperationAsAMethod)
{
  operations::OperationRegistry registry;
  operations::register_builtin_operations (registry);
  const auto text =
    make_typescript_definitions (operations::dump_registry (registry));
  for (const auto &operation : registry.operations ())
    {
      const auto id = operation.id ().to_string ();
      const auto group_start =
        text.find ("\n  " + std::string (operation.id ().group) + ": {\n");
      ASSERT_NE (group_start, std::string::npos) << id << '\n' << text;
      const auto group_end = text.find ("\n  };\n", group_start);
      const auto method = text.find (
        "\n    " + std::string (operation.id ().function) + " (", group_start);
      EXPECT_TRUE (method < group_end) << id << '\n' << text;
    }
}

} // namespace zrythm::frontends::scripting
