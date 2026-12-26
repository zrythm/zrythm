// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cerrno>
#include <filesystem>
#include <string>
#include <system_error>

#include <fmt/std.h>

#include "utils/disk_sync.h"
#include "utils/exceptions.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include <QFileDevice>

#include <fmt/format.h>

#ifdef _WIN32
#  include <windows.h>

#  include <io.h>
#else
#  include <sys/stat.h>

#  include <fcntl.h>
#  include <unistd.h>
#endif

using zrythm::utils::ZrythmException;

namespace zrythm::utils::io
{

namespace
{

#ifdef _WIN32
/** Returns the text of the error of the last system call. */
std::string
last_system_error_message ()
{
  return std::system_category ().message (static_cast<int> (GetLastError ()));
}
#else
/**
 * Writes the data of the open descriptor @p descriptor to the disk. A
 * call that the system interrupts runs again.
 *
 * @return The error number, or 0 on success.
 */
int
sync_descriptor_to_disk (int descriptor)
{
#  if defined(__APPLE__) && defined(F_FULLFSYNC)
  // On macOS, fsync() does not flush the write cache of the drive, and
  // F_FULLFSYNC does. fsync() stands in when F_FULLFSYNC fails with
  // EINVAL, ENOTSUP or EOPNOTSUPP.
  for (;;)
    {
      if (fcntl (descriptor, F_FULLFSYNC) == 0)
        {
          return 0;
        }
      if (errno == EINTR)
        {
          continue;
        }
      if (errno != EINVAL && errno != ENOTSUP && errno != EOPNOTSUPP)
        {
          return errno;
        }
      break;
    }
#  endif
  while (fsync (descriptor) != 0)
    {
      if (errno != EINTR)
        {
          return errno;
        }
    }
  return 0;
}

#  ifdef O_DIRECTORY
constexpr int kDirectoryOpenFlag = O_DIRECTORY;
#  else
// Without O_DIRECTORY, open() also accepts a file that is not a
// directory. sync_directory_to_disk() checks the type of what it opened.
constexpr int kDirectoryOpenFlag = 0;
#  endif
#endif

} // namespace

void
sync_file_to_disk (QFileDevice &file)
{
  const int descriptor = file.handle ();
  if (descriptor == -1)
    {
      throw ZrythmException (
        fmt::format (
          "The file '{}' is not open, so its data cannot be written to the "
          "disk",
          utils::Utf8String::from_qstring (file.fileName ()).str ()));
    }
  // The file object keeps small writes in a buffer that the operating
  // system has not received yet.
  if (!file.flush ())
    {
      throw ZrythmException (
        fmt::format (
          "Failed to hand the data of the file '{}' to the operating "
          "system: {}",
          utils::Utf8String::from_qstring (file.fileName ()).str (),
          utils::Utf8String::from_qstring (file.errorString ()).str ()));
    }

#ifdef _WIN32
  const auto handle = reinterpret_cast<HANDLE> (_get_osfhandle (descriptor));
  if (handle == INVALID_HANDLE_VALUE || !FlushFileBuffers (handle))
    {
      throw ZrythmException (
        fmt::format (
          "Failed to write the data of the file '{}' to the disk: {}",
          utils::Utf8String::from_qstring (file.fileName ()).str (),
          last_system_error_message ()));
    }
#else
  if (const int error = sync_descriptor_to_disk (descriptor); error != 0)
    {
      throw ZrythmException (
        fmt::format (
          "Failed to write the data of the file '{}' to the disk: {}",
          utils::Utf8String::from_qstring (file.fileName ()).str (),
          std::generic_category ().message (error)));
    }
#endif
}

void
sync_directory_to_disk (const std::filesystem::path &dir)
{
#ifdef _WIN32
  // Windows has no call that writes the entries of a directory to the
  // disk.
  static_cast<void> (dir);
#else
  int        error = 0;
  const auto dir_name = utils::Utf8String::from_path (dir).str ();
  const int  descriptor =
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
    open (dir_name.c_str (), O_RDONLY | O_CLOEXEC | kDirectoryOpenFlag);
  if (descriptor == -1)
    {
      error = errno;
    }
  else
    {
      struct stat status{};
      if (fstat (descriptor, &status) != 0)
        {
          error = errno;
        }
      else if (!S_ISDIR (status.st_mode))
        {
          error = ENOTDIR;
        }
      else
        {
          error = sync_descriptor_to_disk (descriptor);
        }
      close (descriptor);
    }
  if (error != 0)
    {
      z_warning (
        "Failed to write the entries of the directory '{}' to the disk: {}",
        dir, std::generic_category ().message (error));
    }
#endif
}

} // namespace zrythm::utils::io
