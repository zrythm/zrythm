// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "dsp/midi_file.h"
#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/tick_types.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_factory.h"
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
#include "structure/tracks/track_all.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/track_lane.h"
#include "structure/tracks/track_lane_list.h"
#include "structure/tracks/track_routing.h"
#include "undo/undo_stack.h"
#include "utils/composite_object_registry.h"
#include "utils/io_utils.h"
#include "utils/object_registry.h"
#include "utils/qt.h"
#include "utils/refusal.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QString>
#include <QTemporaryDir>
#include <QUuid>

#include "helpers/arranger_object_parts.h"
#include "helpers/file_import_test_helpers.h"
#include "helpers/scoped_qcoreapplication.h"

#include "operations/builtin_operations.h"
#include "operations/import_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include "operations_test_helpers.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

namespace
{

using structure::arrangement::ArrangerObjectOwner;
using structure::arrangement::AudioClip;
using structure::arrangement::MidiClip;
using structure::tracks::AudioTrack;
using structure::tracks::MidiTrack;
using structure::tracks::Track;
using structure::tracks::TrackLane;

class ImportOperationsTest
    : public ::testing::Test,
      public test_helpers::ScopedQCoreApplication
{
protected:
  void SetUp () override
  {
    tempo_map_ = std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
    tempo_map_wrapper_ = std::make_unique<dsp::TempoMapWrapper> (*tempo_map_);
    composite_registry_ = std::make_unique<utils::CompositeObjectRegistry> (
      registry_, app_registry_);
    track_collection_ =
      std::make_unique<structure::tracks::TrackCollection> (registry_);
    track_routing_ =
      std::make_unique<structure::tracks::TrackRouting> (registry_);
    channel_send_routing_ = std::make_unique<
      structure::tracks::ChannelSendRouting> (*track_collection_);
    singleton_tracks_ = std::make_unique<structure::tracks::SingletonTracks> ();
    port_connections_manager_ =
      std::make_unique<structure::project::PortConnectionsManager> ();

    const structure::tracks::FinalTrackDependencies track_deps{
      *tempo_map_wrapper_,
      registry_,
      structure::tracks::SoloedTracksExistGetter{ [] () { return false; } },
      {}
    };
    track_factory_ = std::make_unique<structure::tracks::TrackFactory> (
      [track_deps] () { return track_deps; });

    auto master_ref =
      track_factory_->create_empty_track<structure::tracks::MasterTrack> ();
    auto chord_ref =
      track_factory_->create_empty_track<structure::tracks::ChordTrack> ();
    auto marker_ref =
      track_factory_->create_empty_track<structure::tracks::MarkerTrack> ();
    singleton_tracks_->setMasterTrack (
      master_ref.get_object_as<structure::tracks::MasterTrack> ());
    singleton_tracks_->setChordTrack (
      chord_ref.get_object_as<structure::tracks::ChordTrack> ());
    singleton_tracks_->setMarkerTrack (
      marker_ref.get_object_as<structure::tracks::MarkerTrack> ());
    track_collection_->add_track (master_ref);
    track_collection_->add_track (chord_ref);
    track_collection_->add_track (marker_ref);

    arranger_parts_ = std::make_unique<test_helpers::ArrangerObjectParts> (
      *tempo_map_wrapper_, registry_, *track_collection_);

    undo_stack_ = std::make_unique<undo::UndoStack> ([] (auto action, bool) {
      action ();
    });

    register_builtin_operations (operation_registry_);
    environment_ = std::make_unique<OperationEnvironment> (
      *composite_registry_, registry_, *undo_stack_, *track_collection_,
      *track_factory_, *track_routing_, *channel_send_routing_,
      *singleton_tracks_, *port_connections_manager_,
      arranger_parts_->arranger_object_factory (),
      arranger_parts_->tempo_object_manager (), *tempo_map_wrapper_,
      arranger_parts_->scenes ());
    dispatcher_ = std::make_unique<OperationDispatcher> (
      operation_registry_, *environment_);

    temp_dir_ = utils::io::make_tmp_dir ();
    temp_dir_path_ =
      utils::Utf8String::from_qstring (temp_dir_->path ()).to_path ();
    audio_file_path_ = temp_dir_path_ / "test_audio.wav";
    test_helpers::write_mock_wav_file (audio_file_path_);
    midi_file_path_ = temp_dir_path_ / "test_midi.mid";
    test_helpers::write_mock_midi_file (midi_file_path_);
    unsupported_file_path_ = temp_dir_path_ / "test_file.txt";
    utils::io::set_file_contents (
      unsupported_file_path_, u8"This is not audio or MIDI");
  }

  void TearDown () override
  {
    dispatcher_.reset ();
    environment_.reset ();
    arranger_parts_.reset ();
    singleton_tracks_.reset ();
    channel_send_routing_.reset ();
    track_routing_.reset ();
    track_collection_.reset ();
    track_factory_.reset ();
    port_connections_manager_.reset ();
    undo_stack_.reset ();
    composite_registry_.reset ();
    tempo_map_wrapper_.reset ();
    tempo_map_.reset ();
  }

  OperationReport dispatch (OperationId id, const nlohmann::json &params) const
  {
    const auto * op = operation_registry_.find (id);
    if (op == nullptr)
      {
        return {};
      }
    const auto revision =
      op->requires_expected_revision ()
        ? std::optional<std::uint64_t>{ undo_stack_->revision () }
        : std::nullopt;
    return dispatcher_->dispatch (
      id, params, DispatchOptions{ .expected_revision = revision });
  }

  OperationReport invoke_files (
    std::vector<utils::Utf8String>            paths,
    std::optional<dsp::TimelineTick>          ticks = std::nullopt,
    std::optional<structure::tracks::Track *> track = std::nullopt,
    std::optional<TrackLane *>                lane = std::nullopt) const
  {
    return dispatcher_->invoke (
      project_import_files_operation (), std::move (paths), ticks, track, lane);
  }

  OperationReport invoke_clip_slot (
    structure::scenes::ClipSlot * slot,
    const utils::Utf8String      &path) const
  {
    return dispatcher_->invoke (clip_import_file_operation (), slot, path);
  }

  static std::vector<std::string>
  result_strings (const OperationReport &report, std::string_view key)
  {
    std::vector<std::string> values;
    if (!report.result.is_object ())
      {
        return values;
      }
    const auto it = report.result.find (std::string (key));
    if (it == report.result.end () || !it->is_array ())
      {
        return values;
      }
    for (const auto &entry : *it)
      {
        if (entry.is_string ())
          {
            values.push_back (entry.get<std::string> ());
          }
      }
    return values;
  }

  static std::vector<nlohmann::json> warnings_of (const OperationReport &report)
  {
    std::vector<nlohmann::json> warnings;
    if (!report.result.is_object ())
      {
        return warnings;
      }
    const auto it = report.result.find ("warnings");
    if (it == report.result.end () || !it->is_array ())
      {
        return warnings;
      }
    for (const auto &entry : *it)
      {
        warnings.push_back (entry);
      }
    return warnings;
  }

  Track * track_of_result (const OperationReport &report, size_t index) const
  {
    const auto tracks = result_strings (report, "tracks");
    const auto uuid = QUuid::fromString (
      utils::Utf8String::from_utf8_encoded_string (tracks.at (index))
        .to_qstring ());
    return environment_->find_track (uuid);
  }

  MidiTrack * add_midi_track ()
  {
    auto   ref = track_factory_->create_empty_track<MidiTrack> ();
    auto * track = ref.get_object_as<MidiTrack> ();
    track_collection_->add_track (ref);
    track->lanes ()->create_missing_lanes (0);
    return track;
  }

  AudioTrack * add_audio_track ()
  {
    auto   ref = track_factory_->create_empty_track<AudioTrack> ();
    auto * track = ref.get_object_as<AudioTrack> ();
    track_collection_->add_track (ref);
    track->lanes ()->create_missing_lanes (0);
    return track;
  }

  /** The clip slot of @p track in a new scene of the clip launcher. */
  structure::scenes::ClipSlot * add_clip_slot (Track &track)
  {
    auto * scene = arranger_parts_->clip_launcher ().addScene ();
    return scene->clipSlots ()->clipSlotForTrack (&track);
  }

  template <typename ClipT>
  static std::vector<ClipT *> clips_in_lane (TrackLane &lane)
  {
    const auto clips = lane.structure::arrangement::ArrangerObjectOwner<
      ClipT>::get_sorted_children_view ();
    return { clips.begin (), clips.end () };
  }

  static utils::Utf8String
  path_in (const std::filesystem::path &dir, const char * name)
  {
    return utils::Utf8String::from_path (dir / name);
  }

  /**
   * Writes a two-note-track and a one-note-track MIDI file, both named
   * "notes", and returns their paths.
   */
  std::pair<std::filesystem::path, std::filesystem::path>
  write_lane_stacking_midi_files ()
  {
    const dsp::MidiFile::NoteTrack note{
      .name = utils::Utf8String::from_utf8_encoded_string ("notes"),
      .notes = { { .pitch = 60,
                   .velocity = 100,
                   .midi_channel = 0,
                   .start_ticks = units::ticks (0.0),
                   .end_ticks = units::ticks (960.0) } },
    };
    const std::array<const dsp::MidiFile::NoteTrack, 2> two_tracks{ note, note };
    const std::array<const dsp::MidiFile::NoteTrack, 1> one_track{ note };
    const auto two_tracks_path = temp_dir_path_ / "two_tracks.mid";
    const auto one_track_path = temp_dir_path_ / "one_track.mid";
    dsp::MidiFile::write_to_file (
      two_tracks_path, dsp::MidiFile::Format::MIDI1, units::bpm (120.0),
      dsp::TimeSignature{ 4, 4 }, two_tracks);
    dsp::MidiFile::write_to_file (
      one_track_path, dsp::MidiFile::Format::MIDI0, units::bpm (120.0),
      dsp::TimeSignature{ 4, 4 }, one_track);
    return { two_tracks_path, one_track_path };
  }

  utils::ObjectRegistry                                  registry_;
  utils::ObjectRegistry                                  app_registry_;
  std::unique_ptr<dsp::TempoMap>                         tempo_map_;
  std::unique_ptr<dsp::TempoMapWrapper>                  tempo_map_wrapper_;
  std::unique_ptr<utils::CompositeObjectRegistry>        composite_registry_;
  std::unique_ptr<structure::tracks::TrackCollection>    track_collection_;
  std::unique_ptr<structure::tracks::TrackRouting>       track_routing_;
  std::unique_ptr<structure::tracks::ChannelSendRouting> channel_send_routing_;
  std::unique_ptr<structure::tracks::SingletonTracks>    singleton_tracks_;
  std::unique_ptr<structure::project::PortConnectionsManager>
                                                     port_connections_manager_;
  std::unique_ptr<structure::tracks::TrackFactory>   track_factory_;
  std::unique_ptr<test_helpers::ArrangerObjectParts> arranger_parts_;
  std::unique_ptr<undo::UndoStack>                   undo_stack_;
  OperationRegistry                                  operation_registry_;
  std::unique_ptr<OperationEnvironment>              environment_;
  std::unique_ptr<OperationDispatcher>               dispatcher_;

  std::unique_ptr<QTemporaryDir> temp_dir_;
  std::filesystem::path          temp_dir_path_;
  std::filesystem::path          audio_file_path_;
  std::filesystem::path          midi_file_path_;
  std::filesystem::path          unsupported_file_path_;
};

} // namespace

// Test importing single audio file
TEST_F (ImportOperationsTest, ImportFilesCreatesAnAudioTrackWithAClip)
{
  const auto report = invoke_files (
    { utils::Utf8String::from_path (audio_file_path_) },
    dsp::TimelineTick{ units::ticks (480.0) });
  ASSERT_TRUE (report.applied ()) << report.message;

  const auto tracks = result_strings (report, "tracks");
  const auto clips = result_strings (report, "clips");
  ASSERT_EQ (tracks.size (), 1u);
  ASSERT_EQ (clips.size (), 1u);
  // One undo step groups the track and its clip
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QStringLiteral ("Import Files"));

  auto * track = track_of_result (report, 0);
  ASSERT_NE (track, nullptr);
  EXPECT_EQ (track->type (), Track::Type::Audio);
  EXPECT_EQ (track->name (), QStringLiteral ("test_audio"));
  const auto lane_clips = clips_in_lane<AudioClip> (*track->lanes ()->at (0));
  ASSERT_EQ (lane_clips.size (), 1u);
  EXPECT_EQ (id_of (*lane_clips.front ()), clips.front ());
  EXPECT_DOUBLE_EQ (lane_clips.front ()->position ()->ticks (), 480.0);
  EXPECT_FALSE (track->lanes ()->lanesVisible ());

  // Undo should remove the track
  undo_stack_->undo ();
  EXPECT_EQ (track_collection_->track_count (), 3);
  // Redo should add the track back
  undo_stack_->redo ();
  ASSERT_EQ (track_collection_->track_count (), 4);
  auto * redone_track = track_of_result (report, 0);
  ASSERT_NE (redone_track, nullptr);
  EXPECT_EQ (
    clips_in_lane<AudioClip> (*redone_track->lanes ()->at (0)), lane_clips);
}

// Test importing single MIDI file
TEST_F (ImportOperationsTest, ImportFilesCreatesAMidiTrackWithTheNotes)
{
  const auto report =
    invoke_files ({ utils::Utf8String::from_path (midi_file_path_) });
  ASSERT_TRUE (report.applied ()) << report.message;

  const auto tracks = result_strings (report, "tracks");
  const auto clips = result_strings (report, "clips");
  ASSERT_EQ (tracks.size (), 1u);
  ASSERT_EQ (clips.size (), 1u);

  auto * track = track_of_result (report, 0);
  ASSERT_NE (track, nullptr);
  EXPECT_EQ (track->type (), Track::Type::Midi);
  // the track is named after the imported file
  EXPECT_EQ (track->name (), QStringLiteral ("test_midi"));
  // lane 0 holds one clip containing the mock file's single C4 note
  const auto lane_clips = clips_in_lane<MidiClip> (*track->lanes ()->at (0));
  ASSERT_EQ (lane_clips.size (), 1u);
  auto * clip = lane_clips.front ();
  EXPECT_EQ (id_of (*clip), clips.front ());
  EXPECT_DOUBLE_EQ (clip->position ()->ticks (), 0.0);
  // the clip is sized to the note content
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 960.0);
  EXPECT_DOUBLE_EQ (clip->loopEndPosition ()->ticks (), 960.0);

  const auto notes = clip->structure::arrangement::ArrangerObjectOwner<
    structure::arrangement::MidiNote>::get_sorted_children_view ();
  ASSERT_EQ (notes.size (), 1u);
  const auto * note = *notes.begin ();
  EXPECT_EQ (note->pitch (), 60);
  EXPECT_EQ (note->velocity (), 64);
  EXPECT_DOUBLE_EQ (note->position ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (
    note->position ()->ticks () + note->length ()->ticks (), 960.0);
}

// Imported tracks are named after their file's basename, made unique when
// two files share a basename
TEST_F (ImportOperationsTest, ImportFilesNamesTracksUniquelyFromTheBasename)
{
  const auto other_dir = temp_dir_path_ / "other";
  std::filesystem::create_directories (other_dir);
  const auto second_midi_path = other_dir / "test_midi.mid";
  test_helpers::write_mock_midi_file (second_midi_path);

  const auto report = invoke_files (
    { utils::Utf8String::from_path (midi_file_path_),
      utils::Utf8String::from_path (second_midi_path) });
  ASSERT_TRUE (report.applied ()) << report.message;

  ASSERT_EQ (result_strings (report, "tracks").size (), 2u);
  EXPECT_EQ (result_strings (report, "clips").size (), 2u);
  auto * first = track_of_result (report, 0);
  auto * second = track_of_result (report, 1);
  ASSERT_NE (first, nullptr);
  ASSERT_NE (second, nullptr);
  EXPECT_EQ (first->name (), QStringLiteral ("test_midi"));
  EXPECT_EQ (second->name (), QStringLiteral ("test_midi 1"));
}

// A multi-track MIDI file creates one clip per MIDI track, each on its own
// lane inside a single imported track
TEST_F (ImportOperationsTest, ImportFilesMultiTrackMidiImportsLanesAndShowsThem)
{
  const auto report = invoke_files (
    { utils::Utf8String::from_path (
      std::filesystem::path (TEST_MIDI_FILES_DIR)
      / "format_1_two_tracks_with_data.mid") });
  ASSERT_TRUE (report.applied ()) << report.message;

  const auto tracks = result_strings (report, "tracks");
  const auto clips = result_strings (report, "clips");
  ASSERT_EQ (tracks.size (), 1u);
  ASSERT_EQ (clips.size (), 2u);
  auto * track = track_of_result (report, 0);
  ASSERT_NE (track, nullptr);
  EXPECT_EQ (track->type (), Track::Type::Midi);

  // Each note track becomes a clip in its own lane
  const auto lane_count = track->lanes ()->size ();
  ASSERT_GE (lane_count, 3u);
  for (const auto lane_index : std::views::iota (0uz, 2uz))
    {
      const auto lane_clips =
        clips_in_lane<MidiClip> (*track->lanes ()->at (lane_index));
      ASSERT_EQ (lane_clips.size (), 1u);
      EXPECT_GT (lane_clips.front ()->length ()->ticks (), 0.0);
      EXPECT_EQ (
        std::ranges::find (clips, id_of (*lane_clips.front ())) != clips.end (),
        true);
    }
  // the trailing lane stays empty
  EXPECT_TRUE (
    clips_in_lane<MidiClip> (*track->lanes ()->at (lane_count - 1)).empty ());
  EXPECT_TRUE (track->lanes ()->lanesVisible ());

  // Test undo/redo of a multi-track MIDI import restores the clips
  undo_stack_->undo ();
  EXPECT_EQ (track_collection_->track_count (), 3);
  undo_stack_->redo ();
  ASSERT_EQ (track_collection_->track_count (), 4);
  auto * redone_track = track_of_result (report, 0);
  ASSERT_NE (redone_track, nullptr);
  const auto redone_clips =
    clips_in_lane<MidiClip> (*redone_track->lanes ()->at (0));
  ASSERT_EQ (redone_clips.size (), 1u);
  const auto notes =
    redone_clips.front ()
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::MidiNote>::get_sorted_children_view ();
  EXPECT_FALSE (notes.empty ());
}

TEST_F (
  ImportOperationsTest,
  ImportFilesRecordsAWarningForAFailingFileAndImportsTheOthers)
{
  const auto report = invoke_files (
    { utils::Utf8String::from_path (unsupported_file_path_),
      utils::Utf8String::from_path (audio_file_path_) });
  ASSERT_TRUE (report.applied ()) << report.message;

  EXPECT_EQ (result_strings (report, "tracks").size (), 1u);
  EXPECT_EQ (result_strings (report, "clips").size (), 1u);
  // The warning names the failing file and the reason
  const auto warnings = warnings_of (report);
  ASSERT_EQ (warnings.size (), 1u);
  EXPECT_EQ (
    warnings.front ().at ("path").get<std::string> (),
    utils::Utf8String::from_path (unsupported_file_path_).str ());
  EXPECT_EQ (
    warnings.front ().at ("message").get<std::string> (),
    "Unsupported file type");
}

// Importing a MIDI file without notes is refused without creating a track
TEST_F (ImportOperationsTest, ImportFilesRefusesAnEmptyMidiFileAndPushesNoHistory)
{
  const auto report = invoke_files (
    { utils::Utf8String::from_path (
      std::filesystem::path (TEST_MIDI_FILES_DIR)
      / "empty_midi_file_type1.mid") });
  ASSERT_TRUE (report.applied ()) << report.message;

  EXPECT_TRUE (result_strings (report, "tracks").empty ());
  EXPECT_TRUE (result_strings (report, "clips").empty ());
  const auto warnings = warnings_of (report);
  ASSERT_EQ (warnings.size (), 1u);
  EXPECT_EQ (
    warnings.front ().at ("message").get<std::string> (),
    "MIDI file contains no notes");
  // Empty macros are discarded, so nothing should be pushed when no files
  // are processed
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_EQ (track_collection_->track_count (), 3);
}

TEST_F (ImportOperationsTest, ImportFilesRecordsAWarningForAnUnsupportedFile)
{
  const auto report =
    invoke_files ({ utils::Utf8String::from_path (unsupported_file_path_) });
  ASSERT_TRUE (report.applied ()) << report.message;

  // Should not have created any tracks for unsupported files
  EXPECT_TRUE (result_strings (report, "tracks").empty ());
  EXPECT_TRUE (result_strings (report, "clips").empty ());
  const auto warnings = warnings_of (report);
  ASSERT_EQ (warnings.size (), 1u);
  EXPECT_EQ (
    warnings.front ().at ("message").get<std::string> (),
    "Unsupported file type");
  // Empty macros are discarded, so nothing should be pushed when no files
  // are processed
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_EQ (track_collection_->track_count (), 3);
}

// Importing a file into a track that takes no clip of its kind is refused
TEST_F (ImportOperationsTest, ImportFilesRecordsWarningsForTracksOfTheWrongKind)
{
  auto * midi_track = add_midi_track ();
  auto * audio_track = add_audio_track ();

  // Importing an audio file into a MIDI track is refused
  const auto audio_into_midi = invoke_files (
    { utils::Utf8String::from_path (audio_file_path_) }, std::nullopt,
    static_cast<Track *> (midi_track));
  ASSERT_TRUE (audio_into_midi.applied ()) << audio_into_midi.message;
  auto warnings = warnings_of (audio_into_midi);
  ASSERT_EQ (warnings.size (), 1u);
  EXPECT_EQ (
    warnings.front ().at ("message").get<std::string> (),
    "Audio files can only be imported into audio tracks");
  EXPECT_TRUE (clips_in_lane<MidiClip> (*midi_track->lanes ()->at (0)).empty ());

  // Importing a MIDI file into an audio track is refused
  const auto midi_into_audio = invoke_files (
    { utils::Utf8String::from_path (midi_file_path_) }, std::nullopt,
    static_cast<Track *> (audio_track));
  ASSERT_TRUE (midi_into_audio.applied ()) << midi_into_audio.message;
  warnings = warnings_of (midi_into_audio);
  ASSERT_EQ (warnings.size (), 1u);
  EXPECT_EQ (
    warnings.front ().at ("message").get<std::string> (),
    "MIDI files can only be imported into MIDI or instrument tracks");
  EXPECT_TRUE (
    clips_in_lane<AudioClip> (*audio_track->lanes ()->at (0)).empty ());
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Files dropped together onto a track stack their clips in consecutive
// lanes, all starting at the drop position
TEST_F (ImportOperationsTest, ImportFilesIntoATrackStacksFilesInConsecutiveLanes)
{
  auto * midi_track = add_midi_track ();
  const auto [two_tracks_path, one_track_path] =
    write_lane_stacking_midi_files ();

  const auto report = invoke_files (
    { utils::Utf8String::from_path (two_tracks_path),
      utils::Utf8String::from_path (one_track_path) },
    dsp::TimelineTick{ units::ticks (100.0) },
    static_cast<Track *> (midi_track));
  ASSERT_TRUE (report.applied ()) << report.message;

  EXPECT_TRUE (result_strings (report, "tracks").empty ());
  EXPECT_EQ (result_strings (report, "clips").size (), 3u);
  for (const auto lane_index : std::views::iota (0uz, 3uz))
    {
      const auto clips =
        clips_in_lane<MidiClip> (*midi_track->lanes ()->at (lane_index));
      ASSERT_EQ (clips.size (), 1u) << "lane " << lane_index;
      EXPECT_DOUBLE_EQ (clips.front ()->position ()->ticks (), 100.0)
        << "lane " << lane_index;
    }
  EXPECT_TRUE (midi_track->lanes ()->lanesVisible ());
}

TEST_F (ImportOperationsTest, ImportFilesIntoAGivenLaneStartsAtThatLane)
{
  // MIDI files import into the target lane
  auto * midi_track = add_midi_track ();
  midi_track->lanes ()->create_missing_lanes (1);
  const auto report = invoke_files (
    { utils::Utf8String::from_path (midi_file_path_) },
    dsp::TimelineTick{ units::ticks (50.0) }, static_cast<Track *> (midi_track),
    static_cast<TrackLane *> (midi_track->lanes ()->at (1)));
  ASSERT_TRUE (report.applied ()) << report.message;

  EXPECT_EQ (result_strings (report, "clips").size (), 1u);
  EXPECT_TRUE (clips_in_lane<MidiClip> (*midi_track->lanes ()->at (0)).empty ());
  const auto lane_clips =
    clips_in_lane<MidiClip> (*midi_track->lanes ()->at (1));
  ASSERT_EQ (lane_clips.size (), 1u);
  EXPECT_DOUBLE_EQ (lane_clips.front ()->position ()->ticks (), 50.0);
  EXPECT_TRUE (midi_track->lanes ()->lanesVisible ());

  // Audio files are imported into the target lane
  auto * audio_track = add_audio_track ();
  audio_track->lanes ()->create_missing_lanes (1);
  const auto audio_report = invoke_files (
    { utils::Utf8String::from_path (audio_file_path_) },
    dsp::TimelineTick{ units::ticks (50.0) }, static_cast<Track *> (audio_track),
    static_cast<TrackLane *> (audio_track->lanes ()->at (1)));
  ASSERT_TRUE (audio_report.applied ()) << audio_report.message;
  EXPECT_TRUE (
    clips_in_lane<AudioClip> (*audio_track->lanes ()->at (0)).empty ());
  const auto audio_lane_clips =
    clips_in_lane<AudioClip> (*audio_track->lanes ()->at (1));
  ASSERT_EQ (audio_lane_clips.size (), 1u);
  EXPECT_DOUBLE_EQ (audio_lane_clips.front ()->position ()->ticks (), 50.0);
  EXPECT_TRUE (audio_track->lanes ()->lanesVisible ());
}

TEST_F (ImportOperationsTest, ImportFilesRefusesALaneWithoutItsTrack)
{
  auto *     midi_track = add_midi_track ();
  const auto report = invoke_files (
    { utils::Utf8String::from_path (midi_file_path_) }, std::nullopt,
    std::nullopt,
    static_cast<TrackLane *> (midi_track->lanes ()->getFirstLane ()));

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (report.message.find ("requires the track"), std::string::npos);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (ImportOperationsTest, ImportFilesRefusesALaneOfAnotherTrack)
{
  auto *     first_track = add_midi_track ();
  auto *     second_track = add_midi_track ();
  const auto report = invoke_files (
    { utils::Utf8String::from_path (midi_file_path_) }, std::nullopt,
    static_cast<Track *> (first_track),
    static_cast<TrackLane *> (second_track->lanes ()->getFirstLane ()));

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (report.message.find ("does not belong"), std::string::npos);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (ImportOperationsTest, ImportFilesParsesJsonArguments)
{
  const auto report = dispatch (
    OperationId{
      "project", "import_files"
  },
    nlohmann::json{
      { "paths",
        nlohmann::json::array (
          { utils::Utf8String::from_path (midi_file_path_).str () }) },
      { "ticks", 480 },
    });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto tracks = result_strings (report, "tracks");
  const auto clips = result_strings (report, "clips");
  ASSERT_EQ (tracks.size (), 1u);
  ASSERT_EQ (clips.size (), 1u);
  auto * track = track_of_result (report, 0);
  ASSERT_NE (track, nullptr);
  const auto lane_clips = clips_in_lane<MidiClip> (*track->lanes ()->at (0));
  ASSERT_EQ (lane_clips.size (), 1u);
  EXPECT_DOUBLE_EQ (lane_clips.front ()->position ()->ticks (), 480.0);

  const auto empty_report = dispatch (
    OperationId{
      "project", "import_files"
  },
    nlohmann::json{ { "paths", nlohmann::json::array () } });
  ASSERT_TRUE (empty_report.refused ());
  EXPECT_EQ (empty_report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_NE (empty_report.message.find ("parameter 'paths'"), std::string::npos);
}

// An import into a lane beyond the first survives being undone and
// redone, including the lane trimming that undo performs
TEST_F (ImportOperationsTest, ImportFilesUndoesAnImportIntoAHigherLane)
{
  auto * midi_track = add_midi_track ();
  midi_track->lanes ()->create_missing_lanes (1);
  const auto clips_in_higher_lane = [midi_track] () {
    if (1 >= midi_track->lanes ()->size ())
      {
        return size_t{ 0 };
      }
    return clips_in_lane<MidiClip> (*midi_track->lanes ()->at (1)).size ();
  };
  const auto report = invoke_files (
    { utils::Utf8String::from_path (midi_file_path_) }, std::nullopt,
    static_cast<Track *> (midi_track),
    static_cast<TrackLane *> (midi_track->lanes ()->at (1)));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (clips_in_higher_lane (), 1u);

  undo_stack_->undo ();
  EXPECT_EQ (clips_in_higher_lane (), 0u);
  undo_stack_->redo ();
  EXPECT_EQ (clips_in_higher_lane (), 1u);
}

TEST_F (
  ImportOperationsTest,
  ImportFilesRefusesAMidiClipPastTheTickBoundWithoutCreatingATrack)
{
  const auto report = invoke_files (
    { utils::Utf8String::from_path (midi_file_path_) },
    dsp::TimelineTick{ units::ticks (kMaxTicks - 10.0) });
  ASSERT_TRUE (report.applied ()) << report.message;

  EXPECT_TRUE (result_strings (report, "tracks").empty ());
  EXPECT_TRUE (result_strings (report, "clips").empty ());
  const auto warnings = warnings_of (report);
  ASSERT_EQ (warnings.size (), 1u);
  const auto message = warnings.front ().at ("message").get<std::string> ();
  EXPECT_EQ (message.find ("Failed to import MIDI track 1 ("), 0u);
  EXPECT_NE (
    message.find ("the end of the clip must be at most"), std::string::npos);
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_EQ (track_collection_->track_count (), 3);
}

TEST_F (
  ImportOperationsTest,
  ImportFilesStacksNothingWhenAMidiClipIsPastTheTickBound)
{
  const auto [two_tracks_path, _] = write_lane_stacking_midi_files ();
  auto *     midi_track = add_midi_track ();
  const auto lanes_before = midi_track->lanes ()->size ();

  const auto report = invoke_files (
    { utils::Utf8String::from_path (two_tracks_path) },
    dsp::TimelineTick{ units::ticks (kMaxTicks - 10.0) },
    static_cast<Track *> (midi_track));
  ASSERT_TRUE (report.applied ()) << report.message;

  EXPECT_TRUE (result_strings (report, "clips").empty ());
  const auto warnings = warnings_of (report);
  ASSERT_EQ (warnings.size (), 1u);
  EXPECT_EQ (
    warnings.front ().at ("message").get<std::string> ().find (
      "Failed to import MIDI track 1 ("),
    0u);
  EXPECT_EQ (midi_track->lanes ()->size (), lanes_before);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (
  ImportOperationsTest,
  ImportFilesRecordsAWarningForAnAudioClipPastTheTickBound)
{
  auto *     audio_track = add_audio_track ();
  const auto lanes_before = audio_track->lanes ()->size ();

  const auto report = invoke_files (
    { utils::Utf8String::from_path (audio_file_path_) },
    dsp::TimelineTick{ units::ticks (kMaxTicks - 1.0) },
    static_cast<Track *> (audio_track));
  ASSERT_TRUE (report.applied ()) << report.message;

  EXPECT_TRUE (result_strings (report, "clips").empty ());
  const auto warnings = warnings_of (report);
  ASSERT_EQ (warnings.size (), 1u);
  const auto message = warnings.front ().at ("message").get<std::string> ();
  EXPECT_EQ (message.find ("Failed to import audio file ("), 0u);
  EXPECT_NE (
    message.find ("the end of the clip must be at most"), std::string::npos);
  EXPECT_TRUE (
    clips_in_lane<AudioClip> (*audio_track->lanes ()->at (0)).empty ());
  EXPECT_EQ (audio_track->lanes ()->size (), lanes_before);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (ImportOperationsTest, ImportFilesAudioWithoutAMasterTrackRecordsAWarning)
{
  singleton_tracks_->setMasterTrack (nullptr);

  const auto report =
    invoke_files ({ utils::Utf8String::from_path (audio_file_path_) });
  ASSERT_TRUE (report.applied ()) << report.message;

  EXPECT_TRUE (result_strings (report, "tracks").empty ());
  EXPECT_TRUE (result_strings (report, "clips").empty ());
  const auto warnings = warnings_of (report);
  ASSERT_EQ (warnings.size (), 1u);
  EXPECT_EQ (
    warnings.front ().at ("message").get<std::string> (),
    "Failed to add an audio track (this session has no master track to route "
    "to)");
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_EQ (track_collection_->track_count (), 3);
}

// Test importing file to clip slot
TEST_F (ImportOperationsTest, ClipSlotImportFileImportsAudioIntoTheSlot)
{
  // The slot of the track in a scene of the clip launcher
  auto *     audio_track = add_audio_track ();
  auto *     slot = add_clip_slot (*audio_track);
  const auto report =
    invoke_clip_slot (slot, utils::Utf8String::from_path (audio_file_path_));
  ASSERT_TRUE (report.applied ()) << report.message;

  auto * clip = slot->clip ();
  ASSERT_NE (clip, nullptr);
  ASSERT_NE (qobject_cast<AudioClip *> (clip), nullptr);
  EXPECT_EQ (id_of (*clip), report.result.at ("clip").get<std::string> ());
  // Should have pushed commands to undo stack
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QStringLiteral ("Import File"));

  undo_stack_->undo ();
  EXPECT_EQ (slot->clip (), nullptr);
  undo_stack_->redo ();
  ASSERT_NE (slot->clip (), nullptr);
  EXPECT_EQ (id_of (*slot->clip ()), id_of (*clip));
}

// Test importing MIDI file to clip slot
TEST_F (ImportOperationsTest, ClipSlotImportFileImportsMidiIntoTheSlot)
{
  auto *     midi_track = add_midi_track ();
  auto *     slot = add_clip_slot (*midi_track);
  const auto report =
    invoke_clip_slot (slot, utils::Utf8String::from_path (midi_file_path_));
  ASSERT_TRUE (report.applied ()) << report.message;

  // Clip slot should now have a clip with the mock file's note
  auto * clip = qobject_cast<MidiClip *> (slot->clip ());
  ASSERT_NE (clip, nullptr);
  EXPECT_EQ (id_of (*clip), report.result.at ("clip").get<std::string> ());
  const auto notes = clip->structure::arrangement::ArrangerObjectOwner<
    structure::arrangement::MidiNote>::get_sorted_children_view ();
  ASSERT_EQ (notes.size (), 1u);
  EXPECT_EQ ((*notes.begin ())->pitch (), 60);
  EXPECT_EQ ((*notes.begin ())->velocity (), 64);
}

TEST_F (ImportOperationsTest, ClipSlotImportFileCombinesMidiNoteTracksIntoOneClip)
{
  const dsp::MidiFile::NoteTrack first{
    .name = utils::Utf8String::from_utf8_encoded_string ("first"),
    .notes = { { .pitch = 60,
                 .velocity = 100,
                 .midi_channel = 0,
                 .start_ticks = units::ticks (0.0),
                 .end_ticks = units::ticks (960.0) } },
  };
  const dsp::MidiFile::NoteTrack second{
    .name = utils::Utf8String::from_utf8_encoded_string ("second"),
    .notes = { { .pitch = 64,
                 .velocity = 90,
                 .midi_channel = 0,
                 .start_ticks = units::ticks (480.0),
                 .end_ticks = units::ticks (1920.0) } },
  };
  const std::array<const dsp::MidiFile::NoteTrack, 2> note_tracks{
    first, second
  };
  const auto file_path = temp_dir_path_ / "two_named_tracks.mid";
  dsp::MidiFile::write_to_file (
    file_path, dsp::MidiFile::Format::MIDI1, units::bpm (120.0),
    dsp::TimeSignature{ 4, 4 }, note_tracks);

  auto *     midi_track = add_midi_track ();
  auto *     slot = add_clip_slot (*midi_track);
  const auto report =
    invoke_clip_slot (slot, utils::Utf8String::from_path (file_path));
  ASSERT_TRUE (report.applied ()) << report.message;

  // A MIDI file with several note tracks becomes one clip holding all notes
  auto * clip = qobject_cast<MidiClip *> (slot->clip ());
  ASSERT_NE (clip, nullptr);
  // The clip takes the name of the first named note track
  EXPECT_EQ (clip->name ()->name (), QStringLiteral ("first"));
  const auto notes = clip->structure::arrangement::ArrangerObjectOwner<
    structure::arrangement::MidiNote>::get_sorted_children_view ();
  ASSERT_EQ (notes.size (), 2u);
  std::vector<int> pitches;
  for (const auto * note : notes)
    {
      pitches.push_back (note->pitch ());
    }
  EXPECT_EQ (pitches, (std::vector<int>{ 60, 64 }));
}

// Importing an audio file into a MIDI track's clip slot is refused
TEST_F (ImportOperationsTest, ClipSlotImportFileRefusesAudioIntoAMidiTrack)
{
  auto *     midi_track = add_midi_track ();
  auto *     slot = add_clip_slot (*midi_track);
  const auto report =
    invoke_clip_slot (slot, utils::Utf8String::from_path (audio_file_path_));

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_EQ (report.message, "the track takes no audio clips");
  EXPECT_EQ (slot->clip (), nullptr);
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Importing a MIDI file into an audio track's clip slot is refused
TEST_F (ImportOperationsTest, ClipSlotImportFileRefusesMidiIntoAnAudioTrack)
{
  auto *     audio_track = add_audio_track ();
  auto *     slot = add_clip_slot (*audio_track);
  const auto report =
    invoke_clip_slot (slot, utils::Utf8String::from_path (midi_file_path_));

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_EQ (report.message, "the track takes no MIDI clips");
  EXPECT_EQ (slot->clip (), nullptr);
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Test importing unsupported file to clip slot
TEST_F (ImportOperationsTest, ClipSlotImportFileRefusesUnsupportedFile)
{
  auto *     audio_track = add_audio_track ();
  auto *     slot = add_clip_slot (*audio_track);
  const auto report = invoke_clip_slot (
    slot, utils::Utf8String::from_path (unsupported_file_path_));

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_EQ (report.message, "Unsupported file type");
  // Should not have pushed any commands for unsupported file
  EXPECT_EQ (undo_stack_->count (), 0);
  // Clip slot should still be empty
  EXPECT_EQ (slot->clip (), nullptr);
}

TEST_F (ImportOperationsTest, ClipSlotImportFileRefusesMissingFile)
{
  auto *     audio_track = add_audio_track ();
  auto *     slot = add_clip_slot (*audio_track);
  const auto report =
    invoke_clip_slot (slot, path_in (temp_dir_path_, "missing.wav"));

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_EQ (slot->clip (), nullptr);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (ImportOperationsTest, ClipSlotImportFileRefusesEmptyMidiFile)
{
  auto *     midi_track = add_midi_track ();
  auto *     slot = add_clip_slot (*midi_track);
  const auto report = invoke_clip_slot (
    slot,
    utils::Utf8String::from_path (
      std::filesystem::path (TEST_MIDI_FILES_DIR) / "empty_midi_file_type1.mid"));

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_EQ (report.message, "MIDI file contains no notes");
  EXPECT_EQ (slot->clip (), nullptr);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (ImportOperationsTest, ClipSlotImportFileRefusesUnreadableMidiFile)
{
  auto *                     midi_track = add_midi_track ();
  auto *                     slot = add_clip_slot (*midi_track);
  const auto                 broken_path = temp_dir_path_ / "broken.mid";
  const std::vector<uint8_t> broken = {
    'M', 'T', 'h', 'd', 0x7f, 0x00, 0x00, 0x00
  };
  utils::io::set_file_contents (
    broken_path, reinterpret_cast<const char *> (broken.data ()),
    broken.size ());

  const auto report =
    invoke_clip_slot (slot, utils::Utf8String::from_path (broken_path));
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_EQ (report.message.find ("Failed to read MIDI file ("), 0u);
  EXPECT_EQ (slot->clip (), nullptr);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (ImportOperationsTest, ClipSlotImportFileReplacesTheClipAndUndoRestoresIt)
{
  auto *     audio_track = add_audio_track ();
  auto *     slot = add_clip_slot (*audio_track);
  const auto first_report =
    invoke_clip_slot (slot, utils::Utf8String::from_path (audio_file_path_));
  ASSERT_TRUE (first_report.applied ()) << first_report.message;
  const auto first_clip_id = first_report.result.at ("clip").get<std::string> ();

  const auto second_report =
    invoke_clip_slot (slot, utils::Utf8String::from_path (audio_file_path_));
  ASSERT_TRUE (second_report.applied ()) << second_report.message;
  const auto second_clip_id =
    second_report.result.at ("clip").get<std::string> ();
  EXPECT_NE (first_clip_id, second_clip_id);
  EXPECT_EQ (id_of (*slot->clip ()), second_clip_id);

  undo_stack_->undo ();
  ASSERT_NE (slot->clip (), nullptr);
  EXPECT_EQ (id_of (*slot->clip ()), first_clip_id);
  undo_stack_->undo ();
  EXPECT_EQ (slot->clip (), nullptr);
}

TEST_F (ImportOperationsTest, ClipSlotImportFileParsesJsonArguments)
{
  auto *     audio_track = add_audio_track ();
  auto *     slot = add_clip_slot (*audio_track);
  const auto report = dispatch (
    OperationId{
      "clip", "import_file"
  },
    nlohmann::json{
      { "clip_slot", id_of (*slot) },
      { "path", utils::Utf8String::from_path (audio_file_path_).str () },
    });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_NE (slot->clip (), nullptr);
  EXPECT_EQ (
    id_of (*slot->clip ()), report.result.at ("clip").get<std::string> ());
}

} // namespace zrythm::operations
