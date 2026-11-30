// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <chrono>
#include <expected>
#include <filesystem>
#include <optional>

#include <QCommandLineParser>
#include <QString>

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
 * @brief Time that --quit-after-startup gives startup to finish.
 *
 * The host quits with EXIT_FAILURE when startup is not finished after
 * this time.
 */
inline constexpr auto kStartupTimeLimit = std::chrono::seconds{ 60 };

/**
 * @brief What the command line of a host asks for.
 */
struct Request
{
  /**
   * Directory of the project to open, from --project or a project
   * argument. A project file resolves to its directory.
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
   * --user-data-dir. A relative path is taken from the working
   * directory.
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
 * @brief Checks the options of @p parser.
 *
 * --new-project takes one non-empty directory, and it cannot be
 * combined with --project or a project argument. The value of
 * --project and a project argument cannot be empty or blank. --script
 * takes one non-empty file and needs a project to open or create.
 *
 * @return The message of the first rule the command line breaks, or
 * success.
 */
[[nodiscard]] std::expected<void, QString>
validate (const QCommandLineParser &parser);

/**
 * @brief Returns what @p parser asks for.
 *
 * Call it on a parser that validate () accepted. A relative path is
 * taken from the working directory.
 */
[[nodiscard]] Request
read (const QCommandLineParser &parser);

} // namespace zrythm::bootstrap::command_line

/**
 * @}
 */
