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
  // A missing path reports ENOENT both as an error code and as a
  // not-found status, so the status decides first
  if (!std::filesystem::exists (status))
    return DirectoryContent::NonExistent;
  if (ec)
    return DirectoryContent::Unknown;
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

} // namespace zrythm::structure::project
