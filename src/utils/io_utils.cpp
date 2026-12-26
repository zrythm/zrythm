// SPDX-FileCopyrightText: © 2018-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense
/*
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 * ---
 *
 *  Copyright 2000 Red Hat, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this library; if not, see <http://www.gnu.org/licenses/>.
 *
 * SPDX-FileCopyrightText: 2000 Red Hat, Inc.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * ---
 */

#include "zrythm-config.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>

#include "utils/format_qt.h"

#include "utils/exceptions.h"
#include "utils/logger.h"

#include <QStringList>

using zrythm::utils::ZrythmException;

#ifdef __linux__
#  include <sys/ioctl.h>
#  include <sys/stat.h>
#  include <sys/types.h>

#  include <fcntl.h>
#  include <linux/fs.h>
#  include <unistd.h>
#endif

#ifdef _WIN32
#  include <windows.h>
#endif

#include <fmt/std.h>

#include "utils/datetime.h"
#include "utils/format_juce.h"
#include "utils/io_utils.h"
#include "utils/utf8_string.h"

#include <QSaveFile>
#include <QUrl>

#include <fmt/format.h>
#include <juce_core/juce_core.h>

namespace zrythm::utils::io
{

utils::Utf8String
get_path_separator_string ()
{
  return utils::Utf8String::from_utf8_encoded_string (
    std::string{ QDir::listSeparator ().toLatin1 () });
}

std::filesystem::path
get_home_path ()
{
  return Utf8String::from_qstring (QDir::homePath ()).to_path ();
}

std::filesystem::path
get_temp_path ()
{
  return Utf8String::from_qstring (QDir::tempPath ()).to_path ();
}

std::filesystem::path
get_dir (const std::filesystem::path &filename)
{
  return Utf8String::from_qstring (
           QFileInfo (Utf8String::from_path (filename).to_qstring ())
             .absolutePath ())
    .to_path ();
}

std::filesystem::path
uri_to_file (const utils::Utf8String &uri)
{
  auto url = QUrl (uri.to_qstring ());
  if (!url.isValid ())
    {
      throw ZrythmException (fmt::format ("Failed to parse URI '{}'", uri));
    }
  return utils::Utf8String::from_qstring (url.toLocalFile ()).to_path ();
}

void
mkdir (const std::filesystem::path &dir)
{
  // this is called during logger instantiation so check if logger exists
  if (is_logging_initialized ())
    {
      z_debug ("Creating directory: {}", dir);
    }
  std::error_code ec;
  if (!fs::create_directories (dir, ec))
    {
      if (ec.value () == 0) // Directory already exists
        {
          return;
        }
      throw ZrythmException (
        fmt::format (
          "Failed to make directory {} with parents: {}", dir, ec.message ()));
    }
}

std::filesystem::path
file_get_ext (const std::filesystem::path &filename)
{
  if (filename.has_extension ())
    {
      auto ret = filename.extension ();
      // remove the dot
      return { utils::Utf8String::from_path (ret).to_u8_string ().substr (1) };
    }
  return "";
}

bool
touch_file (const std::filesystem::path &file_path)
{
  juce::File file (utils::Utf8String::from_path (file_path).to_juce_file ());
  if (file.exists ())
    {
      // Update the file's modification time to the current time
      return file.setLastModificationTime (juce::Time::getCurrentTime ());
    }
  else
    {
      // Create a new empty file
      return file.replaceWithData (nullptr, 0);
    }
}

std::filesystem::path
path_strip_trailing_separators (const std::filesystem::path &path)
{
  auto stripped = path;
  while (stripped.filename ().empty () && stripped != stripped.root_path ())
    {
      stripped = stripped.parent_path ();
    }
  return stripped;
}

std::filesystem::path
file_strip_ext (const std::filesystem::path &filename)
{
  const auto stripped = path_strip_trailing_separators (filename);
  return stripped.parent_path () / stripped.stem ();
}
std::filesystem::path
path_get_basename (const std::filesystem::path &filename)
{
  return path_strip_trailing_separators (filename).filename ();
}

std::filesystem::path
path_get_basename_without_ext (const std::filesystem::path &filename)
{
  return path_strip_trailing_separators (filename).stem ();
}

qint64
file_get_last_modified_datetime (const std::filesystem::path &filename)
{
  juce::File file (utils::Utf8String::from_path (filename).to_juce_file ());
  if (file.exists ())
    {
      return file.getLastModificationTime ().toMilliseconds () / 1000;
    }
  z_info ("Failed to get last modified for {}", filename);
  return -1;
}

Utf8String
file_get_last_modified_datetime_as_str (const std::filesystem::path &filename)
{
  qint64 secs = file_get_last_modified_datetime (filename);
  if (secs == -1)
    return {};

  return datetime::epoch_to_str (secs, u8"%Y-%m-%d %H:%M:%S");
}

std::expected<bool, std::error_code>
try_remove (const std::filesystem::path &path) noexcept
{
  std::error_code status_ec;
  const auto      status = fs::symlink_status (path, status_ec);
  if (status_ec)
    {
      if (status_ec == std::errc::no_such_file_or_directory)
        {
          return false;
        }
      return std::unexpected (status_ec);
    }
  if (status.type () == fs::file_type::not_found)
    {
      return false;
    }
  if (fs::is_directory (status))
    {
      return std::unexpected (std::make_error_code (std::errc::is_a_directory));
    }

  std::error_code remove_ec;
  const bool      removed = fs::remove (path, remove_ec);
  if (remove_ec)
    {
      return std::unexpected (remove_ec);
    }
  return removed;
}

bool
remove (const std::filesystem::path &path)
{
  z_debug ("Removing {}...", path);

  const auto removed = try_remove (path);
  if (!removed.has_value ())
    {
      throw ZrythmException (
        fmt::format (
          "Failed to remove '{}': {}", path, removed.error ().message ()));
    }
  return *removed;
}

bool
rmdir (const std::filesystem::path &path, bool force)
{

  if (!path.is_absolute () || !fs::exists (path) || !fs::is_directory (path))
    {
      z_warning ("refusing to remove {}", path);
      return false;
    }
  z_info ("Removing {}{}", path, force ? " recursively" : "");

  if (force)
    {
      const auto path_str = Utf8String::from_path (path);
      z_return_val_if_fail (path_str.str ().length () > 20, false);
      juce::File dir (path_str.to_juce_string ());
      return dir.deleteRecursively ();
    }

  std::error_code ec;
  std::filesystem::remove (path, ec);
  return !ec;
}

/**
 * Appends files to the given array from the given dir if they end in the given
 * string.
 *
 * @param opt_end_string If empty, appends all files.
 */
static void
append_files_from_dir_ending_in (
  std::vector<std::filesystem::path>     &files,
  bool                                    recursive,
  const std::filesystem::path            &_dir,
  const std::optional<utils::Utf8String> &opt_end_string)
{
  auto directory = utils::Utf8String::from_path (_dir).to_juce_file ();

  if (!directory.isDirectory ())
    {
      throw ZrythmException (
        fmt::format ("'{}' is not a directory (or doesn't exist)", _dir));
    }

  for (
    const auto &file : juce::RangedDirectoryIterator (
      directory, recursive,
      opt_end_string
        ? utils::Utf8String (u8"*").to_juce_string ()
            + (*opt_end_string).to_juce_string ()
        : juce::String::fromUTF8 ("*"),
      juce::File::findFiles))
    {
      files.push_back (
        Utf8String::from_juce_string (file.getFile ().getFullPathName ())
          .to_path ());
    }
}

std::vector<std::filesystem::path>
get_files_in_dir (const std::filesystem::path &_dir)
{
  return get_files_in_dir_ending_in (_dir, false, std::nullopt);
}

void
copy_dir (
  const std::filesystem::path &destdir,
  const std::filesystem::path &srcdir,
  bool                         follow_symlinks,
  bool                         recursive)
{
  z_debug (
    "attempting to copy dir '{}' to '{}' (recursive: {})", srcdir, destdir,
    recursive);

  QDir src_dir (Utf8String::from_path (srcdir).to_qstring ());
  QDir dest_dir (Utf8String::from_path (destdir).to_qstring ());

  if (!src_dir.exists ())
    {
      throw ZrythmException (
        fmt::format ("Failed opening directory '{}'", srcdir));
    }

  if (!dest_dir.exists ())
    {
      mkdir (destdir);
    }

  const auto entries =
    src_dir.entryInfoList (QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);

  for (const auto &entry : entries)
    {
      const auto dest_path = dest_dir.filePath (entry.fileName ());
      const auto src_path = entry.filePath ();

      /* recurse if necessary */
      if (entry.isDir ())
        {
          if (recursive)
            {
              copy_dir (
                Utf8String::from_qstring (dest_path).to_path (),
                Utf8String::from_qstring (src_path).to_path (), follow_symlinks,
                recursive);
            }
        }
      /* otherwise if not dir, copy file */
      else
        {
          // not following symlinks unimplemented
          z_return_if_fail (!follow_symlinks);

          if (!QFile::copy (src_path, dest_path))
            {
              throw ZrythmException (
                fmt::format (
                  "Failed copying file {} to {}", src_path, dest_path));
            }
        }
    }
}

void
copy_file (
  const std::filesystem::path &destfile,
  const std::filesystem::path &srcfile)
{
  auto src_file = QFile (srcfile);
  if (!src_file.copy (destfile))
    {
      throw ZrythmException (
        fmt::format (
          "Failed to copy '{}' to '{}': {}", Utf8String::from_path (srcfile),
          Utf8String::from_path (destfile), src_file.errorString ()));
    }
}

std::vector<std::filesystem::path>
get_files_in_dir_as_basenames (const std::filesystem::path &_dir)
{
  return get_files_in_dir (_dir)
         | std::views::transform ([] (const std::filesystem::path &path) {
             return path_get_basename (path);
           })
         | std::ranges::to<std::vector> ();
}

std::vector<std::filesystem::path>
get_files_in_dir_ending_in (
  const std::filesystem::path            &_dir,
  bool                                    recursive,
  const std::optional<utils::Utf8String> &end_string)
{
  std::vector<std::filesystem::path> arr;
  append_files_from_dir_ending_in (arr, recursive, _dir, end_string);
  return arr;
}

std::filesystem::path
get_next_available_filepath (const std::filesystem::path &filepath)
{
  int  i = 1;
  auto file_without_ext = file_strip_ext (filepath);
  auto file_ext = file_get_ext (filepath);
  auto new_path = filepath;
  while (path_exists (new_path))
    {
      if (fs::is_directory (new_path))
        {
          new_path = utils::Utf8String::from_utf8_encoded_string (
            fmt::format ("{} ({})", filepath, i++));
        }
      else
        {
          new_path = utils::Utf8String::from_utf8_encoded_string (
            fmt::format ("{} ({}).{}", file_without_ext, i++, file_ext));
        }
    }

  return new_path;
}

std::unique_ptr<QTemporaryDir>
make_tmp_dir (std::optional<QString> template_str, bool in_temp_dir)
{
  std::unique_ptr<QTemporaryDir> ret;
  if (template_str)
    {
      QString path =
        in_temp_dir ? QDir::tempPath () + QDir::separator () : QString ();
      ret = std::make_unique<QTemporaryDir> (path + *template_str);
    }
  else
    {
      ret = std::make_unique<QTemporaryDir> ();
    }
  if (!ret->isValid ())
    {
      throw ZrythmException ("Failed to create temporary directory");
    }
  return ret;
}

std::unique_ptr<QTemporaryFile>
make_tmp_file (std::optional<utils::Utf8String> template_path, bool in_temp_dir)
{
  std::unique_ptr<QTemporaryFile> ret;
  QString                         path;
  if (template_path)
    {
      path = in_temp_dir ? QDir::tempPath () + QDir::separator () : QString ();
      path += (*template_path).to_qstring ();
      ret = std::make_unique<QTemporaryFile> (path);
    }
  else
    {
      ret = std::make_unique<QTemporaryFile> ();
    }
  if (!ret->open ())
    {
      throw ZrythmException (
        template_path
          ? fmt::format (
              "Failed to create temporary file '{}'",
              Utf8String::from_qstring (path))
          : std::string ("Failed to create temporary file"));
    }
  return ret;
}

bool
is_valid_file_name (std::string_view name)
{
  // Path separators and the characters Windows forbids in file names
  if (name.find_first_of ("/\\<>:\"|?*") != std::string_view::npos)
    return false;

  // Control characters
  const auto is_control_char = [] (char c) {
    return static_cast<unsigned char> (c) < 0x20 || c == '\x7f';
  };
  if (std::ranges::any_of (name, is_control_char))
    return false;

  const auto qname = Utf8String::from_utf8_encoded_string (name).to_qstring ();
  if (qname.trimmed ().isEmpty () || qname == "." || qname == "..")
    return false;

  // 255 bytes is the longest single name on the filesystems Zrythm
  // supports (NAME_MAX on GNU/Linux and macOS, 255 characters on Windows)
  if (qname.toUtf8 ().size () > 255)
    return false;

  // Windows also reserves these names as the part before the first
  // period
  static const QStringList windows_device_names = {
    QStringLiteral ("con"),  QStringLiteral ("prn"),  QStringLiteral ("aux"),
    QStringLiteral ("nul"),  QStringLiteral ("com1"), QStringLiteral ("com2"),
    QStringLiteral ("com3"), QStringLiteral ("com4"), QStringLiteral ("com5"),
    QStringLiteral ("com6"), QStringLiteral ("com7"), QStringLiteral ("com8"),
    QStringLiteral ("com9"), QStringLiteral ("lpt1"), QStringLiteral ("lpt2"),
    QStringLiteral ("lpt3"), QStringLiteral ("lpt4"), QStringLiteral ("lpt5"),
    QStringLiteral ("lpt6"), QStringLiteral ("lpt7"), QStringLiteral ("lpt8"),
    QStringLiteral ("lpt9"),
  };
  if (
    windows_device_names.contains (
      qname.section (u'.', 0, 0), Qt::CaseInsensitive))
    return false;

  // Windows strips a trailing period or space, which makes two names
  // collide
  return !qname.endsWith (u'.') && !qname.endsWith (u' ');
}

#ifdef _WIN32
utils::Utf8String
get_registry_string_val (const utils::Utf8String &key)
{
  auto full_path = fmt::format (
    R"(HKEY_LOCAL_MACHINE\Software\{}\{}\Settings\{})", PROGRAM_NAME,
    PROGRAM_NAME, key);
  auto value = juce::WindowsRegistry::getValue (
    utils::Utf8String::from_utf8_encoded_string (full_path).to_juce_string ());

  if (!value.isEmpty ())
    {
      z_info ("reg value: {}", value);
      return utils::Utf8String::from_juce_string (value);
    }

  z_warning ("reg value not found: {}", full_path);
  return {};
}
#endif

std::filesystem::path
get_current_executable_path ()
{
  return Utf8String::from_juce_string (
           juce::File::getSpecialLocation (juce::File::currentExecutableFile)
             .getFullPathName ())
    .to_path ();
}

std::filesystem::path
get_host_app_bundle_dir (const std::filesystem::path &executable_path)
{
  const auto macos_dir = executable_path.parent_path ();
  if (macos_dir.filename () != u8"MacOS")
    return {};
  const auto contents_dir = macos_dir.parent_path ();
  if (contents_dir.filename () != u8"Contents")
    return {};
  auto       bundle_dir = contents_dir.parent_path ();
  const auto container_dir = bundle_dir.parent_path ();
  if (
    container_dir.filename () == u8"Helpers"
    && container_dir.parent_path ().filename () == u8"Contents")
    return container_dir.parent_path ().parent_path ();
  return bundle_dir;
}

bool
path_exists (const std::filesystem::path &path)
{
  return fs::exists (path);
}

bool
reflink_file (const std::filesystem::path &dest, const std::filesystem::path &src)
{
#ifdef __linux__
  // whether the destination exists before this call (a pre-existing file
  // must not be removed on failure)
  std::error_code exists_ec;
  const bool      dest_existed = std::filesystem::exists (dest, exists_ec);
  if (exists_ec)
    {
      z_warning ("Failed to stat {}: {}", dest, exists_ec.message ());
      return false;
    }
  int src_fd = open (src.c_str (), O_RDONLY);
  if (src_fd == -1)
    {
      z_warning ("Failed to open source file {}", src);
      return false;
    }
  int dest_fd = open (dest.c_str (), O_RDWR | O_CREAT, 0644);
  if (dest_fd == -1)
    {
      z_warning ("Failed to open destination file {}", dest);
      close (src_fd);
      return false;
    }
  if (ioctl (dest_fd, FICLONE, src_fd) != 0)
    {
      z_warning ("Failed to reflink '{}' to '{}'", src, dest);
      close (dest_fd);
      close (src_fd);
      if (!dest_existed)
        {
          // remove the empty file this call created
          if (const auto removed = try_remove (dest); !removed.has_value ())
            {
              z_warning (
                "Failed to remove partial file {}: {}", dest,
                removed.error ().message ());
            }
        }
      return false;
    }
  close (dest_fd);
  close (src_fd);
  return true;
#else
  z_warning ("Reflink not supported on this platform");
  return false;
#endif
}

bool
is_file_hidden (const std::filesystem::path &file)
{
  return QFileInfo (file).isHidden ();
}

QByteArray
read_file_contents (const std::filesystem::path &path)
{
  QFile file (path);
  if (file.open (QIODevice::ReadOnly))
    {
      return file.readAll ();
    }
  throw ZrythmException (
    fmt::format (
      "Failed to open file for reading: '{}' ({})", path, file.errorString ()));
}

void
set_file_contents (
  const std::filesystem::path &path,
  const char *                 contents,
  size_t                       size)
{
  QSaveFile file (path);
  if (!file.open (QIODevice::WriteOnly))
    {
      throw ZrythmException (
        fmt::format (
          "Failed to open file for writing: '{}' ({})", path,
          file.errorString ()));
    }

  const auto written = file.write (contents, static_cast<qint64> (size));
  if (written < 0)
    {
      // cancelWriting () replaces the error text of the device
      const auto cause = file.errorString ();
      file.cancelWriting ();
      throw ZrythmException (
        fmt::format ("Failed to write to '{}': {}", path, cause));
    }
  if (written != static_cast<qint64> (size))
    {
      file.cancelWriting ();
      throw ZrythmException (
        fmt::format (
          "Failed to write to '{}': {} of {} bytes were written", path, written,
          size));
    }

  if (!file.commit ())
    {
      throw ZrythmException (
        fmt::format (
          "Failed to replace the contents of '{}': {}", path,
          file.errorString ()));
    }
}

void
set_file_contents (const std::filesystem::path &file_path, const Utf8String &data)
{
  set_file_contents (file_path, data.view ().data (), data.view ().size ());
}

QStringList
split_paths (const QString &paths)
{
  return paths.split (QDir::listSeparator ());
}

} // namespace zrythm::utils::io
