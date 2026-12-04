// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <system_error>

#include "structure/project/project_directory.h"
#include "structure/project/project_path_provider.h"
#include "utils/io_utils.h"
#include "utils/utf8_string.h"

#include <QDir>
#include <QFileInfo>

namespace zrythm::structure::project
{

DirectoryContent
classify_directory (const std::filesystem::path &dir)
{
  std::error_code ec;
  const auto      status = std::filesystem::status (dir, ec);
  // A path that cannot be inspected has no known status; a missing
  // path has the status not found
  if (!std::filesystem::status_known (status))
    return DirectoryContent::Unknown;
  if (!std::filesystem::exists (status))
    return DirectoryContent::NonExistent;
  if (!std::filesystem::is_directory (status))
    return DirectoryContent::OtherContent;

  const QString dir_path = utils::Utf8String::from_path (dir).to_qstring ();
  if (!QFileInfo (dir_path).isReadable ())
    return DirectoryContent::Unknown;

  // The platform resolves the file name, so its own case rules apply
  const QFileInfo project_file (QDir (dir_path).filePath (
    utils::Utf8String::from_path (
      ProjectPathProvider::get_path (
        ProjectPathProvider::ProjectPath::ProjectFile))
      .to_qstring ()));
  if (project_file.isFile ())
    return DirectoryContent::ContainsProjectFile;
  return QDir (dir_path).isEmpty ()
           ? DirectoryContent::Empty
           : DirectoryContent::OtherContent;
}

DirectoryContent
classify_save_target (
  const std::filesystem::path &parent_directory,
  const utils::Utf8String     &name)
{
  const auto target =
    utils::io::path_strip_trailing_separators (parent_directory)
    / name.to_path ();
  return classify_directory (target);
}

std::filesystem::path
resolve_project_directory (const std::filesystem::path &path)
{
  const QFileInfo file_info (utils::Utf8String::from_path (path).to_qstring ());
  const auto      directory =
    file_info.isDir ()
      ? file_info.absoluteFilePath ()
      : file_info.absoluteDir ().absolutePath ();
  return utils::Utf8String::from_qstring (directory).to_path ();
}

namespace
{

/** Returns @p path without trailing separators, as QFileInfo sees it. */
QFileInfo
file_info_of (const std::filesystem::path &path)
{
  return QFileInfo (
    utils::Utf8String::from_path (
      utils::io::path_strip_trailing_separators (path))
      .to_qstring ());
}

/** Returns the directory of @p file_info as an absolute path. */
std::filesystem::path
absolute_path_of (const QFileInfo &file_info)
{
  return utils::Utf8String::from_qstring (file_info.absoluteFilePath ())
    .to_path ();
}

/**
 * Returns whether @p file_info names the project file of its
 * directory.
 *
 * The file system compares the names: a file that exists is the
 * project file when the project file of its directory is that file.
 */
bool
names_project_file (const QFileInfo &file_info)
{
  const QFileInfo project_file (file_info.dir ().filePath (
    utils::Utf8String::from_path (
      ProjectPathProvider::get_path (
        ProjectPathProvider::ProjectPath::ProjectFile))
      .to_qstring ()));
  if (file_info.exists ())
    {
      return file_info.isFile () && project_file.isFile ()
             && file_info.canonicalFilePath () == project_file.canonicalFilePath ();
    }
  return file_info.fileName () == project_file.fileName ();
}

} // namespace

std::expected<std::filesystem::path, ProjectPathProblem>
find_project_directory (const std::filesystem::path &path)
{
  switch (classify_directory (path))
    {
    case DirectoryContent::NonExistent:
      return std::unexpected (ProjectPathProblem::Missing);
    case DirectoryContent::Unknown:
      return std::unexpected (ProjectPathProblem::CannotInspect);
    case DirectoryContent::Empty:
    case DirectoryContent::ContainsProjectFile:
    case DirectoryContent::OtherContent:
      break;
    }

  const auto file_info = file_info_of (path);
  // Only the project file of its directory names a project; any
  // other file would resolve to the directory that holds it
  if (!file_info.isDir () && !names_project_file (file_info))
    {
      return std::unexpected (ProjectPathProblem::NotADirectoryOrProjectFile);
    }
  const auto directory = absolute_path_of (file_info);
  const auto project_dir =
    file_info.isDir () ? directory : directory.parent_path ();
  switch (classify_directory (project_dir))
    {
    case DirectoryContent::ContainsProjectFile:
      return project_dir;
    case DirectoryContent::Unknown:
      return std::unexpected (ProjectPathProblem::CannotInspect);
    case DirectoryContent::NonExistent:
    case DirectoryContent::Empty:
    case DirectoryContent::OtherContent:
      break;
    }
  return std::unexpected (ProjectPathProblem::HoldsNoProjectFile);
}

std::expected<std::filesystem::path, ProjectPathProblem>
resolve_save_target (const std::filesystem::path &path)
{
  const auto file_info = file_info_of (path);
  // A file with another name would be treated as a directory
  if (
    file_info.exists () && !file_info.isDir ()
    && !names_project_file (file_info))
    {
      return std::unexpected (ProjectPathProblem::NotADirectoryOrProjectFile);
    }
  const auto directory = absolute_path_of (file_info);
  return !file_info.isDir () && names_project_file (file_info)
           ? directory.parent_path ()
           : directory;
}

} // namespace zrythm::structure::project
