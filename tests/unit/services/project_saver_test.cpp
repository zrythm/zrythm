// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <memory>
#include <vector>

#include "dsp/engine.h"
#include "dsp/itransport.h"
#include "dsp/transport.h"
#include "project_json_serializer_test.h"
#include "services/project_file.h"
#include "structure/project/project_path_provider.h"
#include "utils/exceptions.h"
#include "utils/qt.h"

#include <QObject>

#include "helpers/qt_helpers.h"

#include <zstd.h>

using zrythm::utils::ZrythmException;

namespace zrythm::services
{

class ProjectSaverTest : public ProjectSerializationTest
{
};

TEST_F (ProjectSaverTest, CompressAndDecompress)
{
  const QByteArray src_data = "This is test data for compression";

  const auto compressed = ProjectSaver::compress (src_data);

  EXPECT_FALSE (compressed.isEmpty ());
  EXPECT_NE (compressed, src_data);

  EXPECT_EQ (ProjectSaver::decompress (compressed), src_data);
}

TEST_F (ProjectSaverTest, CompressEmptyData)
{
  const auto compressed = ProjectSaver::compress (QByteArray ());

  EXPECT_FALSE (compressed.isEmpty ());
  EXPECT_EQ (ProjectSaver::decompress (compressed), QByteArray ());
}

TEST_F (ProjectSaverTest, DecompressInvalidData)
{
  // Invalid compressed data
  char       invalid_data[] = "not valid compressed data";
  QByteArray invalid_ba (invalid_data, sizeof (invalid_data));

  EXPECT_THROW (
    static_cast<void> (ProjectSaver::decompress (invalid_ba)), ZrythmException);
}

TEST_F (ProjectSaverTest, DecompressRejectsAFrameWithoutADataSize)
{
  const std::unique_ptr<ZSTD_CCtx, decltype (&ZSTD_freeCCtx)> cctx (
    ZSTD_createCCtx (), &ZSTD_freeCCtx);
  ASSERT_NE (cctx, nullptr);
  // The header of the frame then omits the size of the data
  ASSERT_FALSE (ZSTD_isError (
    ZSTD_CCtx_setParameter (cctx.get (), ZSTD_c_contentSizeFlag, 0)));

  const QByteArray src_data = "data of a frame without a size in its header";
  QByteArray       compressed (
    static_cast<qsizetype> (
      ZSTD_compressBound (static_cast<size_t> (src_data.size ()))),
    '\0');
  const auto compressed_size = ZSTD_compress2 (
    cctx.get (), compressed.data (), static_cast<size_t> (compressed.size ()),
    src_data.constData (), static_cast<size_t> (src_data.size ()));
  ASSERT_FALSE (ZSTD_isError (compressed_size));
  compressed.resize (static_cast<qsizetype> (compressed_size));

  EXPECT_THROW (
    static_cast<void> (ProjectSaver::decompress (compressed)), ZrythmException);
}

TEST_F (ProjectSaverTest, MakeProjectDirs)
{
  auto test_project_dir = project_dir / "test_dirs";

  EXPECT_NO_THROW ({ ProjectSaver::make_project_dirs (test_project_dir); });

  // Verify directories were created
  EXPECT_TRUE (std::filesystem::exists (test_project_dir));

  const auto expected_dirs = {
    structure::project::ProjectPathProvider::ProjectPath::BackupsDir,
    structure::project::ProjectPathProvider::ProjectPath::ExportsDir,
    structure::project::ProjectPathProvider::ProjectPath::ExportStemsDir,
    structure::project::ProjectPathProvider::ProjectPath::AudioFilePoolDir,
  };

  for (auto dir_type : expected_dirs)
    {
      auto dir_path =
        test_project_dir
        / structure::project::ProjectPathProvider::get_path (dir_type);
      EXPECT_TRUE (std::filesystem::exists (dir_path))
        << "Directory not created: " << dir_path;
    }
}

TEST_F (ProjectSaverTest, GetExistingUncompressedTextNonexistentFile)
{
  auto nonexistent_dir = project_dir / "nonexistent";

  EXPECT_THROW (
    { ProjectSaver::get_existing_uncompressed_text (nonexistent_dir); },
    ZrythmException);
}

TEST_F (ProjectSaverTest, CompressDecompressRoundTrip)
{
  // Create a minimal project JSON
  auto        json = create_minimal_valid_project_json ();
  std::string json_str = json.dump (2);

  // Compress
  const auto compressed = ProjectSaver::compress (
    QByteArray::fromRawData (
      json_str.c_str (), static_cast<qsizetype> (json_str.size ())));

  // Write to file
  auto test_dir = project_dir / "roundtrip_test";
  ProjectSaver::make_project_dirs (test_dir);

  auto project_file_path =
    test_dir
    / structure::project::ProjectPathProvider::get_path (
      structure::project::ProjectPathProvider::ProjectPath::ProjectFile);
  utils::io::set_file_contents (
    project_file_path, compressed.constData (),
    static_cast<size_t> (compressed.size ()));

  // Read back and decompress
  EXPECT_NO_THROW ({
    auto text = ProjectSaver::get_existing_uncompressed_text (test_dir);
    EXPECT_FALSE (text.empty ());

    // Verify it's valid JSON with expected content
    auto parsed = nlohmann::json::parse (text);
    EXPECT_EQ (parsed["documentType"].get<std::string> (), "ZrythmProject");
    EXPECT_EQ (parsed["title"].get<std::string> (), "Test Project");
  });
}

TEST_F (ProjectSaverTest, WriteProjectFileReplacesTheFileWithTheDocument)
{
  auto test_dir = project_dir / "write_test";
  std::filesystem::create_directories (test_dir);
  const auto project_file_path =
    test_dir
    / structure::project::ProjectPathProvider::get_path (
      structure::project::ProjectPathProvider::ProjectPath::ProjectFile);

  auto json = create_minimal_valid_project_json ();
  ProjectSaver::write_project_file (project_file_path, json);

  json["title"] = "Second Title";
  ProjectSaver::write_project_file (project_file_path, json);

  const auto saved = ProjectLoader::parse_and_validate (
    ProjectSaver::get_existing_uncompressed_text (test_dir));
  EXPECT_EQ (saved["title"].get<std::string> (), "Second Title");
}

TEST_F (ProjectSaverTest, WriteProjectFileKeepsTheFileWhenTheDocumentIsInvalid)
{
  auto test_dir = project_dir / "write_invalid_test";
  std::filesystem::create_directories (test_dir);
  const auto project_file_path =
    test_dir
    / structure::project::ProjectPathProvider::get_path (
      structure::project::ProjectPathProvider::ProjectPath::ProjectFile);

  auto json = create_minimal_valid_project_json ();
  ProjectSaver::write_project_file (project_file_path, json);
  const auto contents_before = utils::io::read_file_contents (project_file_path);
  ASSERT_FALSE (contents_before.isEmpty ());

  // The schema requires a string title
  json["title"] = 5;
  EXPECT_THROW (
    ProjectSaver::write_project_file (project_file_path, json), ZrythmException);

  EXPECT_EQ (utils::io::read_file_contents (project_file_path), contents_before);
  // The directory holds the project file and nothing else
  EXPECT_EQ (
    std::ranges::distance (std::filesystem::directory_iterator (test_dir)), 1);
}

TEST_F (ProjectSaverTest, SaveCreatesProjectFile)
{
  auto project = create_minimal_project ();
  create_ui_state_and_undo_stack (*project);

  auto save_dir = project_dir / "save_test";
  std::filesystem::create_directories (save_dir);

  auto future = ProjectSaver::save (
    *project, *ui_state, *undo_stack, TEST_APP_VERSION, save_dir, false);

  // Wait for the save to complete while processing Qt events
  test_helpers::waitForFutureWithEvents (future);

  ASSERT_TRUE (future.isFinished ()) << "Save operation timed out";

  auto result = future.result ();
  EXPECT_FALSE (result.isEmpty ());

  // Verify the result is the path
  EXPECT_EQ (
    utils::to_std_string (result),
    utils::Utf8String::from_path (save_dir).str ());

  // Verify project file was created
  auto project_file_path =
    save_dir
    / structure::project::ProjectPathProvider::get_path (
      structure::project::ProjectPathProvider::ProjectPath::ProjectFile);
  EXPECT_TRUE (std::filesystem::exists (project_file_path))
    << "Project file not created: " << project_file_path;

  // Verify we can decompress and read the file
  EXPECT_NO_THROW ({
    auto text = ProjectSaver::get_existing_uncompressed_text (save_dir);
    EXPECT_FALSE (text.empty ());

    // Verify it's valid JSON
    auto json = nlohmann::json::parse (text);
    EXPECT_EQ (json["documentType"].get<std::string> (), "ZrythmProject");
  });
}

TEST_F (ProjectSaverTest, SaveReturnsProjectPath)
{
  auto project = create_minimal_project ();
  create_ui_state_and_undo_stack (*project);

  auto save_dir = project_dir / "path_test_project";
  std::filesystem::create_directories (save_dir);

  auto future = ProjectSaver::save (
    *project, *ui_state, *undo_stack, TEST_APP_VERSION, save_dir, false);

  // Wait for the save to complete while processing Qt events
  test_helpers::waitForFutureWithEvents (future);

  ASSERT_TRUE (future.isFinished ()) << "Save operation timed out";

  auto result = future.result ();

  // The result should be the path
  EXPECT_EQ (
    utils::to_std_string (result),
    utils::Utf8String::from_path (save_dir).str ());
}

TEST_F (ProjectSaverTest, SaveTwiceToSameDirectory)
{
  auto project = create_minimal_project ();
  create_ui_state_and_undo_stack (*project);

  auto save_dir = project_dir / "save_twice_test";
  std::filesystem::create_directories (save_dir);

  // First save
  {
    auto future = ProjectSaver::save (
      *project, *ui_state, *undo_stack, TEST_APP_VERSION, save_dir, false);
    test_helpers::waitForFutureWithEvents (future);
    ASSERT_TRUE (future.isFinished ()) << "First save timed out";
    EXPECT_FALSE (future.result ().isEmpty ());
  }

  // Second save to the same directory should also succeed
  {
    auto future = ProjectSaver::save (
      *project, *ui_state, *undo_stack, TEST_APP_VERSION, save_dir, false);
    test_helpers::waitForFutureWithEvents (future);
    ASSERT_TRUE (future.isFinished ()) << "Second save timed out";
    EXPECT_FALSE (future.result ().isEmpty ());
  }

  // The file of the second save decompresses and validates
  const auto project_file_path =
    save_dir
    / structure::project::ProjectPathProvider::get_path (
      structure::project::ProjectPathProvider::ProjectPath::ProjectFile);
  ASSERT_TRUE (std::filesystem::exists (project_file_path));
  EXPECT_NO_THROW ({
    const auto json = ProjectLoader::parse_and_validate (
      ProjectSaver::get_existing_uncompressed_text (save_dir));
    EXPECT_EQ (json["documentType"].get<std::string> (), "ZrythmProject");
  });
}

// A save with a running engine requests no pause of the transport
TEST_F (ProjectSaverTest, SaveRequestsNoTransportPause)
{
  auto project = create_minimal_project ();
  create_ui_state_and_undo_stack (*project);

  auto save_dir = project_dir / "save_while_rolling";
  std::filesystem::create_directories (save_dir);

  auto * engine = project->engine ();
  engine->activate ();
  engine->set_running (true);

  auto * transport = project->getTransport ();
  transport->set_play_state (dsp::ITransport::PlayState::Rolling);
  // The slot also runs while the project is destroyed, after this scope
  // ends
  const auto reported_states =
    std::make_shared<std::vector<dsp::ITransport::PlayState>> ();
  QObject::connect (
    transport, &dsp::Transport::playStateChanged, transport,
    [reported_states] (dsp::ITransport::PlayState state) {
      reported_states->push_back (state);
    });

  auto future = ProjectSaver::save (
    *project, *ui_state, *undo_stack, TEST_APP_VERSION, save_dir, false);
  test_helpers::waitForFutureWithEvents (future);
  ASSERT_TRUE (future.isFinished ()) << "Save operation timed out";
  ASSERT_FALSE (future.result ().isEmpty ());

  EXPECT_EQ (transport->playState (), dsp::ITransport::PlayState::Rolling);
  EXPECT_FALSE (
    std::ranges::contains (
      *reported_states, dsp::ITransport::PlayState::PauseRequested));
  EXPECT_FALSE (
    std::ranges::contains (*reported_states, dsp::ITransport::PlayState::Paused));
}

} // namespace zrythm::services
