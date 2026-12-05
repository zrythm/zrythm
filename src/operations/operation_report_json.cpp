// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <string_view>
#include <utility>

#include "operations/operation_report_json.h"

namespace zrythm::operations
{

namespace
{

std::string_view
status_name (OperationStatus status)
{
  switch (status)
    {
    case OperationStatus::Applied:
      return "applied";
    case OperationStatus::Refused:
      return "refused";
    case OperationStatus::Error:
      return "error";
    }
  std::unreachable ();
}

} // namespace

nlohmann::json
report_to_json (const OperationReport &report)
{
  nlohmann::json json = nlohmann::json::object ();
  json["status"] = status_name (report.status);
  if (!report.message.empty ())
    {
      json["message"] = report.message;
    }
  if (report.status == OperationStatus::Refused)
    {
      json["refusal_kind"] =
        std::string (utils::to_string (report.refusal_kind));
    }
  if (!report.result.is_null ())
    {
      json["result"] = report.result;
    }
  json["command_texts"] = report.command_texts;
  auto refs = nlohmann::json::array ();
  for (const auto &ref : report.affected_objects)
    {
      refs.push_back (
        nlohmann::json{
          { "uuid", ref.uuid },
          { "kind", ref.kind }
      });
    }
  json["affected_objects"] = std::move (refs);
  json["revision_before"] = report.revision_before;
  json["revision_after"] = report.revision_after;
  if (report.job.has_value ())
    {
      json["job"] = job_to_json (*report.job);
    }
  return json;
}

nlohmann::json
job_to_json (const Job &job)
{
  nlohmann::json json{
    { "id",    job.id                              },
    { "kind",  job.kind                            },
    { "state", std::string (to_string (job.state)) },
  };
  if (job.state == JobState::Failed)
    {
      json["error"] = job.error;
    }
  return json;
}

} // namespace zrythm::operations
