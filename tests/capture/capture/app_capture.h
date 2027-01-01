// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
#include <filesystem>

#include <QString>

namespace zrythm::capture
{

/**
 * @brief One run of the application that captures one figure.
 */
struct FigureCaptureRequest
{
  /** @brief The definition file of the figure. */
  std::filesystem::path definition_file;
  /** @brief The directory of the figures. The name of the figure is the
   * path of the definition file below it. */
  std::filesystem::path definitions_root;
  /**
   * @brief The directory that holds everything the run writes: the user
   * data, the project and the home directory.
   */
  std::filesystem::path state_dir;
  /** @brief The file the image of the figure is written to. */
  std::filesystem::path output;
  /** @brief The font configuration file of the run. */
  std::filesystem::path fontconfig_file;
};

/**
 * @brief Runs the real application for the figure of @p request and writes
 * its image to the output file of @p request.
 *
 * The environment of the run is pinned with pin_environment(), and the
 * settings of the figure are written to the user data directory of the
 * run, before the application starts. The application then creates a
 * new project in the project directory of the run, the script of the
 * figure puts the project in its state, the steps of the figure run on
 * the project window, and the image of the window is written. The caret
 * of a text input does not blink, and the image is taken after the
 * settle time of the figure and after the asynchronous loaders of the
 * interface created their items. No tooltip is open when the image is
 * taken.
 *
 * @param request The run.
 * @return EXIT_SUCCESS when the image was written. EXIT_FAILURE when
 * the environment, the definition, the state or the capture failed, or
 * when the application ended with a status other than EXIT_SUCCESS. The
 * reason is written to the standard error.
 */
int
run_figure_capture (const FigureCaptureRequest &request);

} // namespace zrythm::capture
