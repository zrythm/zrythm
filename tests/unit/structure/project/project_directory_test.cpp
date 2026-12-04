// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <filesystem>
#include <memory>

#include "structure/project/project_directory.h"
#include "structure/project/project_path_provider.h"
#include "utils/io_utils.h"
#include "utils/utf8_string.h"

#include <QDir>
#include <QFileInfo>

#include "helpers/scoped_working_directory.h"

#include <gtest/gtest.h>

namespace zrythm::structure::project
{

class ProjectDirectoryTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    tmp_dir_ = utils::io::make_tmp_dir ();
    tmp_path_ = utils::Utf8String::from_qstring (tmp_dir_->path ()).to_path ();
  }

  /** The path of the project file of @p dir. */
  [[nodiscard]] std::filesystem::path
  project_file_in (const std::filesystem::path &dir) const
  {
    return dir
           / ProjectPathProvider::get_path (
             ProjectPathProvider::ProjectPath::ProjectFile);
  }

  std::unique_ptr<QTemporaryDir> tmp_dir_;
  std::filesystem::path          tmp_path_;
};

TEST_F (ProjectDirectoryTest, ClassifiesMissingPathAsNonExistent)
{
  const auto dir = tmp_path_ / "no-such-project";
  EXPECT_EQ (classify_directory (dir), DirectoryContent::NonExistent);
}

TEST_F (ProjectDirectoryTest, ClassifiesEmptyDirectoryAsEmpty)
{
  const auto dir = tmp_path_ / "empty";
  utils::io::mkdir (dir);
  EXPECT_EQ (classify_directory (dir), DirectoryContent::Empty);
}

TEST_F (
  ProjectDirectoryTest,
  ClassifiesDirectoryWithProjectFileAsContainsProjectFile)
{
  const auto dir = tmp_path_ / "song";
  utils::io::mkdir (dir);
  utils::io::set_file_contents (
    dir
      / ProjectPathProvider::get_path (
        ProjectPathProvider::ProjectPath::ProjectFile),
    utils::Utf8String ());
  EXPECT_EQ (classify_directory (dir), DirectoryContent::ContainsProjectFile);
}

TEST_F (ProjectDirectoryTest, ProjectFileWinsOverOtherFilesInClassification)
{
  const auto dir = tmp_path_ / "mixed";
  utils::io::mkdir (dir);
  utils::io::set_file_contents (dir / "notes.txt", utils::Utf8String ());
  utils::io::set_file_contents (
    dir
      / ProjectPathProvider::get_path (
        ProjectPathProvider::ProjectPath::ProjectFile),
    utils::Utf8String ());
  EXPECT_EQ (classify_directory (dir), DirectoryContent::ContainsProjectFile);
}

TEST_F (ProjectDirectoryTest, DirectoryNamedProjectFileIsOtherContent)
{
  const auto dir = tmp_path_ / "weird";
  utils::io::mkdir (dir);
  utils::io::mkdir (
    dir
    / ProjectPathProvider::get_path (
      ProjectPathProvider::ProjectPath::ProjectFile));
  EXPECT_EQ (classify_directory (dir), DirectoryContent::OtherContent);
}

TEST_F (ProjectDirectoryTest, ClassifiesDirectoryWithOtherFilesAsOtherContent)
{
  const auto dir = tmp_path_ / "photos";
  utils::io::mkdir (dir);
  utils::io::set_file_contents (dir / "img_001.jpg", utils::Utf8String ());
  EXPECT_EQ (classify_directory (dir), DirectoryContent::OtherContent);
}

TEST_F (ProjectDirectoryTest, ClassifiesNonDirectoryPathAsOtherContent)
{
  const auto file = tmp_path_ / "plain-file";
  utils::io::set_file_contents (file, utils::Utf8String ());
  EXPECT_EQ (classify_directory (file), DirectoryContent::OtherContent);
}

TEST_F (ProjectDirectoryTest, SaveTargetIgnoresTrailingSeparatorOnParent)
{
  const auto parent = tmp_path_ / "songs";
  utils::io::mkdir (parent / "My Song");
  utils::io::set_file_contents (
    parent / "My Song"
      / ProjectPathProvider::get_path (
        ProjectPathProvider::ProjectPath::ProjectFile),
    utils::Utf8String ());
  EXPECT_EQ (
    classify_save_target (parent / "", u8"My Song"),
    DirectoryContent::ContainsProjectFile);
  EXPECT_EQ (
    classify_save_target (tmp_path_ / "nope" / "", u8"My Song"),
    DirectoryContent::NonExistent);
}

// An existing directory is the project directory
TEST_F (ProjectDirectoryTest, ResolvesAnExistingDirectoryToItself)
{
  const auto dir = tmp_path_ / "song";
  utils::io::mkdir (dir);
  EXPECT_EQ (resolve_project_directory (dir), dir);
}

// A project file resolves to the directory that holds it
TEST_F (ProjectDirectoryTest, ResolvesAProjectFileToItsDirectory)
{
  const auto dir = tmp_path_ / "song";
  utils::io::mkdir (dir);
  const auto file = dir / "song.zpj";
  utils::io::set_file_contents (file, utils::Utf8String ());
  EXPECT_EQ (resolve_project_directory (file), dir);
}

// A path that is no existing directory is taken as a project file
TEST_F (ProjectDirectoryTest, ResolvesAMissingPathToItsParent)
{
  EXPECT_EQ (
    resolve_project_directory (tmp_path_ / "no-such-project"), tmp_path_);
}

// A relative path is taken from the working directory
TEST_F (ProjectDirectoryTest, ResolvesARelativePathFromTheWorkingDirectory)
{
  EXPECT_EQ (
    resolve_project_directory ("no-such-directory-7f3a9c/project"),
    std::filesystem::current_path () / "no-such-directory-7f3a9c");
}

// A directory that cannot be read is unknown, also for a path in it:
// it exists, so it is not reported as missing
TEST_F (ProjectDirectoryTest, ClassifiesAnUnreadableDirectoryAsUnknown)
{
#ifndef Q_OS_WIN
  const auto dir = tmp_path_ / "locked";
  utils::io::mkdir (dir);
  // Gives the permissions back for the removal of the temporary directory
  struct Permissions
  {
    std::filesystem::path dir;
    ~Permissions ()
    {
      std::filesystem::permissions (
        dir, std::filesystem::perms::owner_all,
        std::filesystem::perm_options::add);
    }
  } permissions{ dir };
  std::filesystem::permissions (
    dir, std::filesystem::perms::owner_all,
    std::filesystem::perm_options::remove);
  // A user that may read anyway sees an empty directory
  if (QFileInfo (utils::Utf8String::from_path (dir).to_qstring ()).isReadable ())
    {
      GTEST_SKIP () << "this user reads a directory without read permission";
    }
  EXPECT_EQ (classify_directory (dir), DirectoryContent::Unknown);
  EXPECT_EQ (classify_directory (dir / "project"), DirectoryContent::Unknown);
#else
  GTEST_SKIP () << "directory permissions do not apply on Windows";
#endif
}

// find_project_directory returns the directory of a project, from the
// directory or from the project file in it
TEST_F (ProjectDirectoryTest, FindsTheDirectoryOfAProject)
{
  const auto dir = tmp_path_ / "song";
  utils::io::mkdir (dir);
  utils::io::set_file_contents (project_file_in (dir), utils::Utf8String ());

  EXPECT_EQ (find_project_directory (dir), dir);
  EXPECT_EQ (find_project_directory (project_file_in (dir)), dir);
  // A trailing separator makes no difference
  EXPECT_EQ (find_project_directory (dir / ""), dir);
}

// A relative path is taken from the working directory as the system
// reports it
TEST_F (ProjectDirectoryTest, FindsAProjectFromARelativePath)
{
  const auto dir = tmp_path_ / "song";
  utils::io::mkdir (dir);
  utils::io::set_file_contents (project_file_in (dir), utils::Utf8String ());
  const test_helpers::ScopedWorkingDirectory working_directory (tmp_path_);
  const auto                                 expected =
    utils::Utf8String::from_qstring (QDir::currentPath ()).to_path () / "song";

  EXPECT_EQ (find_project_directory ("song"), expected);
}

// A path that names no project reports what is wrong with it
TEST_F (ProjectDirectoryTest, ReportsWhyAPathNamesNoProject)
{
  const auto file = tmp_path_ / "notes.txt";
  utils::io::set_file_contents (file, utils::Utf8String ());

  EXPECT_EQ (
    find_project_directory (tmp_path_ / "nope"),
    std::unexpected (ProjectPathProblem::Missing));
  EXPECT_EQ (
    find_project_directory (tmp_path_),
    std::unexpected (ProjectPathProblem::HoldsNoProjectFile));
  EXPECT_EQ (
    find_project_directory (file),
    std::unexpected (ProjectPathProblem::NotADirectoryOrProjectFile));
}

// resolve_save_target returns the directory of the saved copy: the
// path itself, or the directory of the project file the path names
TEST_F (ProjectDirectoryTest, ResolvesTheDirectoryOfASavedCopy)
{
  const auto copy = tmp_path_ / "Copy";
  // A directory that does not exist yet is the copy
  EXPECT_EQ (resolve_save_target (copy), copy);
  EXPECT_EQ (resolve_save_target (copy / ""), copy);
  // The project file names the directory that holds it, existing or not
  EXPECT_EQ (resolve_save_target (project_file_in (copy)), copy);
  utils::io::mkdir (copy);
  utils::io::set_file_contents (project_file_in (copy), utils::Utf8String ());
  EXPECT_EQ (resolve_save_target (project_file_in (copy)), copy);
  // A file with another name cannot be the copy
  const auto file = tmp_path_ / "notes.txt";
  utils::io::set_file_contents (file, utils::Utf8String ());
  EXPECT_EQ (
    resolve_save_target (file),
    std::unexpected (ProjectPathProblem::NotADirectoryOrProjectFile));
}

} // namespace zrythm::structure::project
