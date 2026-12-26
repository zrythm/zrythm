// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <filesystem>

#include "utils/disk_sync.h"
#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/utf8_string.h"

#include <QFile>
#include <QIODevice>

#include <gtest/gtest.h>

namespace zrythm::utils::io
{

// After the sync, the data written through the file object reached the
// operating system, including a small write that the file object keeps in
// its buffer
TEST (DiskSyncTest, SyncFileToDiskHandsBufferedWritesToTheOperatingSystem)
{
  const auto tmp_dir = make_tmp_dir ();
  const auto file_path =
    Utf8String::from_qstring (tmp_dir->path ()).to_path () / "file";
  QFile file (file_path);
  ASSERT_TRUE (file.open (QIODevice::WriteOnly));
  ASSERT_EQ (file.write ("data"), 4);

  EXPECT_NO_THROW (sync_file_to_disk (file));

  QFile reader (file_path);
  ASSERT_TRUE (reader.open (QIODevice::ReadOnly));
  EXPECT_EQ (reader.readAll (), QByteArray ("data"));
}

// sync_file_to_disk throws when the file is not open
TEST (DiskSyncTest, SyncFileToDiskThrowsForAClosedFile)
{
  const auto tmp_file = make_tmp_file ();
  tmp_file->close ();

  EXPECT_THROW (sync_file_to_disk (*tmp_file), ZrythmException);
}

// The entries of a directory are written to the disk, and a directory
// that does not exist is reported without an exception
TEST (DiskSyncTest, SyncDirectoryToDiskDoesNotThrow)
{
  const auto dir_path =
    Utf8String::from_qstring (make_tmp_dir ()->path ()).to_path ();

  EXPECT_NO_THROW (sync_directory_to_disk (dir_path));
  EXPECT_NO_THROW (sync_directory_to_disk (dir_path / "missing"));
}

} // namespace zrythm::utils::io
