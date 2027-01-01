// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "operations/registry_dump.h"

namespace zrythm::operations
{

namespace
{

/** The name of the kind of @p kind. */
std::string_view
kind_name (OperationKind kind)
{
  switch (kind)
    {
    case OperationKind::Edit:
      return "edit";
    case OperationKind::Control:
      return "control";
    case OperationKind::Query:
      return "query";
    }
  std::unreachable ();
}

/**
 * The parameters of @p operation with their schemas: the parameter
 * properties of the tool definition, which state the type, the limits
 * and the description of the values.
 */
nlohmann::json
parameters_of (const Operation &operation)
{
  const auto tool_definition =
    operation.tool_definition (operation.id ().function);
  const auto &input_schema = tool_definition.at ("inputSchema");
  const auto &properties = input_schema.at ("properties");
  const auto  required =
    input_schema.at ("required").get<std::vector<std::string>> ();
  nlohmann::json parameters = nlohmann::json::array ();
  for (const auto &name : operation.parameter_names ())
    {
      parameters.push_back (
        {
          { "name", std::string (name) },
          { "required", std::ranges::contains (required, std::string (name)) },
          { "schema", properties.at (std::string (name)) }
      });
    }
  return parameters;
}

} // namespace

nlohmann::json
dump_registry (const OperationRegistry &registry)
{
  nlohmann::json operations = nlohmann::json::array ();
  for (const auto &operation : registry.operations ())
    {
      operations.push_back (
        {
          { "id",                         operation.id ().to_string ()                           },
          { "kind",                       kind_name (operation.kind ())                          },
          { "summary",                    operation.summary ()                                   },
          { "result",                     { { "description", operation.result_description () } } },
          { "requires_expected_revision",
           operation.requires_expected_revision ()                                               },
          { "parameters",                 parameters_of (operation)                              }
      });
    }
  nlohmann::json dump = nlohmann::json::object ();
  dump["operations"] = std::move (operations);
  return dump;
}

} // namespace zrythm::operations
