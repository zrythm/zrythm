// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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
  nlohmann::json parameters,
  std::string    result = "Returns nothing.")
{
  return {
    { "id",                         std::move (id)                            },
    { "kind",                       std::move (kind)                          },
    { "summary",                    std::move (summary)                       },
    { "result",                     { { "description", std::move (result) } } },
    { "requires_expected_revision", requires_expected_revision                },
    { "parameters",                 std::move (parameters)                    },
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

/** The dump of an operation with one parameter @p name of the schema
 * @p schema. */
nlohmann::json
dump_of_parameter (std::string name, nlohmann::json schema)
{
  return dump_of (
    nlohmann::json::array (
      { described_operation (
        "track.set_gains", "edit", true, "Set the gains",
        nlohmann::json::array (
          { described_parameter (
            std::move (name), true, std::move (schema)) })) }));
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

/** The schema of a value of @p type, described as @p description. */
nlohmann::json
described (std::string type, std::string description)
{
  auto schema = nlohmann::json::object ();
  schema["type"] = std::move (type);
  schema["description"] = std::move (description);
  return schema;
}

/**
 * The schema of an object with @p properties, each a name and its
 * schema, and with @p required properties.
 */
nlohmann::json
object_schema (
  std::vector<std::pair<std::string, nlohmann::json>> properties,
  std::vector<std::string>                            required = {})
{
  auto schema = nlohmann::json::object ();
  schema["type"] = "object";
  schema["properties"] = nlohmann::json::object ();
  for (auto &[name, property] : properties)
    {
      schema["properties"][std::move (name)] = std::move (property);
    }
  schema["required"] = std::move (required);
  return schema;
}

/**
 * The schema of one branch of a union of objects whose required "kind"
 * property has the schema @p kind_schema. @p extra are the other
 * properties of the branch.
 */
nlohmann::json
branch_with_kind (
  nlohmann::json                                      kind_schema,
  std::vector<std::pair<std::string, nlohmann::json>> extra = {})
{
  extra.emplace_back ("kind", std::move (kind_schema));
  return object_schema (std::move (extra), { "kind" });
}

/**
 * The schema of one branch of a union of objects, told by the value @p
 * kind of its required "kind" property. @p extra are the other
 * properties of the branch.
 */
nlohmann::json
kind_branch (
  std::string                                         kind,
  std::vector<std::pair<std::string, nlohmann::json>> extra = {})
{
  auto kind_schema = nlohmann::json::object ();
  kind_schema["type"] = "string";
  kind_schema["enum"] = nlohmann::json::array ({ kind });
  return branch_with_kind (std::move (kind_schema), std::move (extra));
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
    /**
     * Rename a track. Kind: edit.
     *
     * Returns nothing.
     */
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
    /**
     * Undo the last edit. Kind: control.
     *
     * Returns nothing.
     */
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
  expect_holds (text, R"ts(    /**
     * List the project's tracks. Kind: query.
     *
     * Returns nothing.
     */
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
  expect_holds (text, R"ts(    /**
     * Set the color of a track. Kind: edit.
     *
     * Returns nothing.
     */
    set_color (args: ZrythmTrackSetColorArgs | undefined, expectedRevision: number): ZrythmOperationReport;
)ts");
}

// The description of the result is the second paragraph of the doc
// comment of the method, wrapped to the width of the file
TEST (TypeScriptDefinitionsTest, DeclaresTheResultOfTheOperation)
{
  const auto text = make_typescript_definitions (dump_of (
    nlohmann::json::array (
      { described_operation (
        "track.list", "query", false, "List the project's tracks",
        nlohmann::json::array (),
        "Returns one page of tracks: `items` holds one object per track "
        "with `uuid` and `name`; `total_count` is the number of tracks.") })));
  expect_holds (text, R"ts(    /**
     * List the project's tracks. Kind: query.
     *
     * Returns one page of tracks: `items` holds one object per track with
     * `uuid` and `name`; `total_count` is the number of tracks.
     */
    list (): ZrythmOperationReport;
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

// An object parameter whose properties carry descriptions becomes an
// interface, with the description of each property as a doc comment
TEST (TypeScriptDefinitionsTest, DeclaresADescribedObjectParameterAsAnInterface)
{
  auto descriptor = object_schema (
    {
      { "protocol",  described ("string",  "The plugin format")          },
      { "unique_id", described ("integer", "The plugin inside the file") }
  },
    { "protocol", "unique_id" });
  descriptor["description"] = "The plugin to add";
  const auto text = make_typescript_definitions (dump_of (
    nlohmann::json::array (
      { described_operation (
        "plugin.add", "edit", true, "Add a plugin",
        nlohmann::json::array (
          { described_parameter (
            "descriptor", true, std::move (descriptor)) })) })));
  expect_holds (text, R"ts(interface ZrythmPluginAddArgsDescriptor {
  /** The plugin format */
  protocol: string;
  /** The plugin inside the file */
  unique_id: number;
}

/** The arguments of `plugin.add`. */
interface ZrythmPluginAddArgs {
  /** The plugin to add */
  descriptor: ZrythmPluginAddArgsDescriptor;
}

)ts");
}

// The described branches of a discriminated union keep one interface
// each, named after the value of their kind; a branch without described
// properties stays inline
TEST (TypeScriptDefinitionsTest, DeclaresOneInterfacePerDescribedUnionBranch)
{
  auto fade_in = kind_branch (
    "fade_in",
    {
      { "curviness", described ("number", "Curve bend (-1 to 1)") }
  });
  fade_in["description"] = "Fade the audio in";
  auto any_of = nlohmann::json::object ();
  any_of["anyOf"] = nlohmann::json::array (
    { kind_branch ("invert_polarity"), std::move (fade_in) });
  const auto text = make_typescript_definitions (dump_of (
    nlohmann::json::array (
      { described_operation (
        "clip.transform", "edit", true, "Transform a clip",
        nlohmann::json::array (
          { described_parameter ("transform", true, std::move (any_of)) })) })));
  expect_holds (text, R"ts(/** Fade the audio in */
interface ZrythmClipTransformArgsTransformFadeIn {
  /** Curve bend (-1 to 1) */
  curviness?: number;
  kind: "fade_in";
}

)ts");
  expect_holds (
    text,
    R"ts(  transform: { kind: "invert_polarity" } | ZrythmClipTransformArgsTransformFadeIn;
)ts");
  // The branch without descriptions is not an interface
  EXPECT_EQ (
    text.find ("interface ZrythmClipTransformArgsTransformInvertPolarity"),
    std::string::npos)
    << text;
}

// A described object inside an array parameter gets its own interface,
// named after the path that leads to it
TEST (
  TypeScriptDefinitionsTest,
  DeclaresADescribedObjectInsideAnArrayAsAnInterface)
{
  auto gains = nlohmann::json::object ();
  gains["type"] = "array";
  gains["description"] = "The gains to set";
  gains["items"] = object_schema (
    {
      { "track", described ("string", "The track")      },
      { "gain",  described ("number", "The gain in dB") }
  },
    { "track", "gain" });
  const auto text = make_typescript_definitions (dump_of (
    nlohmann::json::array (
      { described_operation (
        "track.set_gains", "edit", true, "Set several gains",
        nlohmann::json::array (
          { described_parameter ("gains", true, std::move (gains)) })) })));
  // The properties come in the alphabetical order of the JSON object
  expect_holds (text, R"ts(interface ZrythmTrackSetGainsArgsGains {
  /** The gain in dB */
  gain: number;
  /** The track */
  track: string;
}

/** The arguments of `track.set_gains`. */
interface ZrythmTrackSetGainsArgs {
  /** The gains to set */
  gains: ZrythmTrackSetGainsArgsGains[];
}

)ts");
}

// Two described branches of a union without a kind of one value would
// take one interface name; the generator refuses the schema
TEST (TypeScriptDefinitionsTest, RefusesTwoDescribedBranchesWithOneName)
{
  const auto described_object = [] {
    return object_schema (
      {
        { "gain", described ("number", "The gain") }
    },
      { "gain" });
  };
  auto any_of = nlohmann::json::object ();
  any_of["anyOf"] =
    nlohmann::json::array ({ described_object (), described_object () });

  EXPECT_THROW (
    (void) make_typescript_definitions (
      dump_of_parameter ("gains", std::move (any_of))),
    std::runtime_error);
}

// A described branch whose kind is not a string gets no name; the
// generator refuses the schema
TEST (
  TypeScriptDefinitionsTest,
  RefusesADescribedUnionBranchWhoseKindIsNotAString)
{
  auto kind_schema = nlohmann::json::object ();
  kind_schema["type"] = "integer";
  kind_schema["enum"] = nlohmann::json::array ({ 1 });
  const std::vector<std::pair<std::string, nlohmann::json>> extra{
    { "gain", described ("number", "The gain") }
  };
  auto branch = branch_with_kind (kind_schema, extra);
  auto any_of = nlohmann::json::object ();
  any_of["anyOf"] = nlohmann::json::array ({ std::move (branch) });

  EXPECT_THROW (
    (void) make_typescript_definitions (
      dump_of_parameter ("gains", std::move (any_of))),
    std::runtime_error);
}

// A branch without described properties stays inline also when its kind
// is not a string
TEST (TypeScriptDefinitionsTest, DeclaresAnInlineBranchWhoseKindIsAnInteger)
{
  auto kind_schema = nlohmann::json::object ();
  kind_schema["type"] = "integer";
  kind_schema["enum"] = nlohmann::json::array ({ 1 });
  auto branch = branch_with_kind (std::move (kind_schema));
  auto any_of = nlohmann::json::object ();
  any_of["anyOf"] = nlohmann::json::array ({ std::move (branch) });

  const auto text = make_typescript_definitions (
    dump_of_parameter ("gains", std::move (any_of)));
  expect_holds (text, R"ts(  gains: { kind: 1 };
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
