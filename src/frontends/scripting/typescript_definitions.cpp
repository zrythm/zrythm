// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cctype>
#include <map>
#include <ranges>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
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

/**
 * A doc comment of one or more paragraphs, indented by @p indent and
 * wrapped to the width of the file.
 */
std::string
doc_block (std::span<const std::string> paragraphs, std::size_t indent)
{
  constexpr std::size_t kLineWidth = 80;
  const std::string     blank (indent, ' ');
  const std::string     prefix = blank + " * ";
  std::string           block = blank + "/**\n";
  for (const auto &paragraph : paragraphs)
    {
      if (block != blank + "/**\n")
        {
          block += blank + " *\n";
        }
      std::string line = prefix;
      for (const auto word : paragraph | std::views::split (' '))
        {
          const std::string_view token (word);
          if (
            line != prefix && line.length () + 1 + token.length () > kLineWidth)
            {
              block += line + '\n';
              line = prefix;
            }
          if (line != prefix)
            {
              line += ' ';
            }
          line += token;
        }
      if (line != prefix)
        {
          block += line + '\n';
        }
    }
  block += blank + " */\n";
  return block;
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

/** Whether any property of the object schema @p schema is described. */
bool
has_described_properties (const nlohmann::json &schema)
{
  return schema.contains ("properties")
         && std::ranges::any_of (
           schema.at ("properties"), [] (const nlohmann::json &property) {
             return !property.value ("description", std::string{}).empty ();
           });
}

/** Whether @p schema requires the property @p property. */
bool
is_required (const nlohmann::json &schema, std::string_view property)
{
  return std::ranges::contains (
    schema.value ("required", nlohmann::json::array ()),
    nlohmann::json (property));
}

/** The description of @p schema, or an empty string when it has none. */
std::string
description_of (const nlohmann::json &schema)
{
  return schema.value ("description", std::string{});
}

/**
 * Writes the TypeScript types of the values of JSON schemas, and the
 * interfaces of the objects whose properties carry descriptions.
 *
 * A list of types gives a union, anyOf a union of the distinct types of
 * its branches and an array takes the type of its items. An object is an
 * inline type with one member per property. When a property of the
 * object carries a description, the object becomes an interface with one
 * doc line per described property. Each interface the writer declares is
 * collected in interfaces(), before the interfaces that refer to it.
 */
class TypeWriter
{
public:
  /** The interfaces declared so far, in declaration order. */
  [[nodiscard]] const std::vector<std::string> &interfaces () const
  {
    return interfaces_;
  }

  /**
   * The TypeScript type of the values of @p schema.
   *
   * @p name is the type name the object takes when it becomes an
   * interface. A nested object extends it with the path of properties
   * that leads to it.
   */
  std::string type_of (const nlohmann::json &schema, std::string_view name)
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
        return union_of (schema.at ("anyOf"), name);
      }
    if (!schema.contains ("type"))
      {
        return "unknown";
      }
    const auto &type = schema.at ("type");
    if (type.is_array ())
      {
        std::string union_type;
        for (const auto &type_name : type)
          {
            if (!union_type.empty ())
              {
                union_type += " | ";
              }
            union_type += type_named (type_name.get<std::string> ());
          }
        return union_type;
      }
    const auto type_name = type.get<std::string> ();
    if (type_name == "object")
      {
        return object_type_of (schema, name);
      }
    if (type_name != "array")
      {
        return type_named (type_name);
      }
    if (!schema.contains ("items"))
      {
        return "unknown[]";
      }
    // A union is one type of the elements only inside parentheses
    auto items = type_of (schema.at ("items"), name);
    if (items.contains (" | "))
      {
        items = "(" + items + ")";
      }
    return items + "[]";
  }

private:
  /**
   * The TypeScript type of a value that matches one of the schemas @p
   * schemas: a union of their distinct types.
   *
   * A branch of the union that becomes an interface is named after @p
   * name and the one value of its `kind` property, so the branches of
   * a discriminated union keep a type each.
   */
  std::string union_of (const nlohmann::json &schemas, std::string_view name)
  {
    const auto types =
      schemas | std::views::transform ([&] (const nlohmann::json &schema) {
        return type_of (schema, branch_name (schema, name));
      })
      | std::ranges::to<std::vector> ();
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
   * The type name of the object schema @p schema under @p name: @p name
   * extended with the one value of its `kind` property, when the
   * property is an enum of one string. Throws when the value is not a
   * string and the schema becomes an interface.
   */
  static std::string
  branch_name (const nlohmann::json &schema, std::string_view name)
  {
    if (!schema.contains ("properties"))
      {
        return std::string (name);
      }
    const auto &properties = schema.at ("properties");
    const auto  kind = properties.find ("kind");
    if (
      kind == properties.end () || !kind->contains ("enum")
      || kind->at ("enum").size () != 1)
      {
        return std::string (name);
      }
    const auto &value = kind->at ("enum").at (0);
    if (!value.is_string ())
      {
        // Only an interface takes its name from its kind
        if (!has_described_properties (schema))
          {
            return std::string (name);
          }
        throw std::runtime_error (
          "the kind of a union branch must be an enum of one string");
      }
    return std::string (name) + pascal_case (value.get<std::string> ());
  }

  /**
   * The TypeScript type of the values of an object schema @p schema:
   * the interface @p name when one of its properties carries a
   * description, else an inline type with one member per property. A
   * property the schema does not require is optional. Throws when
   * another interface already has the name.
   */
  std::string
  object_type_of (const nlohmann::json &schema, std::string_view name)
  {
    if (!schema.contains ("properties"))
      {
        return "unknown";
      }
    if (has_described_properties (schema))
      {
        // A second interface with the same name makes TypeScript
        // reject the whole file
        if (!interface_names_.insert (std::string (name)).second)
          {
            throw std::runtime_error (
              "two object schemas map to the interface name '"
              + std::string (name)
              + "'; a branch of a union needs a kind of one value to "
                "tell it from the other branches");
          }
        interfaces_.push_back (object_interface_of (schema, name));
        return std::string (name);
      }
    std::string type = "{ ";
    bool        first = true;
    for (
      const auto &[property_name, property] : schema.at ("properties").items ())
      {
        if (!first)
          {
            type += "; ";
          }
        first = false;
        type += property_name;
        type += is_required (schema, property_name) ? ": " : "?: ";
        type += type_of (property, member_name (name, property_name));
      }
    return type + " }";
  }

  /**
   * The interface @p name of the object schema @p schema, with one doc
   * line per described property.
   */
  std::string
  object_interface_of (const nlohmann::json &schema, std::string_view name)
  {
    std::string text;
    if (const auto description = description_of (schema); !description.empty ())
      {
        text += doc_line (description, 0);
      }
    text += "interface " + std::string (name) + " {\n";
    for (
      const auto &[property_name, property] : schema.at ("properties").items ())
      {
        if (
          const auto description = description_of (property);
          !description.empty ())
          {
            text += doc_line (description, 2);
          }
        text += "  " + property_name;
        text += is_required (schema, property_name) ? ": " : "?: ";
        text += type_of (property, member_name (name, property_name)) + ";\n";
      }
    text += "}\n\n";
    return text;
  }

  /**
   * The type name of an object under the property @p property of the
   * object named @p name.
   */
  static std::string
  member_name (std::string_view name, std::string_view property)
  {
    return std::string (name) + pascal_case (property);
  }

  std::vector<std::string> interfaces_;
  /** The names of the interfaces in interfaces(), to keep them
   * distinct. */
  std::set<std::string> interface_names_;
};

/**
 * The declarations of @p operation: the interfaces of its described
 * object parameters, then the interface of its arguments, which refer
 * to them. An operation without parameters declares nothing.
 */
std::string
declarations_of (const nlohmann::json &operation)
{
  const auto &parameters = operation.at ("parameters");
  if (parameters.empty ())
    {
      return {};
    }
  const auto id = operation.at ("id").get<std::string> ();
  const auto args_name = args_type_name (id);
  // The interfaces of the parameters are declared before the arguments
  TypeWriter  writer;
  std::string args = "/** The arguments of `" + id + "`. */\n";
  args += "interface " + args_name + " {\n";
  for (const auto &parameter : parameters)
    {
      const auto &schema = parameter.at ("schema");
      if (
        const auto description = description_of (schema); !description.empty ())
        {
          args += doc_line (description, 2);
        }
      const auto parameter_name = parameter.at ("name").get<std::string> ();
      args += "  " + parameter_name;
      args += parameter.at ("required").get<bool> () ? ": " : "?: ";
      args +=
        writer.type_of (schema, args_name + pascal_case (parameter_name))
        + ";\n";
    }
  args += "}\n\n";
  std::string text;
  for (const auto &interface : writer.interfaces ())
    {
      text += interface;
    }
  return text + args;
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
  const auto                     indent = std::string (kIndent, ' ');
  const std::vector<std::string> paragraphs{
    doc + " Kind: " + operation.at ("kind").get<std::string> () + ".",
    operation.at ("result").at ("description").get<std::string> ()
  };
  std::string text = doc_block (paragraphs, kIndent);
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
      text += declarations_of (operation);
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
