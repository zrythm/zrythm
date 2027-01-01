// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstddef>

#include "utils/logger.h"

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"
#include "operations/transaction_tracker.h"
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

/** Longest message app.log accepts, in bytes. */
inline constexpr std::size_t kMaxAppLogBytes = 4096;

/** Longest message app.notify accepts, in bytes. */
inline constexpr std::size_t kMaxAppNotifyBytes = 1024;

/** Longest source app.run_script and app.check_script accept, in bytes. */
inline constexpr std::size_t kMaxScriptSourceBytes = 1024U * 1024U;

/** Longest name app.run_script accepts, in bytes. */
inline constexpr std::size_t kMaxScriptNameBytes = 255;

/** The id of app.quit. */
inline constexpr OperationId kAppQuitId{ "app", "quit" };

/** The id of app.run_script. */
inline constexpr OperationId
  kAppRunScriptId{ .group = "app", .function = "run_script" };

/**
 * Writes a message to the application log at info level. Control; takes
 * the message.
 */
inline const auto &
app_log_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, { "app", "log" },
    "Write a message to the application log",
    std::array<ParamSpec, 1>{ { { "message", "Message to write" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, StringParam<1, kMaxAppLogBytes> message)
      -> OperationReport {
      // one log call per line keeps the prefix on every line
      const auto lines = message.value ().to_qstring ().split (u'\n');
      for (const auto &line : lines)
        {
          z_info (
            "[app.log] {}", utils::Utf8String::from_qstring (line).view ());
        }
      return ctx.applied ();
    });
  return operation;
}

/**
 * Shows a status message to the user. Control; takes the message.
 * Refuses with Unavailable in a session that cannot show messages.
 */
inline const auto &
app_notify_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, { "app", "notify" },
    "Show a status message to the user",
    std::array<ParamSpec, 1>{ { { "message", "Message to show" } } },
    "Returns nothing.",
    [] (OperationContext &ctx, StringParam<1, kMaxAppNotifyBytes> message)
      -> OperationReport {
      const auto &sink = ctx.environment ().status_message_sink ();
      if (!sink)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable,
            "this session cannot show messages to the user");
        }
      sink (message.value ());
      return ctx.applied ();
    });
  return operation;
}

/**
 * Checks the syntax of a JavaScript script without running it. Query;
 * takes the source of the script. The result holds "errors": a list
 * with at most one element, the first syntax error the engine reports,
 * with its line and its message; the list is empty when the script
 * parses. Refuses with Unavailable in a session that cannot check
 * scripts.
 */
inline const auto &
app_check_script_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Query,
    OperationId{
      .group = "app", .function = "check_script"
  },
    "Check the syntax of a JavaScript script without running it",
    std::array<ParamSpec, 1>{ ParamSpec{
      .name = "source", .description = "JavaScript source of the script" } },
    "Returns an object with an `errors` array of at most one object "
    "holding the first syntax error's `line` (integer) and `message` "
    "(string); the array is empty when the script parses.",
    [] (OperationContext &ctx, StringParam<0, kMaxScriptSourceBytes> source)
      -> OperationReport {
      const auto &check = ctx.environment ().script_check_request ();
      if (!check)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable,
            "this session cannot check scripts");
        }
      nlohmann::json errors = nlohmann::json::array ();
      if (const auto error = check (source.value ().view ()))
        {
          errors.push_back (
            nlohmann::json{
              { "line",    error->line    },
              { "message", error->message }
          });
        }
      return ctx.applied (
        nlohmann::json{
          { "errors", std::move (errors) }
      });
    });
  return operation;
}

/**
 * Runs a JavaScript script against the project. Control; takes the
 * source of the script and, optionally, its name, which appears in
 * error messages and the undo history ("script" when absent).
 *
 * The report is applied when the run started and carries the run as a
 * job. The report of the job holds the value the script returned, as
 * plain data in result.value, or is an error whose message names the
 * script and, for a script that failed, its line. Everything the
 * script does between two waits for a job is one undo step, and a step
 * that fails changes nothing. The script groups edits across waits
 * with transaction.begin, transaction.commit and transaction.abort: a
 * run that ends commits a transaction the script left open, and a run
 * that fails or is stopped reverts it.
 * An empty source is a script that does nothing.
 *
 * Refuses with Unavailable in a session that cannot run scripts, with
 * InvalidState while a group of the undo history is open, and with the
 * reason of the session when no run started.
 */
inline const auto &
app_run_script_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, kAppRunScriptId,
    "Run a JavaScript script against the project as a job",
    std::array<ParamSpec, 2>{
      ParamSpec{
                .name = "source",
                .description =
          "JavaScript source of the script; what the script returns at the "
          "top level becomes result.value of the job" },
      ParamSpec{
                .name = "name",
                .description =
          "Name of the script in error messages and the undo "
          "history; \"script\" when absent"           }
  },
    "Returns nothing. The call starts a job that runs the script; "
    "after the job succeeded, the report of the job holds the value "
    "the script returned at its top level as JSON, under `value`, or "
    "null there when the script returned nothing.",
    [] (
      OperationContext &ctx, StringParam<0, kMaxScriptSourceBytes> source,
      OptionalParam<StringParam<1, kMaxScriptNameBytes>> name) -> OperationReport {
      const auto &run = ctx.environment ().script_run_request ();
      if (!run)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable, "this session cannot run scripts");
        }
      // A run gathers its edits in its own group of the undo history
      if (ctx.environment ().transactions ().open ().has_value ())
        {
          return ctx.refused (
            utils::RefusalKind::InvalidState,
            "an undo group is open (a transaction, or the undo step of a "
            "script); end it before running a script");
        }
      const auto name_param = name.value ();
      const auto script_name =
        name_param.has_value ()
          ? name_param->view ()
          : std::string_view{ "script" };
      auto started = run (source.value ().view (), script_name);
      if (!started)
        {
          return ctx.refused (started.error ());
        }
      // The end of the run pushes no command: the edits of the script
      // went through its own calls
      return ctx.job_started (started->end, nullptr, [run_end = started->end] () {
        const auto text =
          utils::Utf8String::from_qstring (run_end.result ()).str ();
        // The hook reports the value of the script as JSON text, and
        // empty text when the script returned nothing
        nlohmann::json value = nlohmann::json (nullptr);
        if (!text.empty ())
          {
            value = nlohmann::json::parse (text, nullptr, false);
            if (value.is_discarded ())
              {
                return OperationContext::error (
                  "the script service reported a value that is not JSON text");
              }
          }
        return OperationContext::applied (
          nlohmann::json{
            { "value", std::move (value) }
        });
      });
    });
  return operation;
}

/**
 * Asks the host to end the application. Control; takes nothing. Refuses
 * with Unavailable in a session whose host cannot quit.
 */
inline const auto &
app_quit_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, kAppQuitId, "Ask the application to quit",
    std::array<ParamSpec, 0>{}, "Returns nothing.",
    [] (OperationContext &ctx) -> OperationReport {
      const auto &quit = ctx.environment ().quit_request ();
      if (!quit)
        {
          return ctx.refused (
            utils::RefusalKind::Unavailable, "this session's host cannot quit");
        }
      quit ();
      return ctx.applied ();
    });
  return operation;
}

/** The app.* operations. */
std::vector<Operation>
make_app_operations ();

} // namespace zrythm::operations
