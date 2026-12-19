// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <filesystem>
#include <memory>
#include <utility>
#include <vector>

#include "frontends/gui/backend/file_importer.h"
#include "frontends/gui/backend/track_collection_controller.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/project/port_connections_manager.h"
#include "structure/scenes/clip_slot.h"
#include "structure/scenes/scene.h"
#include "structure/tracks/audio_track.h"
#include "structure/tracks/channel_send_routing.h"
#include "structure/tracks/chord_track.h"
#include "structure/tracks/marker_track.h"
#include "structure/tracks/master_track.h"
#include "structure/tracks/midi_track.h"
#include "structure/tracks/singleton_tracks.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/track_lane.h"
#include "structure/tracks/track_lane_list.h"
#include "structure/tracks/track_routing.h"
#include "undo/undo_stack.h"
#include "utils/app_settings.h"
#include "utils/composite_object_registry.h"
#include "utils/io_utils.h"
#include "utils/object_registry.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include "helpers/arranger_object_parts.h"
#include "helpers/file_import_test_helpers.h"
#include "helpers/in_memory_settings_backend.h"
#include "helpers/mock_undo_stack.h"
#include "helpers/scoped_qcoreapplication.h"

#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include "unit/dsp/graph_helpers.h"
#include "unit/frontends/gui/backend/operation_reporter_test.h"
#include <gtest/gtest.h>

namespace zrythm::frontends::gui
{

class FileImporterTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    app_ = std::make_unique<test_helpers::ScopedQCoreApplication> ();
    // Create singleton tracks
    singleton_tracks_ = std::make_unique<structure::tracks::SingletonTracks> ();

    // Create track collection
    track_collection_ =
      std::make_unique<structure::tracks::TrackCollection> (registry_);

    // Create track routing
    track_routing_ =
      std::make_unique<structure::tracks::TrackRouting> (registry_);

    // Create track factory with dependencies
    structure::tracks::FinalTrackDependencies factory_deps{
      tempo_map_wrapper_,
      registry_,
      soloed_tracks_exist_getter_,
      {},
    };
    track_factory_ = std::make_unique<structure::tracks::TrackFactory> (
      [factory_deps] () -> structure::tracks::FinalTrackDependencies {
        return factory_deps;
      });

    // Create undo stack
    undo_stack_ = test_helpers::create_mock_undo_stack ();

    // Create and register singleton tracks
    auto master_track_ref =
      track_factory_->create_empty_track<structure::tracks::MasterTrack> ();
    auto chord_track_ref =
      track_factory_->create_empty_track<structure::tracks::ChordTrack> ();
    auto marker_track_ref =
      track_factory_->create_empty_track<structure::tracks::MarkerTrack> ();

    // Set singleton track pointers
    singleton_tracks_->setMasterTrack (
      master_track_ref.get_object_as<structure::tracks::MasterTrack> ());
    singleton_tracks_->setChordTrack (
      chord_track_ref.get_object_as<structure::tracks::ChordTrack> ());
    singleton_tracks_->setMarkerTrack (
      marker_track_ref.get_object_as<structure::tracks::MarkerTrack> ());

    // Add singleton tracks to collection
    track_collection_->add_track (master_track_ref);
    track_collection_->add_track (chord_track_ref);
    track_collection_->add_track (marker_track_ref);

    arranger_parts_ = std::make_unique<test_helpers::ArrangerObjectParts> (
      tempo_map_wrapper_, registry_, *track_collection_);

    app_settings_ = std::make_unique<utils::AppSettings> (
      std::make_unique<test_helpers::InMemorySettingsBackend> (),
      utils::UserDirectories{});

    // The operation environment and dispatcher of the importer.
    channel_send_routing_ = std::make_unique<
      structure::tracks::ChannelSendRouting> (*track_collection_);
    composite_registry_ = std::make_unique<utils::CompositeObjectRegistry> (
      registry_, app_registry_);
    environment_ = std::make_unique<operations::OperationEnvironment> (
      *composite_registry_, registry_, *undo_stack_, *track_collection_,
      *track_factory_, *track_routing_, *channel_send_routing_,
      *singleton_tracks_, port_connections_manager_,
      arranger_parts_->arranger_object_factory (),
      arranger_parts_->tempo_object_manager (), tempo_map_wrapper_,
      arranger_parts_->scenes ());
    operation_dispatcher_ = std::make_unique<operations::OperationDispatcher> (
      operation_registry_, *environment_);
    reporter_harness_ =
      std::make_unique<OperationReporterHarness> (*undo_stack_);

    // Create track collection controller
    track_collection_controller_ = std::make_unique<TrackCollectionController> (
      *operation_dispatcher_, *reporter_harness_->reporter ());

    // Create file importer
    file_importer_ = std::make_unique<FileImporter> (
      *operation_dispatcher_, tempo_map_, *reporter_harness_->reporter ());

    // Create test files
    setupTestFiles ();
  }

  void TearDown () override
  {
    file_importer_.reset ();
    track_collection_controller_.reset ();
    operation_dispatcher_.reset ();
    reporter_harness_.reset ();
    environment_.reset ();
    undo_stack_.reset ();
    track_factory_.reset ();
    track_routing_.reset ();
    arranger_parts_.reset ();
    track_collection_.reset ();
    channel_send_routing_.reset ();
    composite_registry_.reset ();
    singleton_tracks_.reset ();
  }

  void setupTestFiles ()
  {
    // Create temporary directory for test files
    temp_dir_ = utils::io::make_tmp_dir ();
    temp_dir_path_ =
      utils::Utf8String::from_qstring (temp_dir_->path ()).to_path ();

    // Create a mock audio file (WAV header with minimal data)
    audio_file_path_ = temp_dir_path_ / "test_audio.wav";
    test_helpers::write_mock_wav_file (audio_file_path_);

    // Create a mock MIDI file
    midi_file_path_ = temp_dir_path_ / "test_midi.mid";
    test_helpers::write_mock_midi_file (midi_file_path_);

    // Create a non-supported file
    unsupported_file_path_ = temp_dir_path_ / "test_file.txt";
    utils::io::set_file_contents (
      unsupported_file_path_, u8"This is not audio or MIDI");
  }

  static QString qpath (const std::filesystem::path &path)
  {
    return utils::Utf8String::from_path (path).to_qstring ();
  }

  /** Each file whose import was reported, with the reason. */
  std::vector<std::pair<QString, QString>> reported_imports () const
  {
    std::vector<std::pair<QString, QString>> failures;
    for (const auto * notification : reporter_harness_->posted ())
      {
        const auto detail = notification->detail ();
        const auto line_break = detail.indexOf (u'\n');
        failures.emplace_back (
          detail.left (line_break), detail.mid (line_break + 1));
      }
    return failures;
  }

  // Create minimal dependencies for track creation
  std::unique_ptr<test_helpers::ScopedQCoreApplication> app_;
  dsp::TempoMap                  tempo_map_{ units::sample_rate (44100.0) };
  dsp::TempoMapWrapper           tempo_map_wrapper_{ tempo_map_ };
  utils::ObjectRegistry          registry_;
  utils::ObjectRegistry          app_registry_;
  dsp::graph_test::MockTransport transport_;
  structure::tracks::SoloedTracksExistGetter soloed_tracks_exist_getter_{ [] {
    return false;
  } };

  std::unique_ptr<structure::tracks::SingletonTracks>    singleton_tracks_;
  std::unique_ptr<structure::tracks::TrackCollection>    track_collection_;
  std::unique_ptr<structure::tracks::TrackRouting>       track_routing_;
  std::unique_ptr<structure::tracks::TrackFactory>       track_factory_;
  std::unique_ptr<undo::UndoStack>                       undo_stack_;
  std::unique_ptr<utils::AppSettings>                    app_settings_;
  std::unique_ptr<structure::tracks::ChannelSendRouting> channel_send_routing_;
  structure::project::PortConnectionsManager         port_connections_manager_;
  std::unique_ptr<utils::CompositeObjectRegistry>    composite_registry_;
  std::unique_ptr<test_helpers::ArrangerObjectParts> arranger_parts_;
  operations::OperationRegistry                      operation_registry_;
  std::unique_ptr<operations::OperationEnvironment>  environment_;
  std::unique_ptr<operations::OperationDispatcher>   operation_dispatcher_;
  std::unique_ptr<OperationReporterHarness>          reporter_harness_;
  std::unique_ptr<TrackCollectionController> track_collection_controller_;
  std::unique_ptr<FileImporter>              file_importer_;

  // Test files
  std::unique_ptr<QTemporaryDir> temp_dir_;
  std::filesystem::path          temp_dir_path_;
  std::filesystem::path          audio_file_path_;
  std::filesystem::path          midi_file_path_;
  std::filesystem::path          unsupported_file_path_;
};

// Test file type detection
TEST_F (FileImporterTest, GetFileType)
{
  // Test audio file detection
  EXPECT_EQ (
    file_importer_->getFileType (qpath (audio_file_path_)),
    FileImporter::FileType::Audio);
  // Test MIDI file detection
  EXPECT_EQ (
    file_importer_->getFileType (qpath (midi_file_path_)),
    FileImporter::FileType::Midi);
  // Test unsupported file detection
  EXPECT_EQ (
    file_importer_->getFileType (qpath (unsupported_file_path_)),
    FileImporter::FileType::Unsupported);
  // Test non-existent file
  EXPECT_EQ (
    file_importer_->getFileType ("/non/existent/file.wav"),
    FileImporter::FileType::Unsupported);
}

// Test audio file detection
TEST_F (FileImporterTest, IsAudioFile)
{
  // Test valid audio file
  EXPECT_TRUE (file_importer_->isAudioFile (qpath (audio_file_path_)));
  // Test MIDI file (should not be detected as audio)
  EXPECT_FALSE (file_importer_->isAudioFile (qpath (midi_file_path_)));
  // Test unsupported file
  EXPECT_FALSE (file_importer_->isAudioFile (qpath (unsupported_file_path_)));
  // Test non-existent file
  EXPECT_FALSE (file_importer_->isAudioFile ("/non/existent/file.wav"));
}

// Test MIDI file detection
TEST_F (FileImporterTest, IsMidiFile)
{
  // Test valid MIDI file
  EXPECT_TRUE (file_importer_->isMidiFile (qpath (midi_file_path_)));
  // Test audio file (should not be detected as MIDI)
  EXPECT_FALSE (file_importer_->isMidiFile (qpath (audio_file_path_)));
  // Test unsupported file
  EXPECT_FALSE (file_importer_->isMidiFile (qpath (unsupported_file_path_)));
  // Test non-existent file
  EXPECT_FALSE (file_importer_->isMidiFile ("/non/existent/file.mid"));
}

// A MIDI file is not detected as audio
TEST_F (FileImporterTest, MidiFileIsNotDetectedAsAudio)
{
  EXPECT_EQ (
    file_importer_->getFileType (qpath (midi_file_path_)),
    FileImporter::FileType::Midi);
  EXPECT_TRUE (file_importer_->isMidiFile (qpath (midi_file_path_)));
  EXPECT_FALSE (file_importer_->isAudioFile (qpath (midi_file_path_)));
}

// The probed duration of a MIDI file is the furthest note end, in ticks
TEST_F (FileImporterTest, GetFileDurationTicksForMidiFile)
{
  // The mock MIDI file holds one note from tick 0 to file tick 96 at 96
  // PPQN, which is 960 Zrythm ticks
  EXPECT_DOUBLE_EQ (
    file_importer_->getFileDurationTicks (qpath (midi_file_path_)), 960.0);
}

// The probed duration of an audio file is its length converted to ticks
// at the tempo map's base tempo
TEST_F (FileImporterTest, GetFileDurationTicksForAudioFile)
{
  // The mock WAV file holds 2048 samples at 44100 Hz; at 120 BPM and 960
  // PPQN one second is 1920 ticks
  const auto expected_ticks = 2048.0 / 44100.0 * 1920.0;
  EXPECT_NEAR (
    file_importer_->getFileDurationTicks (qpath (audio_file_path_)),
    expected_ticks, 1e-9);
}

// Durations that cannot be determined are reported as negative values
TEST_F (FileImporterTest, GetFileDurationTicksForUnusableFiles)
{
  EXPECT_DOUBLE_EQ (
    file_importer_->getFileDurationTicks (qpath (unsupported_file_path_)), -1.0);
  EXPECT_DOUBLE_EQ (
    file_importer_->getFileDurationTicks (qpath (temp_dir_path_ / "missing.mid")),
    -1.0);
}

// Test importing empty file list
TEST_F (FileImporterTest, ImportEmptyFileListDoesNothing)
{
  const auto initial_track_count = track_collection_->track_count ();
  const auto initial_undo_count = undo_stack_->count ();

  file_importer_->importFiles (QStringList{}, 0.0, nullptr);

  EXPECT_TRUE (reported_imports ().empty ());
  // Should not have created any tracks
  EXPECT_EQ (track_collection_->track_count (), initial_track_count);
  // Should not have pushed any commands
  EXPECT_EQ (undo_stack_->count (), initial_undo_count);
}

// Test importing multiple files
TEST_F (FileImporterTest, ImportFilesImportsAllFilesInOneUndoStep)
{
  const auto initial_track_count = track_collection_->track_count ();
  const auto initial_undo_count = undo_stack_->count ();

  const QStringList files{ qpath (audio_file_path_), qpath (midi_file_path_) };
  file_importer_->importFiles (files, 0.0, nullptr);

  EXPECT_TRUE (reported_imports ().empty ());
  // Should have created two new tracks (one audio, one MIDI)
  EXPECT_EQ (track_collection_->track_count (), initial_track_count + 2);
  // Should have pushed commands to undo stack
  EXPECT_EQ (undo_stack_->count (), initial_undo_count + 1);
  // Single undo should undo all import operations
  undo_stack_->undo ();
  EXPECT_EQ (track_collection_->track_count (), initial_track_count);
  // Single redo should redo all import operations
  undo_stack_->redo ();
  EXPECT_EQ (track_collection_->track_count (), initial_track_count + 2);
}

TEST_F (FileImporterTest, ImportFilesToLaneImportsIntoTheTrack)
{
  auto * midi_track = qobject_cast<structure::tracks::MidiTrack *> (
    track_collection_controller_->addTrack (
      structure::tracks::Track::Type::Midi));
  midi_track->lanes ()->create_missing_lanes (1);

  // Imported files land in the target lane
  const QStringList files{ qpath (midi_file_path_) };
  file_importer_->importFilesToLane (
    files, 50.0, midi_track, midi_track->lanes ()->at (1));

  EXPECT_TRUE (reported_imports ().empty ());
  const auto first_lane_clips =
    midi_track->lanes ()
      ->at (0)
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::MidiClip>::get_sorted_children_view ();
  EXPECT_TRUE (first_lane_clips.empty ());
  const auto clips =
    midi_track->lanes ()
      ->at (1)
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::MidiClip>::get_sorted_children_view ();
  ASSERT_EQ (clips.size (), 1u);
  EXPECT_DOUBLE_EQ ((*clips.begin ())->position ()->ticks (), 50.0);
}

// Test importing unsupported files
TEST_F (FileImporterTest, ImportFilesOnUnsupportedFileReportsTheFile)
{
  const auto initial_track_count = track_collection_->track_count ();
  const auto initial_undo_count = undo_stack_->count ();

  file_importer_->importFiles (
    QStringList{ qpath (unsupported_file_path_) }, 0.0, nullptr);

  ASSERT_EQ (reported_imports ().size (), 1u);
  EXPECT_EQ (reported_imports ().front ().first, qpath (unsupported_file_path_));
  EXPECT_EQ (
    reported_imports ().front ().second,
    QStringLiteral ("Unsupported file type"));
  // Should not have created any tracks for unsupported files
  EXPECT_EQ (track_collection_->track_count (), initial_track_count);
  // Empty macros are discarded, so nothing should be pushed when no files
  // are processed
  EXPECT_EQ (undo_stack_->count (), initial_undo_count);
}

// Importing a MIDI file without notes is refused without creating a track
TEST_F (FileImporterTest, ImportFilesOnEmptyMidiFileReportsTheFile)
{
  const auto initial_track_count = track_collection_->track_count ();
  const auto initial_undo_count = undo_stack_->count ();

  file_importer_->importFiles (
    QStringList{ qpath (
      std::filesystem::path (TEST_MIDI_FILES_DIR)
      / "empty_midi_file_type1.mid") },
    0.0, nullptr);

  ASSERT_EQ (reported_imports ().size (), 1u);
  EXPECT_EQ (
    reported_imports ().front ().second,
    QStringLiteral ("MIDI file contains no notes"));
  EXPECT_EQ (track_collection_->track_count (), initial_track_count);
  // Empty macros are discarded, so nothing should be pushed when no files
  // are processed
  EXPECT_EQ (undo_stack_->count (), initial_undo_count);
}

// Importing an audio file into a MIDI track is refused
TEST_F (FileImporterTest, ImportFilesIntoWrongKindTrackReportsTheFiles)
{
  auto * midi_track = qobject_cast<structure::tracks::MidiTrack *> (
    track_collection_controller_->addTrack (
      structure::tracks::Track::Type::Midi));
  const auto initial_clip_count =
    midi_track->lanes ()
      ->at (0)
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::MidiClip>::get_sorted_children_view ()
      .size ();

  file_importer_->importFiles (
    QStringList{ qpath (audio_file_path_) }, 0.0, midi_track);

  ASSERT_EQ (reported_imports ().size (), 1u);
  EXPECT_EQ (
    reported_imports ().front ().second,
    QStringLiteral ("Audio files can only be imported into audio tracks"));
  EXPECT_EQ (
    midi_track->lanes ()
      ->at (0)
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::MidiClip>::get_sorted_children_view ()
      .size (),
    initial_clip_count);
}

// Importing into a lane without its track is refused
TEST_F (FileImporterTest, ImportFilesToLaneRefusesALaneWithoutTrack)
{
  auto * midi_track = qobject_cast<structure::tracks::MidiTrack *> (
    track_collection_controller_->addTrack (
      structure::tracks::Track::Type::Midi));

  file_importer_->importFilesToLane (
    QStringList{ qpath (midi_file_path_) }, 0.0, nullptr,
    midi_track->lanes ()->getFirstLane ());

  ASSERT_EQ (reported_imports ().size (), 1u);
  EXPECT_TRUE (
    reported_imports ().front ().second.contains ("requires the track"));
}

// Test importing file to clip slot
TEST_F (FileImporterTest, ImportFileToClipSlotImportsAudio)
{
  // The slot of the track in a scene of the clip launcher
  auto * audio_track = qobject_cast<structure::tracks::AudioTrack *> (
    track_collection_controller_->addTrack (
      structure::tracks::Track::Type::Audio));
  auto *     scene = arranger_parts_->clip_launcher ().addScene ();
  auto *     clip_slot = scene->clipSlots ()->clipSlotForTrack (audio_track);
  const auto initial_undo_count = undo_stack_->count ();

  file_importer_->importFileToClipSlot (
    qpath (audio_file_path_), audio_track, scene, clip_slot);

  EXPECT_TRUE (reported_imports ().empty ());
  // Should have pushed commands to undo stack
  EXPECT_EQ (undo_stack_->count (), initial_undo_count + 1);
  // Clip slot should now have a clip
  EXPECT_NE (clip_slot->clip (), nullptr);
}

// Importing without a clip slot is refused
TEST_F (FileImporterTest, ImportFileToClipSlotRefusesMissingSlot)
{
  auto * midi_track = qobject_cast<structure::tracks::MidiTrack *> (
    track_collection_controller_->addTrack (
      structure::tracks::Track::Type::Midi));
  auto * scene = arranger_parts_->clip_launcher ().addScene ();

  file_importer_->importFileToClipSlot (
    qpath (midi_file_path_), midi_track, scene, nullptr);

  ASSERT_EQ (reported_imports ().size (), 1u);
  EXPECT_EQ (
    reported_imports ().front ().second,
    QStringLiteral ("No clip slot found for the track"));
}

// Importing an audio file into a MIDI track's clip slot is refused
TEST_F (FileImporterTest, ImportFileToClipSlotRefusesAudioIntoAMidiTrack)
{
  auto * midi_track = qobject_cast<structure::tracks::MidiTrack *> (
    track_collection_controller_->addTrack (
      structure::tracks::Track::Type::Midi));
  auto * scene = arranger_parts_->clip_launcher ().addScene ();
  auto * clip_slot = scene->clipSlots ()->clipSlotForTrack (midi_track);

  file_importer_->importFileToClipSlot (
    qpath (audio_file_path_), midi_track, scene, clip_slot);

  ASSERT_EQ (reported_imports ().size (), 1u);
  EXPECT_EQ (
    reported_imports ().front ().second,
    QStringLiteral ("the track takes no audio clips"));
  EXPECT_EQ (clip_slot->clip (), nullptr);
}

} // namespace zrythm::frontends::gui
