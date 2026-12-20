// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "frontends/mcp/mcp_tool_catalog.h"

#include "operations/app_operations.h"
#include "operations/project_operations.h"
#include "operations/transaction_operations.h"
#include <fmt/format.h>

namespace zrythm::frontends::mcp
{

namespace
{

/**
 * The grant a call of the operation @p id of kind @p kind needs.
 *
 * An operation needs the grant of its kind, except app.quit,
 * project.load, project.save_as, app.run_script and the transaction
 * operations, which need the full grant: app.quit and project.load end
 * the work of every caller in the application, project.save_as writes
 * to a directory the caller names and can replace the project there,
 * app.run_script calls any operation the caller names in the script,
 * and an open transaction refuses the edits of every other caller.
 */
McpGrant
required_grant_of (
  const operations::OperationId &id,
  operations::OperationKind      kind)
{
  if (
    id == operations::kAppQuitId || id == operations::kProjectLoadId
    || id == operations::kProjectSaveAsId || id == operations::kAppRunScriptId
    || id == operations::kTransactionBeginId
    || id == operations::kTransactionCommitId
    || id == operations::kTransactionAbortId)
    {
      return McpGrant::Full;
    }
  return grant_required_by (kind);
}

} // namespace

std::string
mcp_tool_name (const operations::OperationId &id)
{
  return fmt::format ("{}_{}", id.group, id.function);
}

std::expected<McpToolCatalog, std::string>
make_tool_catalog (const operations::OperationRegistry &registry)
{
  McpToolCatalog catalog;
  catalog.tools.reserve (registry.operations ().size ());
  for (const auto &operation : registry.operations ())
    {
      const auto &id = operation.id ();
      const auto  kind = operation.kind ();
      const auto  tool_name = mcp_tool_name (id);
      if (tool_name.size () > kMaxToolNameLength)
        {
          return std::unexpected (
            fmt::format (
              "the MCP tool name '{}' of the operation '{}' is longer than "
              "{} characters",
              tool_name, id.to_string (), kMaxToolNameLength));
        }
      auto tool =
        zrythm::mcp::Tool::from_json (operation.tool_definition (tool_name));
      if (!tool.has_value ())
        {
          return std::unexpected (
            fmt::format (
              "the tool definition of the operation '{}' is not valid: {}",
              id.to_string (), tool.error ()));
        }
      catalog.by_name.emplace (
        tool_name,
        McpCatalogTool{
          .id = id,
          .kind = kind,
          .required_grant = required_grant_of (id, kind),
          .requires_expected_revision = operation.requires_expected_revision (),
        });
      catalog.tools.push_back (std::move (*tool));
    }
  return catalog;
}

} // namespace zrythm::frontends::mcp
