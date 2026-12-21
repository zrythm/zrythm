// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <fstream>

#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/qt.h"

#include <gtest/gtest.h>

using namespace zrythm;
using zrythm::utils::ZrythmException;

TEST (IoTest, PathSeparator)
{
  auto sep = zrythm::utils::io::get_path_separator_string ();
#ifdef _WIN32
  EXPECT_EQ (sep, ";");
#else
  EXPECT_EQ (sep, ":");
#endif
}

TEST (IoTest, DirectoryOperations)
{
  // Test directory creation and removal
  auto tmp_dir = zrythm::utils::io::make_tmp_dir ();
  EXPECT_TRUE (
    std::filesystem::exists (
      utils::Utf8String::from_qstring (tmp_dir->path ()).to_path ()));

  // Test nested directory creation
  auto nested_path =
    utils::Utf8String::from_qstring (tmp_dir->path ()).to_path () / u8"a"
    / u8"b" / u8"c";
  EXPECT_NO_THROW (utils::io::mkdir (nested_path));
  EXPECT_TRUE (std::filesystem::exists (nested_path));
}

TEST (IoTest, FileOperations)
{
  // Test file creation and removal
  auto tmp_file = zrythm::utils::io::make_tmp_file ();
  EXPECT_TRUE (
    std::filesystem::exists (
      utils::Utf8String::from_qstring (tmp_file->fileName ()).to_path ()));

  // Test file contents
  utils::Utf8String test_data = u8"Hello, World!";
  EXPECT_NO_THROW (
    zrythm::utils::io::set_file_contents (
      utils::Utf8String::from_qstring (tmp_file->fileName ()).to_path (),
      test_data));

  auto read_data = zrythm::utils::io::read_file_contents (
    utils::Utf8String::from_qstring (tmp_file->fileName ()).to_path ());
  EXPECT_EQ (read_data, QByteArray::fromStdString (test_data.str ()));
}

TEST (IoTest, AcceptsOrdinaryFileNames)
{
  EXPECT_TRUE (utils::io::is_valid_file_name ("My Song"));
  EXPECT_TRUE (utils::io::is_valid_file_name ("Untitled Project 2"));
  EXPECT_TRUE (utils::io::is_valid_file_name ("song(final).mix"));
  EXPECT_TRUE (utils::io::is_valid_file_name ("100% dub"));
  EXPECT_TRUE (
    utils::io::is_valid_file_name (utils::Utf8String (u8"Ünïcødé").view ()));
}

TEST (IoTest, RejectsBlankAndDotFileNames)
{
  EXPECT_FALSE (utils::io::is_valid_file_name (""));
  EXPECT_FALSE (utils::io::is_valid_file_name ("   "));
  EXPECT_FALSE (utils::io::is_valid_file_name ("."));
  EXPECT_FALSE (utils::io::is_valid_file_name (".."));
}

TEST (IoTest, RejectsPathSeparatorsInFileNames)
{
  EXPECT_FALSE (utils::io::is_valid_file_name ("My/Song"));
  EXPECT_FALSE (utils::io::is_valid_file_name ("My\\Song"));
}

TEST (IoTest, RejectsControlCharactersInFileNames)
{
  EXPECT_FALSE (utils::io::is_valid_file_name ("My\nSong"));
  EXPECT_FALSE (utils::io::is_valid_file_name ("My\x01Song"));
  EXPECT_FALSE (utils::io::is_valid_file_name ("My\x7fSong"));
}

TEST (IoTest, RejectsWindowsReservedCharactersInFileNames)
{
  EXPECT_FALSE (utils::io::is_valid_file_name ("My:Song"));
  EXPECT_FALSE (utils::io::is_valid_file_name ("My<Song>"));
  EXPECT_FALSE (utils::io::is_valid_file_name ("My\"Song"));
  EXPECT_FALSE (utils::io::is_valid_file_name ("My|Song"));
  EXPECT_FALSE (utils::io::is_valid_file_name ("My?Song"));
  EXPECT_FALSE (utils::io::is_valid_file_name ("My*Song"));
}

TEST (IoTest, RejectsWindowsReservedDeviceNames)
{
  EXPECT_FALSE (utils::io::is_valid_file_name ("con"));
  EXPECT_FALSE (utils::io::is_valid_file_name ("Aux"));
  EXPECT_FALSE (utils::io::is_valid_file_name ("COM1"));
  EXPECT_FALSE (utils::io::is_valid_file_name ("lpt1.backup"));
  EXPECT_TRUE (utils::io::is_valid_file_name ("console"));
  EXPECT_TRUE (utils::io::is_valid_file_name ("Concerto"));
}

TEST (IoTest, RejectsWindowsStrippedEndingsInFileNames)
{
  EXPECT_FALSE (utils::io::is_valid_file_name ("name."));
  EXPECT_FALSE (utils::io::is_valid_file_name ("name "));
}

TEST (IoTest, AcceptsMaximumLengthFileName)
{
  // 255 bytes is the documented maximum
  EXPECT_TRUE (utils::io::is_valid_file_name (std::string (255, 'a')));
}

TEST (IoTest, RejectsOversizedFileNames)
{
  EXPECT_FALSE (utils::io::is_valid_file_name (std::string (256, 'a')));
}

TEST (IoTest, PathManipulation)
{
  // Test path components
  std::string test_path = "path/to/file.txt";
  EXPECT_TRUE (utils::io::get_dir (test_path).string ().ends_with ("path/to"));
  EXPECT_EQ (zrythm::utils::io::file_get_ext (test_path), "txt");
  EXPECT_EQ (zrythm::utils::io::path_get_basename (test_path), "file.txt");
  EXPECT_EQ (
    zrythm::utils::io::path_get_basename_without_ext (test_path), "file");

  // Paths ending in a directory separator still name their last component
  EXPECT_EQ (zrythm::utils::io::path_get_basename ("/a/b/test1/"), "test1");
  EXPECT_EQ (
    zrythm::utils::io::path_get_basename_without_ext ("/a/b/test1/"), "test1");
  EXPECT_EQ (
    zrythm::utils::io::path_get_basename_without_ext ("/a/b/test1//"), "test1");
}

TEST (IoTest, StripTrailingSeparators)
{
  EXPECT_EQ (
    utils::io::path_strip_trailing_separators ("/a/b/test1/"),
    std::filesystem::path ("/a/b/test1"));
  EXPECT_EQ (
    utils::io::path_strip_trailing_separators ("/a/b/test1//"),
    std::filesystem::path ("/a/b/test1"));
  EXPECT_EQ (
    utils::io::path_strip_trailing_separators ("/a/b/test1"),
    std::filesystem::path ("/a/b/test1"));
  EXPECT_EQ (
    utils::io::path_strip_trailing_separators ("a/b/"),
    std::filesystem::path ("a/b"));
  // A filesystem root keeps its separator; an empty path stays empty
  EXPECT_EQ (
    utils::io::path_strip_trailing_separators ("/"),
    std::filesystem::path ("/"));
  EXPECT_EQ (
    utils::io::path_strip_trailing_separators (""), std::filesystem::path (""));
}

TEST (IoTest, DirectoryListing)
{
  auto tmp_dir = zrythm::utils::io::make_tmp_dir ();

  // Create test files
  std::filesystem::path dir_path =
    utils::Utf8String::from_qstring (tmp_dir->path ()).to_path ();
  EXPECT_NO_THROW (
    zrythm::utils::io::set_file_contents (dir_path / "file1.txt", u8"test1"));
  EXPECT_NO_THROW (
    zrythm::utils::io::set_file_contents (dir_path / "file2.txt", u8"test2"));

  // Test directory listing
  auto files = zrythm::utils::io::get_files_in_dir (dir_path.string ());
  EXPECT_EQ (files.size (), 2);

  // Test filtered listing
  auto txt_files =
    zrythm::utils::io::get_files_in_dir_ending_in (dir_path, false, u8".txt");
  EXPECT_EQ (txt_files.size (), 2);
}

TEST (IoTest, GetExtension)
{
  auto test_get_ext =
    [] (const std::string &file, const std::string &expected_ext) {
      EXPECT_EQ (zrythm::utils::io::file_get_ext (file), expected_ext);
    };

  test_get_ext ("abc.wav", "wav");
  test_get_ext ("abc.test.wav", "wav");
  test_get_ext ("abctestwav", "");
  test_get_ext ("abctestwav.", "");
  test_get_ext ("...", "");
}

TEST (IoTest, StripExtension)
{
  auto test_strip_ext =
    [] (const std::string &file, const std::string &expected) {
      EXPECT_EQ (zrythm::utils::io::file_strip_ext (file), expected);
    };

  test_strip_ext ("abc.wav", "abc");
  test_strip_ext ("abc.test.wav", "abc.test");
  test_strip_ext ("abctestwav", "abctestwav");
  test_strip_ext ("abctestwav.", "abctestwav");
  test_strip_ext ("...", "..");
}

TEST (IoTest, GetFilesInDirectory)
{
  // Create temporary directory and file
  auto tmp_dir = zrythm::utils::io::make_tmp_dir ();
  auto tmp_file =
    utils::Utf8String::from_qstring (tmp_dir->path ()).to_path () / "test.wav";
  std::ofstream (tmp_file) << "test data";

  // Test file listing
  auto files = zrythm::utils::io::get_files_in_dir_ending_in (
    utils::Utf8String::from_qstring (tmp_dir->path ()).to_path (), false,
    u8".wav");
  EXPECT_EQ (files.size (), 1);
  EXPECT_EQ (files[0], tmp_file);

  // Test non-existent directory
  EXPECT_ANY_THROW (
    utils::io::get_files_in_dir_ending_in ("/non-existent", true, u8".wav"));
}

TEST (IoTest, QStringConversions)
{
  {
    QString               qstr = "test";
    std::filesystem::path path =
      utils::Utf8String::from_qstring (qstr).to_path ();
    EXPECT_EQ (path, std::filesystem::path ("test"));
  }

  // Test with non-ASCII characters
  {
    QString               qstr = "C:/テスト";
    std::filesystem::path path =
      utils::Utf8String::from_qstring (qstr).to_path ();
    EXPECT_EQ (path, std::filesystem::path (u"C:/テスト"));
  }

  {
    std::filesystem::path path = std::filesystem::path ("test");
    QString qstr = utils::Utf8String::from_path (path).to_qstring ();
    EXPECT_EQ (qstr, "test");
  }

  // Test with non-ASCII characters
  {
    std::filesystem::path path = std::filesystem::path (u"C:/テスト");
    QString qstr = utils::Utf8String::from_path (path).to_qstring ();
    EXPECT_EQ (qstr, "C:/テスト");
  }
}

TEST (IoTest, MoveFile)
{
  // Test successful file move
  {
    auto tmp_dir = zrythm::utils::io::make_tmp_dir ();
    auto dir_path =
      utils::Utf8String::from_qstring (tmp_dir->path ()).to_path ();

    auto src_file = dir_path / "source.txt";
    auto dest_file = dir_path / "destination.txt";

    // Create source file with content
    utils::Utf8String test_data = u8"Test content for move";
    EXPECT_NO_THROW (utils::io::set_file_contents (src_file, test_data));
    EXPECT_TRUE (std::filesystem::exists (src_file));

    // Move file
    EXPECT_NO_THROW (utils::io::move_file (dest_file, src_file));

    // Verify source is removed and destination exists
    EXPECT_FALSE (std::filesystem::exists (src_file));
    EXPECT_TRUE (std::filesystem::exists (dest_file));

    // Verify content is preserved
    auto read_data = utils::io::read_file_contents (dest_file);
    EXPECT_EQ (read_data, QByteArray::fromStdString (test_data.str ()));
  }

  // Test moving to non-existent directory (should fail)
  {
    auto tmp_dir = zrythm::utils::io::make_tmp_dir ();
    auto dir_path =
      utils::Utf8String::from_qstring (tmp_dir->path ()).to_path ();

    auto src_file = dir_path / "source.txt";
    auto dest_file = dir_path / "nonexistent" / "destination.txt";

    // Create source file
    utils::io::set_file_contents (src_file, u8"test");
    EXPECT_TRUE (std::filesystem::exists (src_file));

    // Attempt to move to non-existent directory
    EXPECT_THROW (utils::io::move_file (dest_file, src_file), ZrythmException);

    // Source file should still exist
    EXPECT_TRUE (std::filesystem::exists (src_file));
  }

  // Test moving non-existent source file (should fail)
  {
    auto tmp_dir = zrythm::utils::io::make_tmp_dir ();
    auto dir_path =
      utils::Utf8String::from_qstring (tmp_dir->path ()).to_path ();

    auto src_file = dir_path / "nonexistent.txt";
    auto dest_file = dir_path / "destination.txt";

    EXPECT_THROW (utils::io::move_file (dest_file, src_file), ZrythmException);
  }

  // Test moving file with UTF-8 content
  {
    auto tmp_dir = zrythm::utils::io::make_tmp_dir ();
    auto dir_path =
      utils::Utf8String::from_qstring (tmp_dir->path ()).to_path ();

    auto src_file = dir_path / "source_utf8.txt";
    auto dest_file = dir_path / "dest_utf8.txt";

    // Create source file with UTF-8 content
    utils::Utf8String test_data = u8"Hello, 世界! Γεια σας! Привет!";
    EXPECT_NO_THROW (utils::io::set_file_contents (src_file, test_data));

    // Move file
    EXPECT_NO_THROW (utils::io::move_file (dest_file, src_file));

    // Verify content is preserved
    auto read_data = utils::io::read_file_contents (dest_file);
    EXPECT_EQ (read_data, QByteArray::fromStdString (test_data.str ()));
  }

  // Test moving to existing destination without force (should fail)
  {
    auto tmp_dir = zrythm::utils::io::make_tmp_dir ();
    auto dir_path =
      utils::Utf8String::from_qstring (tmp_dir->path ()).to_path ();

    auto src_file = dir_path / "source.txt";
    auto dest_file = dir_path / "destination.txt";

    // Create both source and destination files
    utils::io::set_file_contents (src_file, u8"source content");
    utils::io::set_file_contents (dest_file, u8"dest content");
    EXPECT_TRUE (std::filesystem::exists (src_file));
    EXPECT_TRUE (std::filesystem::exists (dest_file));

    // Attempt to move without force - should fail
    EXPECT_THROW (utils::io::move_file (dest_file, src_file), ZrythmException);

    // Both files should still exist
    EXPECT_TRUE (std::filesystem::exists (src_file));
    EXPECT_TRUE (std::filesystem::exists (dest_file));

    // Destination should have original content
    auto read_data = utils::io::read_file_contents (dest_file);
    EXPECT_EQ (utils::to_std_string (read_data), "dest content");
  }

  // Test moving to existing destination with force (should succeed)
  {
    auto tmp_dir = zrythm::utils::io::make_tmp_dir ();
    auto dir_path =
      utils::Utf8String::from_qstring (tmp_dir->path ()).to_path ();

    auto src_file = dir_path / "source.txt";
    auto dest_file = dir_path / "destination.txt";

    // Create both source and destination files
    utils::Utf8String src_content = u8"new content from source";
    utils::io::set_file_contents (src_file, src_content);
    utils::io::set_file_contents (dest_file, u8"old dest content");
    EXPECT_TRUE (std::filesystem::exists (src_file));
    EXPECT_TRUE (std::filesystem::exists (dest_file));

    // Move with force - should succeed
    EXPECT_NO_THROW (utils::io::move_file (dest_file, src_file, true));

    // Source should be removed, destination should exist
    EXPECT_FALSE (std::filesystem::exists (src_file));
    EXPECT_TRUE (std::filesystem::exists (dest_file));

    // Destination should have source content
    auto read_data = utils::io::read_file_contents (dest_file);
    EXPECT_EQ (read_data, QByteArray::fromStdString (src_content.str ()));
  }
}

// reflink_file behavior depends on filesystem support: FICLONE succeeds on
// reflink-capable filesystems (btrfs, XFS) and fails elsewhere (ext4, tmpfs).
// Both outcomes are asserted so the test is deterministic on any filesystem.
TEST (IoTest, ReflinkFile)
{
  auto tmp_dir = zrythm::utils::io::make_tmp_dir ();
  auto dir_path = utils::Utf8String::from_qstring (tmp_dir->path ()).to_path ();

  auto src_file = dir_path / "source.txt";
  auto dest_file = dir_path / "destination.txt";
  utils::io::set_file_contents (src_file, u8"reflink source content");

  const bool result = utils::io::reflink_file (dest_file, src_file);
  if (result)
    {
      // destination must contain the source content
      auto read_data = utils::io::read_file_contents (dest_file);
      EXPECT_EQ (read_data, QByteArray ("reflink source content"));
    }
  else
    {
      // on failure, the file created by this call must be removed
      EXPECT_FALSE (std::filesystem::exists (dest_file));
    }
}

TEST (IoTest, ReflinkFileFailurePreservesPreexistingDest)
{
  auto tmp_dir = zrythm::utils::io::make_tmp_dir ();
  auto dir_path = utils::Utf8String::from_qstring (tmp_dir->path ()).to_path ();

  auto src_file = dir_path / "source.txt";
  auto dest_file = dir_path / "destination.txt";
  utils::io::set_file_contents (src_file, u8"reflink source content");
  utils::io::set_file_contents (dest_file, u8"pre-existing content");

  const bool result = utils::io::reflink_file (dest_file, src_file);
  if (!result)
    {
      // a pre-existing destination must be kept with its original content
      EXPECT_TRUE (std::filesystem::exists (dest_file));
      auto read_data = utils::io::read_file_contents (dest_file);
      EXPECT_EQ (read_data, QByteArray ("pre-existing content"));
    }
}

TEST (IoTest, TryRemoveAndRemove)
{
  auto tmp_dir = zrythm::utils::io::make_tmp_dir ();
  auto dir_path = utils::Utf8String::from_qstring (tmp_dir->path ()).to_path ();

  const auto missing = dir_path / "does_not_exist.txt";
  const auto missing_res = utils::io::try_remove (missing);
  ASSERT_TRUE (missing_res.has_value ());
  EXPECT_FALSE (*missing_res);
  EXPECT_FALSE (utils::io::remove (missing));

  const auto file_a = dir_path / "a.txt";
  utils::io::set_file_contents (file_a, u8"hello");
  const auto removed_a = utils::io::try_remove (file_a);
  ASSERT_TRUE (removed_a.has_value ());
  EXPECT_TRUE (*removed_a);
  EXPECT_FALSE (std::filesystem::exists (file_a));

  const auto file_b = dir_path / "b.txt";
  utils::io::set_file_contents (file_b, u8"world");
  EXPECT_TRUE (utils::io::remove (file_b));
  EXPECT_FALSE (std::filesystem::exists (file_b));

  const auto subdir = dir_path / "subdir";
  utils::io::mkdir (subdir);
  const auto dir_res = utils::io::try_remove (subdir);
  ASSERT_FALSE (dir_res.has_value ());
  EXPECT_EQ (dir_res.error (), std::errc::is_a_directory);
  EXPECT_THROW (utils::io::remove (subdir), ZrythmException);
  EXPECT_TRUE (std::filesystem::exists (subdir));
}

TEST (IoTest, ExecutableOutsideBundleHasNoHostBundle)
{
  EXPECT_TRUE (
    utils::io::get_host_app_bundle_dir (u8"/opt/zrythm/bin/zrythm").empty ());
}

TEST (IoTest, BundledExecutableBelongsToItsBundle)
{
  const std::filesystem::path executable (
    u8"/Applications/Zrythm.app/Contents/MacOS/zrythm-headless");
  EXPECT_EQ (
    utils::io::get_host_app_bundle_dir (executable),
    std::filesystem::path (u8"/Applications/Zrythm.app"));
}

TEST (IoTest, NestedHelperBelongsToEnclosingBundle)
{
  const std::filesystem::path executable (
    u8"/Applications/Zrythm.app/Contents/Helpers/plugin-scanner.app/Contents/"
    u8"MacOS/plugin-scanner");
  EXPECT_EQ (
    utils::io::get_host_app_bundle_dir (executable),
    std::filesystem::path (u8"/Applications/Zrythm.app"));
}
