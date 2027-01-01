// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
#include <filesystem>

#include <QString>

namespace zrythm::capture
{

/**
 * @brief The directories of a run below its state directory.
 */
struct StateDirectories
{
  /** @brief The home directory of the run. */
  std::filesystem::path home;
  /** @brief The directory of the settings, the data and the caches. */
  std::filesystem::path user_data;
  /** @brief The directory in which the project is created. */
  std::filesystem::path projects;
};

/**
 * @brief Returns the directories of a run below @p state_dir.
 */
[[nodiscard]] StateDirectories
make_state_directories (const std::filesystem::path &state_dir);

/**
 * @brief Sets the environment variables that make the pixels of a capture
 * the same on every system.
 *
 * The run uses the xcb platform, a scale factor of 1, a font DPI of 96
 * and gray text antialiasing.
 * @p fontconfig_file names the font configuration of the run. The home
 * directory and the XDG directories of the run lie below @p directories,
 * and they are created when they are missing. Variables that select
 * another platform, another Quick backend, another render loop, another
 * style of the controls, another platform theme, another scale or another
 * way to round a scale are removed.
 *
 * This must run before a QGuiApplication is constructed, because the
 * application reads the environment when it starts.
 *
 * @param directories The directories of the run.
 * @param fontconfig_file The font configuration file of the run.
 * @return Nothing, or the reason when a directory was not created.
 */
std::expected<void, QString>
pin_environment (
  const StateDirectories      &directories,
  const std::filesystem::path &fontconfig_file);

} // namespace zrythm::capture
