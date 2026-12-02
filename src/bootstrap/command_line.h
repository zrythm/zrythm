// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <chrono>
#include <expected>
#include <filesystem>
#include <optional>

#include <QCommandLineParser>
#include <QString>

class QCoreApplication;

/**
 * @addtogroup bootstrap
 *
 * @{
 */

namespace zrythm::bootstrap::command_line
{

/**
 * @brief Delay between the end of startup and the quit of
 * --quit-after-startup.
 */
inline constexpr auto kQuitAfterStartupDelay = std::chrono::seconds{ 5 };

/**
 * @brief Time that a host gives startup to finish.
 *
 * A host that applies the limit quits with EXIT_FAILURE when startup
 * is not finished after this time. Each host states when it applies
 * the limit.
 */
inline constexpr auto kStartupTimeLimit = std::chrono::seconds{ 60 };

/**
 * @brief What the command line of a host asks for.
 */
struct Request
{
  /**
   * Directory of the project to open, from --project or a project
   * argument. A path that is not an existing directory is taken as a
   * project file and resolves to its directory.
   */
  std::optional<std::filesystem::path> project_to_open;

  /** Parent directory of the project to create, from --new-project. */
  std::optional<std::filesystem::path> new_project_parent_dir;

  /**
   * Directory of the project the new project is created from, from
   * --new-project-with-template.
   */
  std::optional<std::filesystem::path> new_project_template_dir;

  /** Script to run once the requested project is loaded, from --script. */
  std::optional<std::filesystem::path> script_file;

  /**
   * Directory that holds the settings, data and caches of the run, from
   * --user-data-dir.
   */
  std::optional<std::filesystem::path> user_data_dir;

  /** Whether the engine runs on the dummy audio and MIDI hardware. */
  bool dummy_engine{};

  /** Whether the host quits a fixed delay after startup. */
  bool quit_after_startup{};
};

/** Returns whether @p request asks for a project to open or to create. */
[[nodiscard]] bool
requests_project (const Request &request);

/**
 * @brief Adds the options of the hosts to @p parser: the help, the
 * version and the options of the request.
 */
void
add_options (QCommandLineParser &parser);

/**
 * @brief Returns what @p parser asks for.
 *
 * Every path of the request is absolute: a relative path on the
 * command line is taken from the working directory.
 *
 * @return The request, or the message of the first rule the command
 * line breaks. --script takes one non-empty file and needs a project
 * to open or create. --project takes one non-empty project and cannot
 * be combined with a project argument or --new-project. A project
 * argument cannot be empty or blank. --new-project takes one non-empty
 * directory, and --new-project-with-template takes one and needs
 * --new-project. --user-data-dir takes one non-empty directory.
 */
[[nodiscard]] std::expected<Request, QString>
read (const QCommandLineParser &parser);

/**
 * @brief Reads the command line of @p app.
 *
 * Sets the application name, version and organization of @p app: the
 * --version output and the location of the settings use them. Then
 * adds the options, processes the arguments of @p app and reads them.
 *
 * @return What the command line asks for.
 *
 * --help and --version print to the standard output and end the
 * process with EXIT_SUCCESS. A command line that read() refuses
 * prints its message to the standard error and ends the process with
 * EXIT_FAILURE.
 */
[[nodiscard]] Request
parse (QCoreApplication &app);

/**
 * @brief Runs the installation check when the command line of the
 * process holds --verify-installation.
 *
 * Prints the result of the check to the standard output or to the
 * standard error.
 *
 * @param argc The number of the arguments of the process.
 * @param argv The arguments of the process.
 * @return The exit status of the process after the check ran, or no
 * value when the option is not on the command line.
 *
 * The check needs no application object. Run it before the
 * application object exists: the application object needs what the
 * check verifies.
 */
[[nodiscard]] std::optional<int>
run_installation_check (int argc, char ** argv);

} // namespace zrythm::bootstrap::command_line

/**
 * @}
 */
