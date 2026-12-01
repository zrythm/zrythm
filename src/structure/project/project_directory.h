// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <filesystem>

#include "utils/utf8_string.h"

namespace zrythm::structure::project
{

/**
 * @brief What a candidate project directory contains.
 */
enum class DirectoryContent
{
  /** The path does not exist. */
  NonExistent,
  /** The directory exists and holds no entries. */
  Empty,
  /** The directory holds a project file. */
  ContainsProjectFile,
  /**
   * The path cannot be adopted as a project directory: it holds
   * unrelated files, or it is not a directory.
   */
  OtherContent,
  /** The path could not be inspected, for example because of a missing
   * permission. */
  Unknown,
};

/**
 * @brief Reports what the given directory contains.
 *
 * @param dir Candidate project directory.
 * @return The directory's content class. A filesystem error during the
 * check maps to Unknown.
 */
[[nodiscard]] DirectoryContent
classify_directory (const std::filesystem::path &dir);

/**
 * @brief Classifies the project directory that parent-directory/name
 * names.
 *
 * A trailing separator on the parent directory is ignored.
 *
 * @param parent_directory Directory the project directory would be
 * created in.
 * @param name Project name, used as the project directory's name.
 * @return The content class of the target directory.
 */
[[nodiscard]] DirectoryContent
classify_save_target (
  const std::filesystem::path &parent_directory,
  const utils::Utf8String     &name);

/**
 * @brief Returns the directory of the project that @p path names.
 *
 * @p path stays as it is when it names an existing directory. Anything
 * else is taken as a project file and resolves to the directory that
 * holds it. A relative path is taken from the working directory, and
 * the result is absolute.
 */
[[nodiscard]] std::filesystem::path
resolve_project_directory (const std::filesystem::path &path);

} // namespace zrythm::structure::project
