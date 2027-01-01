// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstddef>
#include <filesystem>

#include "structure/project/project_directory.h"

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"
#include <fmt/format.h>

namespace zrythm::operations
{

/** Longest path project.load and project.save_as accept, in bytes. */
inline constexpr std::size_t kMaxProjectPathBytes = 4096;

/** The id of project.save_as. */
inline constexpr OperationId kProjectSaveAsId{ "project", "save_as" };

/** The id of project.load. */
inline constexpr OperationId kProjectLoadId{ "project", "load" };

/**
 * Starts a save of the project to its directory. Control; takes
 * nothing. The report is applied when the save started and carries
 * the directory in result.path and the save as a job: job.get
 * returns the outcome of the save once it ended. Refuses with
 * Unavailable in a session that cannot start a save, and with the
 * reason of the session otherwise.
 */
inline const auto &
project_save_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, { "project", "save" },
    "Start saving the project to its directory", std::array<ParamSpec, 0>{},
    "Returns the directory the save writes to, under `path`. The call "
    "starts a job that saves the project; after the job succeeded, "
    "the report of the job holds the same result.",
    [] (OperationContext &ctx) -> OperationReport {
      const auto &save = ctx.environment ().save_request ();
      if (!save)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable,
            "this session cannot start a save of its project");
        }
      auto started = save ();
      if (!started)
        {
          return ctx.refused (started.error ());
        }
      return ctx.job_started (
        started->end,
        {
          { "path", utils::Utf8String::from_path (started->directory).str () }
      });
    });
  return operation;
}

/**
 * Starts a save of the project to the directory at the path, which
 * then is the directory of the project. Control; takes the directory
 * of the saved copy or the project file in it, and whether a project
 * at the path may be replaced. The report is applied when the save
 * started, carries the new directory in result.path and the save as a
 * job: job.get returns the outcome of the save once it ended. Refuses
 * with InvalidParameter when the path is an existing file with another
 * name than a project file, with Unavailable in a session that cannot
 * start the save, and with the reason of the session otherwise.
 */
inline const auto &
project_save_as_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, kProjectSaveAsId,
    "Start saving the project to another directory, which becomes the "
    "directory of the project",
    std::array<ParamSpec, 2>{
      { { "path", "Directory of the saved copy, or the project file in it" },
       { "overwrite",
          "Whether to replace a project that exists at the path" } }
  },
    "Returns the directory the save writes to, under `path`, which "
    "becomes the project directory. The call starts a job that saves "
    "the project; after the job succeeded, the report of the job "
    "holds the same result.",
    [] (
      OperationContext &ctx, StringParam<1, kMaxProjectPathBytes> path,
      BoolParam overwrite) -> OperationReport {
      auto directory =
        structure::project::resolve_save_target (path.value ().to_path ());
      if (!directory)
        {
          return ctx.refused (
            utils::RefusalKind::InvalidParameter,
            fmt::format (
              "'{}' is a file with another name than a project file",
              path.value ().view ()));
        }
      const auto &save_as = ctx.environment ().save_as_request ();
      if (!save_as)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable,
            "this session cannot save its project under another directory");
        }
      auto started = save_as (*directory, overwrite.value ());
      if (!started)
        {
          return ctx.refused (started.error ());
        }
      return ctx.job_started (
        started->end,
        {
          { "path", utils::Utf8String::from_path (started->directory).str () }
      });
    });
  return operation;
}

/**
 * Asks the host to open the project at the path in place of the open
 * one. Control; takes the path of a project directory or of a project
 * file, and whether the open project may end with unsaved changes.
 * The report is applied when the host accepted the request and
 * carries the project directory in result.path; the host reports the
 * outcome of the load. Refuses with NotFound when the path names no
 * project, with Unavailable when the path cannot be inspected or the
 * session's host cannot open another project, and with the reason of
 * the session otherwise.
 */
inline const auto &
project_load_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, kProjectLoadId,
    "Ask the host to open the project at the path in place of this one",
    std::array<ParamSpec, 2>{
      { { "path", "Project directory or project file" },
       { "discard_unsaved_changes",
          "Whether the open project may end with unsaved changes" } }
  },
    "Returns the project directory the host was asked to open, under "
    "`path`.",
    [] (
      OperationContext &ctx, StringParam<1, kMaxProjectPathBytes> path,
      BoolParam discard_unsaved_changes) -> OperationReport {
      auto dir =
        structure::project::find_project_directory (path.value ().to_path ());
      if (!dir)
        {
          using structure::project::ProjectPathProblem;
          switch (dir.error ())
            {
            case ProjectPathProblem::Missing:
              return ctx.refused (
                utils::RefusalKind::NotFound,
                fmt::format ("'{}' does not exist", path.value ().view ()));
            case ProjectPathProblem::CannotInspect:
              return ctx.refused (
                utils::RefusalKind::Unavailable,
                fmt::format ("'{}' cannot be inspected", path.value ().view ()));
            case ProjectPathProblem::NotADirectoryOrProjectFile:
              return ctx.refused (
                utils::RefusalKind::NotFound,
                fmt::format (
                  "'{}' is neither a project directory nor a project file",
                  path.value ().view ()));
            case ProjectPathProblem::HoldsNoProjectFile:
              break;
            }
          // A path that names the project file always finds it, so the
          // path that gets here names the directory itself
          return ctx.refused (
            utils::RefusalKind::NotFound,
            fmt::format ("'{}' holds no project file", path.value ().view ()));
        }

      const auto &load = ctx.environment ().load_request ();
      if (!load)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable,
            "the host of this session cannot open another project");
        }
      auto accepted = load (*dir, discard_unsaved_changes.value ());
      if (!accepted)
        {
          return ctx.refused (accepted.error ());
        }
      return ctx.applied (
        {
          { "path", utils::Utf8String::from_path (*dir).str () }
      });
    });
  return operation;
}

/** The project.* operations. */
std::vector<Operation>
make_project_operations ();

} // namespace zrythm::operations
