// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "dsp/audio_pool.h"
#include "dsp/engine.h"
#include "dsp/file_audio_source.h"
#include "dsp/itransport.h"
#include "dsp/transport.h"
#include "project_json_serializer_test.h"
#include "services/project_file.h"
#include "structure/project/project_path_provider.h"
#include "utils/audio.h"
#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/qt.h"
#include "utils/registry_utils.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QObject>

#include "helpers/qt_helpers.h"

#include <nlohmann/json.hpp>
#include <zstd.h>

using zrythm::utils::ZrythmException;

namespace zrythm::services
{

namespace
{

/** Returns the sorted names of the files in @p dir. */
std::set<std::string>
file_names_in (const std::filesystem::path &dir)
{
  return std::ranges::subrange (
           std::filesystem::directory_iterator (dir),
           std::filesystem::directory_iterator ())
         | std::views::transform ([] (const auto &entry) {
             return utils::Utf8String::from_path (entry.path ().filename ())
               .str ();
           })
         | std::ranges::to<std::set> ();
}

/** Returns the hex names of the blocks of @p source. */
std::set<std::string>
block_hexes_of (const dsp::FileAudioSource &source)
{
  return source.get_spans ()
         | std::views::transform ([] (const dsp::FileAudioSource::BlockSpan &span) {
             return span.block.hex;
           })
         | std::ranges::to<std::set> ();
}

/** Returns the hex names of the blocks that the sources of @p json
 * reference. */
std::set<std::string>
block_hexes_of (const nlohmann::json &json)
{
  std::set<std::string> hexes;
  for (
    const auto &source :
    json.at ("projectData").at ("registry").at ("fileAudioSources"))
    {
      for (const auto &block : source.at ("manifest").at ("blocks"))
        {
          hexes.insert (block.at ("id").get<std::string> ());
        }
    }
  return hexes;
}

/**
 * Adds a stereo source with a constant signal of @p num_frames frames
 * at @p level to the registry of @p project. Its frames stay in memory
 * until the pool writes them.
 */
dsp::FileAudioSourceUuidReference
make_audio_source (
  structure::project::Project &project,
  std::string_view             name,
  int                          num_frames,
  float                        level)
{
  utils::audio::AudioBuffer buffer (2, num_frames);
  for (const auto channel : std::views::iota (0, 2))
    {
      for (const auto frame : std::views::iota (0, num_frames))
        {
          buffer.setSample (channel, frame, level);
        }
    }
  return utils::create_object<dsp::FileAudioSource> (
    project.get_registry (), buffer,
    dsp::FileAudioSource::BitDepth::BIT_DEPTH_32,
    project.engine ()->sample_rate (), units::bpm (120.0),
    utils::Utf8String::from_utf8_encoded_string (name));
}

} // namespace

class ProjectSaverTest : public ProjectSerializationTest
{
protected:
  /** Returns the blocks directory of the pool of @p project_dir. */
  static std::filesystem::path
  blocks_dir_of (const std::filesystem::path &project_dir)
  {
    return dsp::AudioPool::blocks_directory_of (
      project_dir
      / structure::project::ProjectPathProvider::get_path (
        structure::project::ProjectPathProvider::ProjectPath::AudioFilePoolDir));
  }

  /**
   * Adds two sources with different content to @p project, writes their
   * blocks into the pool and removes the second source again.
   *
   * @return A reference to the remaining source.
   */
  static dsp::FileAudioSourceUuidReference
  add_source_next_to_a_removed_source (structure::project::Project &project)
  {
    auto kept_ref = make_audio_source (project, "kept", 100, 0.5f);
    std::optional<dsp::FileAudioSourceUuidReference> removed_ref (
      make_audio_source (project, "removed", 50, 0.25f));
    project.pool_->flush_pending_tails ();
    removed_ref.reset ();
    return kept_ref;
  }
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

// A save to another directory copies the blocks of the saved document
// into the pool of that directory. A block the project no longer
// references is not copied, and a block already in that pool stays
// there when the save is not a backup.
TEST_F (ProjectSaverTest, SaveToAnotherDirectoryCopiesTheReferencedBlocks)
{
  auto project = create_minimal_project ();
  create_ui_state_and_undo_stack (*project);
  const auto kept_ref = add_source_next_to_a_removed_source (*project);
  const auto own_blocks_dir = project->pool_->get_blocks_directory ();
  const auto referenced =
    block_hexes_of (*kept_ref.get_object_as<dsp::FileAudioSource> ());
  ASSERT_EQ (file_names_in (own_blocks_dir).size (), 2u);

  const auto save_dir = project_dir / "save-as";
  const auto target_blocks_dir = blocks_dir_of (save_dir);
  // A block that the saved document does not reference
  const std::string stale_hex (64, 'a');
  std::filesystem::create_directories (target_blocks_dir);
  utils::io::set_file_contents (
    target_blocks_dir / stale_hex,
    utils::Utf8String::from_utf8_encoded_string ("stale"));

  auto future = ProjectSaver::save (
    *project, *ui_state, *undo_stack, TEST_APP_VERSION, save_dir, false);
  test_helpers::waitForFutureWithEvents (future);
  ASSERT_TRUE (future.isFinished ()) << "Save operation timed out";
  ASSERT_FALSE (future.result ().isEmpty ());

  auto expected_files = referenced;
  expected_files.insert (stale_hex);
  EXPECT_EQ (file_names_in (target_blocks_dir), expected_files);
  // Every copied block holds the data of the block in the project's pool
  for (const auto &hex : referenced)
    {
      EXPECT_EQ (
        utils::io::read_file_contents (target_blocks_dir / hex),
        utils::io::read_file_contents (own_blocks_dir / hex));
    }
  // The saved document references exactly the copied blocks
  const auto json = ProjectLoader::parse_and_validate (
    ProjectSaver::get_existing_uncompressed_text (save_dir));
  EXPECT_EQ (block_hexes_of (json), referenced);
}

// A backup save prunes the pool of the target directory down to the
// blocks of the saved document.
TEST_F (ProjectSaverTest, BackupSavePrunesThePoolOfTheTarget)
{
  auto project = create_minimal_project ();
  create_ui_state_and_undo_stack (*project);
  const auto kept_ref = add_source_next_to_a_removed_source (*project);
  const auto referenced =
    block_hexes_of (*kept_ref.get_object_as<dsp::FileAudioSource> ());

  const auto save_dir = project_dir / "backup";
  const auto target_blocks_dir = blocks_dir_of (save_dir);
  // A block that the saved document does not reference
  const std::string stale_hex (64, 'a');
  std::filesystem::create_directories (target_blocks_dir);
  utils::io::set_file_contents (
    target_blocks_dir / stale_hex,
    utils::Utf8String::from_utf8_encoded_string ("stale"));

  auto future = ProjectSaver::save (
    *project, *ui_state, *undo_stack, TEST_APP_VERSION, save_dir, true);
  test_helpers::waitForFutureWithEvents (future);
  ASSERT_TRUE (future.isFinished ()) << "Save operation timed out";
  ASSERT_FALSE (future.result ().isEmpty ());

  EXPECT_EQ (file_names_in (target_blocks_dir), referenced);
}

// A save to the directory of the project copies nothing: the pool
// holds the same files with the same contents after the save.
TEST_F (ProjectSaverTest, SaveToTheOwnDirectoryLeavesThePoolAsItIs)
{
  auto project = create_minimal_project ();
  create_ui_state_and_undo_stack (*project);
  const auto ref = make_audio_source (*project, "clip", 100, 0.5f);
  // The block is written before the save
  project->pool_->flush_pending_tails ();
  const auto own_blocks_dir = project->pool_->get_blocks_directory ();
  const auto names_before = file_names_in (own_blocks_dir);
  ASSERT_EQ (names_before.size (), 1u);
  const auto block_path = own_blocks_dir / *names_before.begin ();
  const auto contents_before = utils::io::read_file_contents (block_path);

  auto future = ProjectSaver::save (
    *project, *ui_state, *undo_stack, TEST_APP_VERSION, project_dir, false);
  test_helpers::waitForFutureWithEvents (future);
  ASSERT_TRUE (future.isFinished ()) << "Save operation timed out";
  ASSERT_FALSE (future.result ().isEmpty ());

  EXPECT_EQ (file_names_in (own_blocks_dir), names_before);
  EXPECT_EQ (utils::io::read_file_contents (block_path), contents_before);
  // The project file went to the project's directory and references the
  // block of the pool
  const auto json = ProjectLoader::parse_and_validate (
    ProjectSaver::get_existing_uncompressed_text (project_dir));
  EXPECT_EQ (block_hexes_of (json), names_before);
}

// A save to another directory writes the frames that are still in
// memory as blocks first: the target pool then holds them with the
// other blocks of the saved document.
TEST_F (ProjectSaverTest, SaveToAnotherDirectoryCopiesTheFramesStillInMemory)
{
  auto project = create_minimal_project ();
  create_ui_state_and_undo_stack (*project);
  const auto   ref = make_audio_source (*project, "clip", 100, 0.5f);
  const auto * source = ref.get_object_as<dsp::FileAudioSource> ();
  ASSERT_TRUE (source->has_pending_tail ());
  const auto save_dir = project_dir / "save-as-unflushed";

  auto future = ProjectSaver::save (
    *project, *ui_state, *undo_stack, TEST_APP_VERSION, save_dir, false);
  test_helpers::waitForFutureWithEvents (future);
  ASSERT_TRUE (future.isFinished ()) << "Save operation timed out";
  ASSERT_FALSE (future.result ().isEmpty ());

  // The save wrote the frames of the source as one block
  EXPECT_FALSE (source->has_pending_tail ());
  EXPECT_EQ (source->get_num_frames (), units::samples (100));
  const auto blocks = block_hexes_of (*source);
  ASSERT_EQ (blocks.size (), 1u);
  // The saved document references the block
  const auto json = ProjectLoader::parse_and_validate (
    ProjectSaver::get_existing_uncompressed_text (save_dir));
  EXPECT_EQ (block_hexes_of (json), blocks);
  // The target pool holds the block with the data of the project's pool
  const auto block_name = *blocks.begin ();
  EXPECT_EQ (file_names_in (blocks_dir_of (save_dir)), blocks);
  EXPECT_EQ (
    utils::io::read_file_contents (blocks_dir_of (save_dir) / block_name),
    utils::io::read_file_contents (
      project->pool_->get_blocks_directory () / block_name));
}

} // namespace zrythm::services
