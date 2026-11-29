// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstddef>

#include "utils/logger.h"

#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"

namespace zrythm::operations
{

/** Longest message app.log accepts, in bytes. */
inline constexpr std::size_t kMaxAppLogBytes = 4096;

/** Longest message app.notify accepts, in bytes. */
inline constexpr std::size_t kMaxAppNotifyBytes = 1024;

/** The id of app.quit. */
inline constexpr OperationId kAppQuitId{ "app", "quit" };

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
 * Asks the host to end the application. Control; takes nothing. Refuses
 * with Unavailable in a session whose host cannot quit.
 */
inline const auto &
app_quit_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Control, kAppQuitId, "Ask the application to quit",
    std::array<ParamSpec, 0>{}, [] (OperationContext &ctx) -> OperationReport {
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
