// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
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

/** @brief Why a path does not name the project a caller asked for. */
enum class ProjectPathProblem
{
  /** The path does not exist. */
  Missing,
  /** The path cannot be inspected. */
  CannotInspect,
  /** The path is a file whose name is not the one of a project file. */
  NotADirectoryOrProjectFile,
  /** The directory holds no project file. */
  HoldsNoProjectFile,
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

/**
 * @brief Returns the directory of the project that @p path names, when
 * a project can be opened from it.
 *
 * @p path names the directory of the project or the project file in
 * it. The file system compares the file names: a file is the project
 * file when the project file of its directory is that file. A
 * relative path is taken from the working directory, and the result
 * is absolute.
 *
 * @return The project directory, or the problem of the path.
 */
[[nodiscard]] std::expected<std::filesystem::path, ProjectPathProblem>
find_project_directory (const std::filesystem::path &path);

/**
 * @brief Returns the directory that @p path names as the target of a
 * save.
 *
 * An existing directory is the target. A path named like a project
 * file names the directory that holds it, also when it does not
 * exist. Any other path is the directory of the saved copy. A
 * relative path is taken from the working directory, and the result
 * is absolute.
 *
 * @return The target directory, or NotADirectoryOrProjectFile when
 * @p path is an existing file with another name.
 */
[[nodiscard]] std::expected<std::filesystem::path, ProjectPathProblem>
resolve_save_target (const std::filesystem::path &path);

} // namespace zrythm::structure::project
