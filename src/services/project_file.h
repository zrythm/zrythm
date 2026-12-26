// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <filesystem>
#include <string>

#include "utils/utf8_string.h"
#include "utils/version.h"

#include <QByteArray>
#include <QFuture>

#include <nlohmann/json.hpp>

namespace zrythm::structure::project
{
class Project;
class ProjectUiState;
}

namespace zrythm::undo
{
class UndoStack;
}

namespace zrythm::services
{

/**
 * @brief Writes a project to its directory.
 *
 * The project file is the JSON document of the project, compressed with
 * zstd. A save replaces the file with the new document in one step, so
 * the file holds either the previous or the new document at any time.
 * The class offers static methods only.
 */
class ProjectSaver
{
public:
  /**
   * Saves the project asynchronously to the specified directory.
   *
   * The project file is replaced only by a document that passes the
   * validation against the project schema.
   *
   * The engine keeps processing during the save. The recorded audio
   * that is still in memory is written as blocks, the blocks the
   * project references are collected and the project is serialized as
   * one event on the main thread. The blocks of the saved document
   * are then copied into the pool of @p path on a thread pool thread; a
   * save to the directory of the project copies nothing. The copy
   * reports its progress block by block and stops between two blocks
   * when the save is canceled.
   *
   * @param project The core project data to save.
   * @param ui_state The UI state to save.
   * @param undo_stack The undo history to save.
   * @param app_version Version of the application.
   * @param path The directory to save the project in (including the title).
   * @param is_backup True when the target is a backup: the pool copied
   *                  into the target directory is then pruned to the
   *                  blocks the saved document references.
   *
   * @return A QFuture that resolves to the project path on success.
   * @throw ZrythmException when the save cannot start. A failure during
   *        the save is stored in the returned future; waitForFinished()
   *        or result() rethrows it.
   *
   * @warning The returned future performs steps on the main thread
   *          via blocking invocations. Do NOT call waitForFinished()
   *          on the main thread without processing Qt events, as this will
   *          cause a deadlock. Instead:
   *          - Use QFutureWatcher with signals/slots, or
   *          - Process events while waiting (e.g., QEventLoop), or
   *          - Wait from a non-main thread
   */
  [[nodiscard]] static QFuture<QString> save (
    structure::project::Project              &project,
    const structure::project::ProjectUiState &ui_state,
    const undo::UndoStack                    &undo_stack,
    utils::Version                            app_version,
    const std::filesystem::path              &path,
    bool                                      is_backup);

  /**
   * @brief Creates the project directories.
   *
   * @param project_directory The root project directory.
   * @throw ZrythmException If the directories cannot be created.
   */
  static void
  make_project_dirs (const std::filesystem::path &project_directory);

  /**
   * Validates @p json against the project schema and replaces the file
   * at @p project_file_path with its compressed form.
   *
   * @param project_file_path The project file to write.
   * @param json The document of the project.
   * @throw ZrythmException When @p json fails the validation or when the
   *        file cannot be written. The file keeps its contents then.
   */
  static void write_project_file (
    const std::filesystem::path &project_file_path,
    const nlohmann::json        &json);

  /**
   * Compresses @p src with zstd.
   *
   * @param src The bytes to compress.
   * @return The compressed frame.
   * @throw ZrythmException When the compression fails.
   */
  [[nodiscard]] static QByteArray compress (const QByteArray &src);

  /**
   * Decompresses the zstd frame @p src.
   *
   * @param src The bytes to decompress.
   * @return The decompressed bytes.
   * @throw ZrythmException When @p src is not a zstd frame that stores
   *        the size of its data, when that size exceeds
   *        utils::compression::kDefaultMaxDecompressedSize, or when the
   *        decompression fails.
   */
  [[nodiscard]] static QByteArray decompress (const QByteArray &src);

  /**
   * Returns the uncompressed text representation of the saved project file.
   *
   * @param project_dir The project directory.
   *
   * @throw ZrythmException If an error occurs.
   */
  static std::string
  get_existing_uncompressed_text (const std::filesystem::path &project_dir);
};

/**
 * @brief Reads a project from its directory.
 *
 * Loading a project file has these steps: reading the compressed file,
 * decompressing it, parsing the JSON, validating it against the schema
 * and extracting the title. The parsed document is then deserialized
 * into the project objects. The class offers static methods only.
 */
class ProjectLoader
{
public:
  /**
   * @brief Result of a project load operation.
   */
  struct LoadResult
  {
    nlohmann::json        json;
    utils::Utf8String     title;
    std::filesystem::path project_directory;
  };

  /**
   * @brief Loads and validates a project from the specified directory.
   *
   * @param project_dir The project directory containing project.zpj
   * @return QFuture containing LoadResult with the parsed JSON and
   *         metadata. A failure is stored in the future; waitForFinished()
   *         or result() rethrows it.
   */
  [[nodiscard]] static QFuture<LoadResult>
  load_from_directory (const std::filesystem::path &project_dir);

  /**
   * @brief Reads and decompresses the project file.
   *
   * @param project_dir The project directory.
   * @return The decompressed JSON string.
   * @throw ZrythmException if reading or decompression fails.
   */
  static std::string
  get_uncompressed_project_text (const std::filesystem::path &project_dir);

  /**
   * @brief Parses JSON string and validates against schema.
   *
   * @param json_str The raw JSON string.
   * @return Parsed and validated JSON object.
   * @throw ZrythmException if parsing or validation fails.
   */
  static nlohmann::json parse_and_validate (const std::string &json_str);

  /**
   * @brief Extracts the project title from JSON metadata.
   *
   * @param j The validated JSON object.
   * @return The project title, or "Untitled" if not found.
   */
  static utils::Utf8String extract_title (const nlohmann::json &j);

  /**
   * @brief Deserializes the project data into the given objects.
   *
   * @param j The JSON to deserialize from.
   * @param project The project instance to populate.
   * @param ui_state The UI state instance to populate.
   * @param undo_stack The undo stack instance to populate.
   * @param source_project_dir The directory of the project file that @p j
   * was read from, when it differs from the directory of @p project. The
   * audio blocks of the sources are then copied from that directory's
   * pool into the pool of @p project. That directory is only read.
   * @throw ZrythmException on deserialization error.
   */
  static void deserialize (
    const nlohmann::json               &j,
    structure::project::Project        &project,
    structure::project::ProjectUiState &ui_state,
    undo::UndoStack                    &undo_stack,
    const std::filesystem::path        &source_project_dir = {});
};

}
