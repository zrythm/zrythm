// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

/**
 * @file
 * Runs the CLI of the official MCP Inspector against the endpoint of a
 * running application.
 *
 * ZRYTHM_MCP_INSPECTOR_COMMAND names the command with the arguments
 * every call of the CI shares. A test with the Inspector runs when the
 * variable is set and is skipped otherwise.
 */

#include <chrono>
#include <string>

#include <QByteArray>
#include <QList>
#include <QProcess>
#include <QString>
#include <QStringList>

#include "launcher.h"

namespace zrythm::e2e
{

/** The environment variable that names the MCP Inspector CLI. */
inline constexpr auto kInspectorCommandVariable = "ZRYTHM_MCP_INSPECTOR_COMMAND";

/** The exit code of the Inspector CLI when the server asks for an
 * authentication the CLI has none for. */
inline constexpr int kInspectorAuthRequiredExitCode = 3;

/** Time one call of the Inspector CLI gets. */
inline constexpr auto kInspectorCallTimeout = std::chrono::seconds{ 60 };

/** Whether the environment names the MCP Inspector CLI. */
[[nodiscard]] inline bool
inspector_is_configured ()
{
  return !qEnvironmentVariable (kInspectorCommandVariable).isEmpty ();
}

/** The output and the end state of one call of the Inspector CLI. */
struct InspectorRun
{
  /** False when the call did not end within its time. */
  bool    finished{};
  int     exit_code{};
  QString arguments;
  QString standard_output;
  QString standard_error;

  /**
   * @brief Returns the arguments, the exit code and both outputs, for
   * the messages of GoogleTest.
   *
   * @param secret The secret of the token of the call. Its occurrences
   * are replaced, so the message holds no credential.
   */
  [[nodiscard]] std::string describe (const QByteArray &secret) const;
};

inline std::string
InspectorRun::describe (const QByteArray &secret) const
{
  auto redacted = [secret] (QString text) {
    return secret.isEmpty ()
             ? text
             : text.replace (
                 QString::fromUtf8 (secret), QStringLiteral ("<redacted>"));
  };
  return to_utf8 (
    QStringLiteral ("Arguments: %1\nExit code: %2\n--- Standard output ---\n")
      .arg (redacted (arguments))
      .arg (exit_code)
    + redacted (standard_output) + QStringLiteral ("\n--- Standard error ---\n")
    + redacted (standard_error));
}

/**
 * @brief Calls the endpoint on @p port with the Inspector CLI.
 *
 * @param launcher The launcher of the application. The call runs in
 * its environment.
 * @param storage_directory The directory the CLI keeps its state in.
 * @param arguments The arguments of the call: the method and its
 * inputs.
 * @param secret The secret of the token the call carries. Empty for a
 * call without a token.
 */
[[nodiscard]] inline InspectorRun
run_inspector (
  const ZrythmLauncher    &launcher,
  const QString           &storage_directory,
  quint16                  port,
  const QList<QByteArray> &arguments,
  const QByteArray        &secret = {})
{
  auto command =
    QProcess::splitCommand (qEnvironmentVariable (kInspectorCommandVariable));
  const auto program = command.takeFirst ();
  command
    << QStringLiteral ("--cli") << QStringLiteral ("--transport")
    << QStringLiteral ("http") << QStringLiteral ("--server-url")
    << QStringLiteral ("http://127.0.0.1:%1/mcp").arg (port)
    << QStringLiteral ("--connect-timeout") << QStringLiteral ("10000")
    << QStringLiteral ("--stored-auth-only");
  if (!secret.isEmpty ())
    {
      command
        << QStringLiteral ("--header")
        << QStringLiteral ("Authorization: Bearer ") + QString::fromUtf8 (secret);
    }
  command << QStringLiteral ("--format") << QStringLiteral ("json");
  for (const auto &argument : arguments)
    {
      command << QString::fromUtf8 (argument);
    }

  auto environment = launcher.environment ();
  environment.insert (QStringLiteral ("MCP_STORAGE_DIR"), storage_directory);
  environment.insert (
    QStringLiteral ("MCP_INSPECTOR_OAUTH_STATE_PATH"),
    storage_directory + QStringLiteral ("/oauth-state.json"));

  QProcess process;
  process.setProcessEnvironment (environment);
  InspectorRun run;
  run.arguments = command.join (QStringLiteral (" "));
  process.start (program, command);
  // The CLI never gets input: its standard input ends at once.
  process.closeWriteChannel ();
  run.finished = process.waitForFinished (to_msecs (kInspectorCallTimeout));
  if (!run.finished)
    {
      process.kill ();
      process.waitForFinished (to_msecs (kEndWait));
    }
  run.exit_code = process.exitCode ();
  run.standard_output = QString::fromUtf8 (process.readAllStandardOutput ());
  run.standard_error = QString::fromUtf8 (process.readAllStandardError ());
  return run;
}

} // namespace zrythm::e2e
