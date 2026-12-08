// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cctype>
#include <map>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "frontends/scripting/typescript_definitions.h"
#include "utils/views.h"

#include <fmt/format.h>
#include <fmt/ranges.h>

namespace zrythm::frontends::scripting
{

namespace
{

/** The name of the interface of the report of an operation call. */
constexpr std::string_view kReportType = "ZrythmOperationReport";

/**
 * The first lines of the file: its license and what it holds.
 *
 * Each tag is split over two string literals: REUSE reads a complete
 * tag in this source file as a license of the file.
 */
constexpr std::string_view kHead =
  "// SPDX-FileCopyright"
  "Text: © 2026 Alexandros Theodotou <alex@zrythm.org>\n"
  "// SPDX-License-"
  "Identifier: LicenseRef-ZrythmLicense\n"
  "\n"
  "// TypeScript declarations of the script surface of Zrythm: the global\n"
  "// object `zrythm` with one method per operation, and `zrythm.call`.\n"
  "// zrythm-operation-dump writes this file from the operation registry.\n"
  "\n";

/** The interface of the job of a report. */
constexpr std::string_view kJob =
  R"ts(/** Asynchronous work an operation started. The call returned when the work started, and the work ends later. */
interface ZrythmJob {
  /** The id of the job, a UUID. */
  id: string;
  /** The id of the operation that started the job, "group.function". */
  kind: string;
  /** "running", "succeeded", "failed" or "canceled". */
  state: "running" | "succeeded" | "failed" | "canceled";
  /** Why the job failed. Present when the state is "failed". */
  error?: string;
}

)ts";

/** The interface of the report of an operation call. */
constexpr std::string_view kReport = R"ts(/** The report of an operation call. */
interface ZrythmOperationReport {
  /** "applied", "refused" or "error". */
  status: "applied" | "refused" | "error";
  /** Why the operation refused or failed. Absent when it was applied. */
  message?: string;
  /** Why the operation refused. Present when the status is "refused". */
  refusal_kind?: string;
  /** The result of a query, or extra data of the operation. */
  result?: unknown;
  /** The texts of the commands the operation pushed. */
  command_texts: string[];
  /** The objects the operation changed or moved in the history. */
  affected_objects: { uuid: string; kind: string }[];
  /** The project revision before and after the call. */
  revision_before: number;
  revision_after: number;
  /** The job the report refers to: the asynchronous work the call
   * started, or the job a query was asked about. */
  job?: ZrythmJob;
}

)ts";

/** The start of the declarations of the global object. */
constexpr std::string_view kGlobal = R"ts(/**
 * The operations of the session, one method per operation. A method of
 * an operation with parameters takes `args`. A method of an operation
 * that requires the expected revision takes `expectedRevision` last.
 */
declare const zrythm: {
)ts";

/** The method `zrythm.call` and the end of the global object. */
constexpr std::string_view kCall = R"ts(
  /**
   * Calls the operation whose id is "group.function", with arguments
   * the script built at run time.
   */
  call (
    id: string,
    args?: Record<string, unknown>,
    expectedRevision?: number
  ): ZrythmOperationReport;
};
)ts";

/** One line of a doc comment that says @p text, indented by @p indent. */
std::string
doc_line (std::string_view text, std::size_t indent)
{
  std::string line (indent, ' ');
  line += "/** ";
  // a description with a line break stays one comment line
  for (const char c : text)
    {
      line += c == '\n' ? ' ' : c;
    }
  line += " */\n";
  return line;
}

/** @p name in PascalCase: `set_name` becomes `SetName`. */
std::string
pascal_case (std::string_view name)
{
  std::string result;
  bool        upper_next = true;
  for (const char c : name)
    {
      if (c == '_')
        {
          upper_next = true;
          continue;
        }
      result +=
        upper_next
          ? static_cast<char> (std::toupper (static_cast<unsigned char> (c)))
          : c;
      upper_next = false;
    }
  return result;
}

/** The name of the interface of the arguments of the operation @p id. */
std::string
args_type_name (std::string_view id)
{
  const auto dot = id.find ('.');
  return "Zrythm" + pascal_case (id.substr (0, dot))
         + pascal_case (id.substr (dot + 1)) + "Args";
}

/** The TypeScript type of the values of one schema type @p name. */
std::string
type_named (std::string_view name)
{
  if (name == "string")
    {
      return "string";
    }
  if (name == "integer" || name == "number")
    {
      return "number";
    }
  if (name == "boolean")
    {
      return "boolean";
    }
  if (name == "null")
    {
      return "null";
    }
  return "unknown";
}

std::string
type_of (const nlohmann::json &schema);

/**
 * The TypeScript type of a value that matches one of the schemas @p
 * schemas: a union of their distinct types.
 */
std::string
union_of (const nlohmann::json &schemas)
{
  const auto types =
    schemas | std::views::transform (type_of) | std::ranges::to<std::vector> ();
  // each type once, in the order of its first branch
  const auto first_of_each_type =
    types | utils::views::enumerate
    | std::views::filter ([&] (const auto &indexed) {
        const auto &[index, type] = indexed;
        return !std::ranges::contains (std::span (types).first (index), type);
      })
    | std::views::values | std::ranges::to<std::vector> ();
  return fmt::format ("{}", fmt::join (first_of_each_type, " | "));
}

/**
 * The TypeScript type of the values of an object schema @p schema: an
 * inline type with one member per property. A property the schema
 * does not require is optional.
 */
std::string
object_type_of (const nlohmann::json &schema)
{
  if (!schema.contains ("properties"))
    {
      return "unknown";
    }
  const auto  required = schema.value ("required", nlohmann::json::array ());
  std::string type = "{ ";
  bool        first = true;
  for (const auto &[name, property] : schema.at ("properties").items ())
    {
      if (!first)
        {
          type += "; ";
        }
      first = false;
      type += name;
      type +=
        std::ranges::contains (required, nlohmann::json (name)) ? ": " : "?: ";
      type += type_of (property);
    }
  return type + " }";
}

/**
 * The TypeScript type of the values of a parameter with @p schema.
 *
 * A list of types gives a union, anyOf a union of the distinct types
 * of its branches, an array takes the type of its items and an object
 * takes an inline type of its properties.
 */
std::string
type_of (const nlohmann::json &schema)
{
  if (schema.contains ("enum"))
    {
      std::string type;
      for (const auto &value : schema.at ("enum"))
        {
          if (!type.empty ())
            {
              type += " | ";
            }
          // a string comes out as a quoted string literal
          type += value.dump ();
        }
      return type;
    }
  if (schema.contains ("anyOf"))
    {
      return union_of (schema.at ("anyOf"));
    }
  if (!schema.contains ("type"))
    {
      return "unknown";
    }
  const auto &type = schema.at ("type");
  if (type.is_array ())
    {
      std::string union_type;
      for (const auto &name : type)
        {
          if (!union_type.empty ())
            {
              union_type += " | ";
            }
          union_type += type_named (name.get<std::string> ());
        }
      return union_type;
    }
  const auto name = type.get<std::string> ();
  if (name == "object")
    {
      return object_type_of (schema);
    }
  if (name != "array")
    {
      return type_named (name);
    }
  if (!schema.contains ("items"))
    {
      return "unknown[]";
    }
  // A union is one type of the elements only inside parentheses
  auto items = type_of (schema.at ("items"));
  if (items.contains (" | "))
    {
      items = "(" + items + ")";
    }
  return items + "[]";
}

/**
 * The interface of the arguments of @p operation, or nothing for an
 * operation without parameters.
 */
std::string
args_interface_of (const nlohmann::json &operation)
{
  const auto &parameters = operation.at ("parameters");
  if (parameters.empty ())
    {
      return {};
    }
  const auto  id = operation.at ("id").get<std::string> ();
  std::string text = "/** The arguments of `" + id + "`. */\n";
  text += "interface " + args_type_name (id) + " {\n";
  for (const auto &parameter : parameters)
    {
      const auto &schema = parameter.at ("schema");
      const auto  description = schema.value ("description", std::string{});
      if (!description.empty ())
        {
          text += doc_line (description, 2);
        }
      text += "  " + parameter.at ("name").get<std::string> ();
      text += parameter.at ("required").get<bool> () ? ": " : "?: ";
      text += type_of (schema) + ";\n";
    }
  text += "}\n\n";
  return text;
}

/** The method of @p operation, inside the object of its group. */
std::string
method_of (const nlohmann::json &operation)
{
  constexpr std::size_t kIndent = 4;
  const auto           &parameters = operation.at ("parameters");
  const bool            has_parameters = !parameters.empty ();
  const bool            has_required_parameter =
    std::ranges::any_of (parameters, [] (const nlohmann::json &parameter) {
      return parameter.at ("required").get<bool> ();
    });
  const auto id = operation.at ("id").get<std::string> ();
  const auto function = id.substr (id.find ('.') + 1);
  const bool revision_required =
    operation.at ("requires_expected_revision").get<bool> ();

  // A summary that ends with no period gets one, so that the kind
  // reads as a sentence
  auto doc = operation.at ("summary").get<std::string> ();
  if (!doc.ends_with ('.'))
    {
      doc += '.';
    }
  std::string text = doc_line (
    doc + " Kind: " + operation.at ("kind").get<std::string> () + ".", kIndent);
  const auto indent = std::string (kIndent, ' ');
  text += indent + function + " (";
  const auto args_type = args_type_name (id);
  if (has_required_parameter)
    {
      text += "args: " + args_type;
    }
  else if (has_parameters && revision_required)
    {
      // The expected revision is the second argument, so a script that
      // leaves the arguments out passes undefined
      text += "args: " + args_type + " | undefined";
    }
  else if (has_parameters)
    {
      text += "args?: " + args_type;
    }
  if (revision_required)
    {
      text +=
        has_parameters ? ", expectedRevision: number" : "expectedRevision: number";
    }
  text += "): " + std::string (kReportType) + ";\n";
  return text;
}

} // namespace

std::string
make_typescript_definitions (const nlohmann::json &registry_dump)
{
  // The operations of each group, in registration order
  std::map<std::string, std::vector<const nlohmann::json *>> groups;
  for (const auto &operation : registry_dump.at ("operations"))
    {
      const auto id = operation.at ("id").get<std::string> ();
      groups[id.substr (0, id.find ('.'))].push_back (&operation);
    }

  std::string text (kHead);
  text += kJob;
  text += kReport;
  for (const auto &operation : registry_dump.at ("operations"))
    {
      text += args_interface_of (operation);
    }

  // The groups come in alphabetical order, separated by a blank line
  text += kGlobal;
  bool first_group = true;
  for (const auto &[group, operations] : groups)
    {
      if (!first_group)
        {
          text += '\n';
        }
      first_group = false;
      text += "  " + group + ": {\n";
      for (const auto * operation : operations)
        {
          text += method_of (*operation);
        }
      text += "  };\n";
    }
  text += kCall;
  return text;
}

} // namespace zrythm::frontends::scripting
