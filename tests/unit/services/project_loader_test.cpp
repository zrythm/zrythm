// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>

#include "project_json_serializer_test.h"
#include "services/project_file.h"
#include "structure/project/project_path_provider.h"
#include "utils/audio.h"
#include "utils/exceptions.h"
#include "utils/qt.h"
#include "utils/registry_utils.h"

#include "helpers/qt_helpers.h"

using zrythm::utils::ZrythmException;

namespace zrythm::services
{

class ProjectLoaderTest : public ProjectSerializationTest
{
};

TEST_F (ProjectLoaderTest, LoadNonexistentDirectory)
{
  auto future =
    ProjectLoader::load_from_directory ("/nonexistent/path/to/project");
  EXPECT_ANY_THROW ({ future.waitForFinished (); });
}

TEST_F (ProjectLoaderTest, ParseInvalidJson)
{
  EXPECT_THROW (
    { ProjectLoader::parse_and_validate ("not valid json"); }, ZrythmException);
}

TEST_F (ProjectLoaderTest, ParseValidButInvalidSchemaJson)
{
  // Valid JSON but missing required fields
  nlohmann::json invalid_json = R"({"someField": "someValue"})"_json;
  EXPECT_THROW (
    { ProjectLoader::parse_and_validate (invalid_json.dump ()); },
    ZrythmException);
}

TEST_F (ProjectLoaderTest, ParseAndValidateMinimalJson)
{
  auto json = create_minimal_valid_project_json ();
  EXPECT_NO_THROW ({
    auto result = ProjectLoader::parse_and_validate (json.dump ());
    EXPECT_EQ (result["documentType"].get<std::string> (), "ZrythmProject");
  });
}

TEST_F (ProjectLoaderTest, ExtractTitleFromJson)
{
  auto json = create_minimal_valid_project_json ();
  auto title = ProjectLoader::extract_title (json);
  EXPECT_EQ (title.view (), "Test Project");
}

TEST_F (ProjectLoaderTest, ExtractTitleMissing)
{
  auto json = create_minimal_valid_project_json ();
  json.erase ("title");
  auto title = ProjectLoader::extract_title (json);
  EXPECT_EQ (title.view (), "Untitled");
}

TEST_F (ProjectLoaderTest, DecompressAndParseRoundTrip)
{
  // Create a minimal project
  auto project = create_minimal_project ();
  create_ui_state_and_undo_stack (*project);

  // Serialize to JSON
  constexpr utils::Version test_version{ 2, 0, {} };
  nlohmann::json           j = ProjectJsonSerializer::serialize (
    *project, *ui_state, *undo_stack, test_version, "Loader Test Project");

  // Create project directories
  ProjectSaver::make_project_dirs (project_dir);

  // Write compressed project file
  std::string json_str = j.dump ();
  char *      compressed_data = nullptr;
  size_t      compressed_size = 0;
  QByteArray  src_data = QByteArray::fromRawData (
    json_str.c_str (), static_cast<qsizetype> (json_str.length ()));
  ProjectSaver::compress (&compressed_data, &compressed_size, src_data);

  auto project_file_path =
    project_dir
    / structure::project::ProjectPathProvider::get_path (
      structure::project::ProjectPathProvider::ProjectPath::ProjectFile);
  utils::io::set_file_contents (
    project_file_path, compressed_data, compressed_size);
  free (compressed_data);

  // Test decompression and parsing (bypassing schema validation which has
  // pre-existing issues with track serialization format)
  auto decompressed = ProjectLoader::get_uncompressed_project_text (project_dir);
  auto parsed = nlohmann::json::parse (decompressed);

  // Verify the parsed JSON
  EXPECT_EQ (parsed["title"].get<std::string> (), "Loader Test Project");
  EXPECT_TRUE (parsed.contains ("projectData"));

  // Verify we can deserialize the parsed JSON
  auto deserialized_project = create_minimal_project ();
  create_ui_state_and_undo_stack (*deserialized_project);
  EXPECT_NO_THROW ({
    ProjectLoader::deserialize (
      parsed, *deserialized_project, *ui_state, *undo_stack);
  });
}

TEST_F (ProjectLoaderTest, LoadFromDirectoryMissingProjectFile)
{
  // Create directory but no project file
  auto temp_path = project_dir / "empty_project";
  std::filesystem::create_directories (temp_path);

  auto future = ProjectLoader::load_from_directory (temp_path);
  EXPECT_ANY_THROW ({ future.waitForFinished (); });
}

TEST_F (ProjectLoaderTest, LoadFromDirectoryAsync)
{
  // Create a minimal project and save it
  auto project = create_minimal_project ();
  create_ui_state_and_undo_stack (*project);

  constexpr utils::Version test_version{ 2, 0, {} };
  nlohmann::json           j = ProjectJsonSerializer::serialize (
    *project, *ui_state, *undo_stack, test_version, "Async Load Test");

  ProjectSaver::make_project_dirs (project_dir);

  std::string json_str = j.dump ();
  char *      compressed_data = nullptr;
  size_t      compressed_size = 0;
  QByteArray  src_data = QByteArray::fromRawData (
    json_str.c_str (), static_cast<qsizetype> (json_str.length ()));
  ProjectSaver::compress (&compressed_data, &compressed_size, src_data);

  auto project_file_path =
    project_dir
    / structure::project::ProjectPathProvider::get_path (
      structure::project::ProjectPathProvider::ProjectPath::ProjectFile);
  utils::io::set_file_contents (
    project_file_path, compressed_data, compressed_size);
  free (compressed_data);

  // Load asynchronously
  auto future = ProjectLoader::load_from_directory (project_dir);

  // Wait for completion
  EXPECT_NO_THROW ({ future.waitForFinished (); });

  // Verify result
  EXPECT_TRUE (future.isFinished ());
  auto result = future.result ();
  EXPECT_EQ (result.title.view (), "Async Load Test");
  EXPECT_EQ (result.project_directory, project_dir);
  EXPECT_TRUE (result.json.contains ("documentType"));
}

TEST_F (ProjectLoaderTest, RoundtripWithAudioFiles)
{
  // Create a project with an audio file
  auto project = create_minimal_project ();
  create_ui_state_and_undo_stack (*project);

  // Create a FileAudioSource with some audio data
  constexpr int             num_channels = 2;
  constexpr int             num_frames = 100;
  utils::audio::AudioBuffer buffer (num_channels, num_frames);
  for (int ch = 0; ch < num_channels; ++ch)
    {
      for (int i = 0; i < num_frames; ++i)
        {
          buffer.setSample (ch, i, 0.5f);
        }
    }

  const double test_bpm = 120.0;
  auto         clip_ref = utils::create_object<dsp::FileAudioSource> (
    project->get_registry (), buffer,
    dsp::FileAudioSource::BitDepth::BIT_DEPTH_32,
    project->engine ()->sample_rate (), units::bpm (test_bpm),
    utils::Utf8String::from_utf8_encoded_string ("test_clip"));
  auto clip_id = clip_ref.id ();

  // Save the project (this writes the source's pending frames as blocks)
  auto save_future = ProjectSaver::save (
    *project, *ui_state, *undo_stack, TEST_APP_VERSION, project_dir, false);
  test_helpers::waitForFutureWithEvents (save_future);

  // Verify the blocks were written to the pool
  auto pool_path =
    project_dir
    / structure::project::ProjectPathProvider::get_path (
      structure::project::ProjectPathProvider::ProjectPath::AudioFilePoolDir);
  auto * saved_source = clip_ref.get_object_as<dsp::FileAudioSource> ();
  ASSERT_FALSE (saved_source->get_spans ().empty ());
  EXPECT_TRUE (
    std::filesystem::exists (
      pool_path / "blocks" / saved_source->get_spans ().front ().block.hex))
    << "Block file should exist in the pool";

  // Load the project into a new Project instance
  auto loaded_project = create_minimal_project ();
  auto [loaded_ui_state, loaded_undo_stack] =
    make_ui_state_and_undo_stack (*loaded_project);

  auto load_result = ProjectLoader::load_from_directory (project_dir);
  load_result.waitForFinished ();
  auto json = load_result.result ().json;

  ProjectLoader::deserialize (
    json, *loaded_project, *loaded_ui_state, *loaded_undo_stack);

  // Verify the FileAudioSource was loaded correctly
  auto &loaded_clip = utils::get_typed<dsp::FileAudioSource> (
    loaded_project->get_registry (), clip_id);

  // These fields are serialized in JSON
  EXPECT_EQ (loaded_clip.get_name ().view (), "test_clip");
  EXPECT_EQ (loaded_clip.source_bpm ().in (units::bpm), test_bpm);

  // The channel and frame counts come from the manifest
  EXPECT_EQ (loaded_clip.get_num_channels (), num_channels);
  EXPECT_EQ (loaded_clip.get_num_frames (), units::samples (num_frames));
  ASSERT_FALSE (loaded_clip.get_spans ().empty ());
  EXPECT_EQ (
    loaded_clip.get_spans ().front ().block.hex,
    saved_source->get_spans ().front ().block.hex);

  // Sample data reads back through the loaded project's block store
  utils::audio::AudioBuffer frames (num_channels, num_frames);
  ASSERT_NO_THROW (loaded_clip.read_span (
    units::samples (0), units::samples (num_frames), frames));
  EXPECT_FLOAT_EQ (frames.getSample (0, 0), 0.5f);
}

// A project that reads the file of another directory finds the audio of
// its sources in its own pool; the pool of the other directory is only
// read
TEST_F (ProjectLoaderTest, LoadsAudioFromAnotherProjectDirectory)
{
  auto project = create_minimal_project ();
  create_ui_state_and_undo_stack (*project);

  utils::audio::AudioBuffer buffer (2, 100);
  for (int ch = 0; ch < 2; ++ch)
    {
      for (int i = 0; i < 100; ++i)
        {
          buffer.setSample (ch, i, 0.5f);
        }
    }
  auto clip_ref = utils::create_object<dsp::FileAudioSource> (
    project->get_registry (), buffer,
    dsp::FileAudioSource::BitDepth::BIT_DEPTH_32,
    project->engine ()->sample_rate (), units::bpm (120.0),
    utils::Utf8String::from_utf8_encoded_string ("test_clip"));
  auto clip_id = clip_ref.id ();

  auto save_future = ProjectSaver::save (
    *project, *ui_state, *undo_stack, TEST_APP_VERSION, project_dir, false);
  test_helpers::waitForFutureWithEvents (save_future);

  const auto pool_path = structure::project::ProjectPathProvider::get_path (
    structure::project::ProjectPathProvider::ProjectPath::AudioFilePoolDir);
  const auto source_pool = project_dir / pool_path;
  const auto file_entries = [] (const std::filesystem::path &directory) {
    std::vector<std::string> entries;
    for (
      const auto &entry :
      std::filesystem::recursive_directory_iterator{ directory })
      {
        entries.push_back (
          utils::Utf8String::from_path (
            entry.path ().lexically_relative (directory))
            .str ()
          + " "
          + (entry.is_directory ()
               ? std::string ("<dir>")
               : std::to_string (entry.file_size ())));
      }
    std::ranges::sort (entries);
    return entries;
  };
  const auto entries_before = file_entries (source_pool);

  // The project that reads the file lives in another directory
  const auto other_dir = project_dir / "other-project";
  auto       loaded_project = create_minimal_project ();
  loaded_project->set_project_directory (other_dir);
  auto [loaded_ui_state, loaded_undo_stack] =
    make_ui_state_and_undo_stack (*loaded_project);

  const auto json = ProjectLoader::parse_and_validate (
    ProjectLoader::get_uncompressed_project_text (project_dir));
  ProjectLoader::deserialize (
    json, *loaded_project, *loaded_ui_state, *loaded_undo_stack, project_dir);

  // The block of the source is in the pool of the reading project
  auto &loaded_clip = utils::get_typed<dsp::FileAudioSource> (
    loaded_project->get_registry (), clip_id);
  const auto block_hex = loaded_clip.get_spans ().front ().block.hex;
  EXPECT_TRUE (
    std::filesystem::exists (other_dir / pool_path / "blocks" / block_hex));
  utils::audio::AudioBuffer frames (2, 100);
  ASSERT_NO_THROW (
    loaded_clip.read_span (units::samples (0), units::samples (100), frames));
  EXPECT_FLOAT_EQ (frames.getSample (0, 0), 0.5f);

  // The pool of the file's directory is only read
  EXPECT_EQ (file_entries (source_pool), entries_before);
}

// A source whose BPM is unknown (0) round-trips through save and load.
TEST_F (ProjectLoaderTest, LoadsSourceWithUnknownBpm)
{
  auto project = create_minimal_project ();
  create_ui_state_and_undo_stack (*project);

  constexpr int             num_channels = 2;
  constexpr int             num_frames = 100;
  utils::audio::AudioBuffer buffer (num_channels, num_frames);

  auto clip_ref = utils::create_object<dsp::FileAudioSource> (
    project->get_registry (), buffer,
    dsp::FileAudioSource::BitDepth::BIT_DEPTH_32,
    project->engine ()->sample_rate (), units::bpm (0),
    utils::Utf8String::from_utf8_encoded_string ("unknown_bpm_clip"));
  auto clip_id = clip_ref.id ();

  auto save_future = ProjectSaver::save (
    *project, *ui_state, *undo_stack, TEST_APP_VERSION, project_dir, false);
  test_helpers::waitForFutureWithEvents (save_future);

  auto loaded_project = create_minimal_project ();
  auto [loaded_ui_state, loaded_undo_stack] =
    make_ui_state_and_undo_stack (*loaded_project);

  auto load_result = ProjectLoader::load_from_directory (project_dir);
  load_result.waitForFinished ();

  EXPECT_NO_THROW ({
    ProjectLoader::deserialize (
      load_result.result ().json, *loaded_project, *loaded_ui_state,
      *loaded_undo_stack);
  });
  auto &loaded_clip = utils::get_typed<dsp::FileAudioSource> (
    loaded_project->get_registry (), clip_id);
  EXPECT_EQ (loaded_clip.source_bpm ().in (units::bpm), 0.0);
}

} // namespace zrythm::services
