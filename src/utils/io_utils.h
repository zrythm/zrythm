// SPDX-FileCopyrightText: © 2018-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "zrythm-config.h"

#include <expected>
#include <filesystem>
#include <optional>
#include <system_error>

#include "utils/utf8_string.h"

#include <QTemporaryDir>
#include <QTemporaryFile>

namespace zrythm::utils::io
{
namespace fs = std::filesystem;

/**
 * @brief Get the path list separator as a string (":" or ";" on Windows).
 */
utils::Utf8String
get_path_separator_string ();

/**
 * @brief Get the path to the user's home directory.
 */
std::filesystem::path
get_home_path ();

std::filesystem::path
get_temp_path ();

/**
 * @brief Get the directory of the given file path.
 *
 * This function takes a file path as input and returns the directory
 * portion of the path.
 *
 * If the file path is a relative path, the directory portion will be
 * relative to the current working directory.
 *
 * @param filename The file path to get the directory for.
 * @return The directory portion of the file path.
 */
std::filesystem::path
get_dir (const std::filesystem::path &filename);

/**
 * @brief Makes directory with parents if doesn't exist.
 *
 * @throw ZrythmException Failed to make directory with parents.
 */
void
mkdir (const std::filesystem::path &dir);

/**
 * @brief Touches a file similar to UNIX touch.
 *
 * @return Whether successful.
 */
bool
touch_file (const std::filesystem::path &file_path);

std::filesystem::path
uri_to_file (const utils::Utf8String &uri);

/**
 * Strips extensions from given filename.
 */
std::filesystem::path
file_strip_ext (const std::filesystem::path &filename);

/**
 * Returns file extension or empty string if none.
 */
std::filesystem::path
file_get_ext (const std::filesystem::path &file);

/**
 * @brief Returns the path without trailing directory separators.
 *
 * A filesystem root keeps its single separator, and a path without a
 * trailing separator is returned unchanged.
 *
 * @param path The path to strip.
 * @return The path without trailing directory separators.
 */
std::filesystem::path
path_strip_trailing_separators (const std::filesystem::path &path);

/**
 * @brief Get the base name of a file path with the file extension.
 *
 * This function takes a file path as input and returns the base name of the
 * file with the file extension. For example, if the input is
 * "path/to/file.tar.gz", the output will be "file.tar.gz".
 *
 * @param filename The file path to get the base name for.
 * @return The base name of the file with the extension.
 */
std::filesystem::path
path_get_basename (const std::filesystem::path &filename);

/**
 * @brief Returns the base name of the given file path, without the last file
 * extension.
 *
 * This function takes a file path as input and returns the base name of the
 * file, excluding the last file extension (if any). For example, if the input
 * is "path/to/file.tar.gz", the function will return "file.tar".
 *
 * @param filename The file path to extract the base name from.
 * @return The base name of the file, without the last file extension.
 */
std::filesystem::path
path_get_basename_without_ext (const std::filesystem::path &filename);

/**
 * Returns the number of seconds since the epoch, or
 * -1 if failed.
 */
qint64
file_get_last_modified_datetime (const std::filesystem::path &filename);

Utf8String
file_get_last_modified_datetime_as_str (const std::filesystem::path &filename);

/**
 * @brief Removes the given file without throwing.
 *
 * @param path The path to the file to remove. Directories are rejected with
 * @c std::errc::is_a_directory.
 * @return True if the file was deleted, false if it did not exist, or the
 * underlying error code if removal failed.
 */
[[nodiscard]] std::expected<bool, std::error_code>
try_remove (const std::filesystem::path &path) noexcept;

/**
 * @brief Removes the given file.
 *
 * @param path The path to the file to remove. Directories are rejected.
 *
 * @throw ZrythmException If an error occurred while attempting to remove @ref
 * path.
 *
 * @return True if the file was deleted, false if it didn't exist.
 */
bool
remove (const std::filesystem::path &path);

/**
 * @brief Creates a temporary directory in the system's default temp directory.
 *
 * This function creates a new temporary directory using QTemporaryDir. If the
 * directory cannot be created, a ZrythmException is thrown.
 *
 * The directory will be auto-deleted when the QTemporaryDir object is
 * destroyed.
 *
 * Use path() to get the path of the temporary directory.
 *
 * @param template_path An optional template string ending in XXXXXX to use for
 * the temporary directory.
 * @param in_temp_dir Whether to create the directory in the system's default
 * temp directory. If false, @p template_path must be absolute.
 * @return The QTemporaryDir object.
 * @throw ZrythmException if the temporary directory cannot be created.
 */
std::unique_ptr<QTemporaryDir>
make_tmp_dir (
  std::optional<QString> template_path = std::nullopt,
  bool                   in_temp_dir = true);

/**
 * @see make_tmp_dir
 */
inline std::unique_ptr<QTemporaryDir>
make_tmp_dir_at_path (const std::filesystem::path &absolute_template_path)
{
  return make_tmp_dir (
    Utf8String::from_path (absolute_template_path).to_qstring (), false);
}

/**
 * @brief Creates a temporary file and opens it for reading and writing.
 *
 * The file name is unique. The last "XXXXXX" (six or more "X" characters)
 * in the file name part of @p template_path is replaced with generated
 * characters. Without it, the generated part is appended to the file name.
 * The file is created with mode 0600 on POSIX and is removed when the
 * returned object is destroyed.
 *
 * @param template_path An optional template for the file name.
 * @param in_temp_dir Whether to create the file in the system's default temp
 * directory. If false, @p template_path must be absolute.
 * @return The QTemporaryFile object, open for reading and writing.
 * @throw ZrythmException if the temporary file cannot be created.
 *
 * @note QTemporaryFile::rename() moves the file to its final name and leaves
 * auto-remove on. Call setAutoRemove(false) after it succeeds, otherwise the
 * renamed file is removed when the object is destroyed.
 */
std::unique_ptr<QTemporaryFile>
make_tmp_file (
  std::optional<utils::Utf8String> template_path = std::nullopt,
  bool                             in_temp_dir = true);

/**
 * Removes a dir, optionally forcing deletion.
 *
 * For safety reasons, this only accepts an absolute path with length greater
 * than 20 if forced.
 *
 * @return Whether successful.
 */
bool
rmdir (const std::filesystem::path &path, bool force);

/**
 * @brief
 *
 * @param _dir
 * @throw ZrythmException If @ref dir cannot be opened.
 */
std::vector<std::filesystem::path>
get_files_in_dir_as_basenames (const std::filesystem::path &_dir);

/**
 * Returns a list of the files in the given directory as absolute paths.
 *
 * @param dir The directory to look for.
 *
 * @throw ZrythmException If @ref dir cannot be opened.
 */
std::vector<std::filesystem::path>
get_files_in_dir_ending_in (
  const std::filesystem::path            &_dir,
  bool                                    recursive,
  const std::optional<utils::Utf8String> &end_string);

/**

* Returns a list of the files in the given directory.
 *
 * @see io_get_files_in_dir_ending_in().
 * @throw ZrythmException If @ref dir cannot be opened.
 */
std::vector<std::filesystem::path>
get_files_in_dir (const std::filesystem::path &_dir);

/**
 * Copies a directory.
 *
 * @note This will not work if @p destdir has a file with the same filename
 * as a directory in @p srcdir.
 *
 * @see
 * https://stackoverflow.com/questions/16453739/how-do-i-recursively-copy-a-directory-using-vala
 *
 * @throw ZrythmException on error.
 */
void
copy_dir (
  const std::filesystem::path &destdir,
  const std::filesystem::path &srcdir,
  bool                         follow_symlinks,
  bool                         recursive);

/**
 * @brief Copies a file from a source path to a destination path.
 *
 * This function copies the contents of the file at the `srcfile` path to the
 * file at the `destfile` path. If the copy operation fails, a `ZrythmException`
 * is thrown with a detailed error message.
 *
 * @param destfile The destination file path.
 * @param srcfile The source file path.
 * @throw ZrythmException If the file copy operation fails.
 */
void
copy_file (
  const std::filesystem::path &destfile,
  const std::filesystem::path &srcfile);

/**
 * Returns a newly allocated path that is either
 * a copy of the original path if the path does
 * not exist, or the original path appended with
 * (n), where n is a number.
 *
 * Example: "myfile" -> "myfile (1)"
 */
std::filesystem::path
get_next_available_filepath (const std::filesystem::path &filepath);

/**
 * @brief Returns whether the given text works as a file name.
 *
 * A file name must be usable as a single path segment on every
 * supported platform. It must contain at least one non-whitespace
 * character, no path separators, no control characters, and none of
 * the characters reserved on Windows (<>:"|?*). It must not be "." or
 * "..", must not end with a period or space (both are stripped by
 * Windows), must be at most 255 bytes long when encoded as UTF-8, and
 * the part before its first period must not be one of the device names
 * reserved by Windows (CON, PRN, AUX, NUL, COM1-COM9, LPT1-LPT9),
 * matched without regard to case.
 */
[[nodiscard]] bool
is_valid_file_name (std::string_view name);

#ifdef _WIN32
/**
 * @brief Returns the registry value for the given key in Zrythm's registry path.
 */
utils::Utf8String
get_registry_string_val (const utils::Utf8String &key);
#endif

/**
 * Returns the path of the executable file of the current process.
 */
[[nodiscard]] std::filesystem::path
get_current_executable_path ();

/**
 * Returns the macOS app bundle that holds the resources and the helper
 * apps of the process running from @p executable_path.
 *
 * An executable in the MacOS directory of an app bundle belongs to that
 * bundle. An app bundle in the Helpers directory of another app bundle is
 * a helper app and belongs to the enclosing bundle. Every other
 * executable belongs to no bundle.
 *
 * @return The bundle path, or an empty path when the executable does not
 * run from an app bundle.
 */
[[nodiscard]] std::filesystem::path
get_host_app_bundle_dir (const std::filesystem::path &executable_path);

/**
 * Returns whether the file/dir exists.
 */
bool
path_exists (const std::filesystem::path &path);

bool
is_file_hidden (const std::filesystem::path &file);

/**
 * Do cp --reflink from @ref src to @ref dest.
 *
 * @return Whether successful.
 */
[[nodiscard]] bool
reflink_file (
  const std::filesystem::path &dest,
  const std::filesystem::path &src);

/**
 * @brief Reads the contents of a file into a QByteArray.
 *
 * @param path
 * @return QByteArray
 * @throw ZrythmException on error.
 */
[[nodiscard]] QByteArray
read_file_contents (const std::filesystem::path &path);

/**
 * @brief Replaces the file at @p path with @p size bytes from @p
 * contents.
 *
 * The bytes go to a temporary file in the directory of @p path, which
 * is written to the disk and then moved onto @p path. An existing file
 * at @p path keeps its permissions. When the bytes cannot be written or
 * the file cannot be replaced, the call throws and a file at @p path
 * keeps its contents. On Windows the file cannot be replaced while
 * another handle holds it open.
 *
 * @param path The file to write to.
 * @param contents The bytes to write.
 * @param size The number of bytes in @p contents.
 * @throw ZrythmException When the file cannot be written.
 */
void
set_file_contents (
  const std::filesystem::path &path,
  const char *                 contents,
  size_t                       size);

/**
 * @brief Writes the string to the file.
 *
 * @param file_path The file to write to.
 * @param data The string to write.
 * @throw ZrythmException When the file cannot be written.
 *
 * @see set_file_contents (const std::filesystem::path &, const char *, size_t)
 */
void
set_file_contents (
  const std::filesystem::path &file_path,
  const utils::Utf8String     &data);

/**
 * @brief Splits a string of paths separated by the system's list separator
 * character.
 *
 * This function takes a string of paths separated by the system's list
 * separator character (e.g. ';' on Windows, ':' on Unix-like systems) and
 * splits it into a
 */
QStringList
split_paths (const QString &paths);

}; // namespace zrythm::utils::io
