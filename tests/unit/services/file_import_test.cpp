// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

#include "dsp/midi_file.h"
#include "dsp/tempo_map.h"
#include "services/file_import.h"
#include "utils/io_utils.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QTemporaryDir>

#include "helpers/file_import_test_helpers.h"

#include <gtest/gtest.h>

namespace zrythm::services
{

class FileImportTest : public ::testing::Test
{
protected:
  void SetUp () override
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

  std::unique_ptr<QTemporaryDir> temp_dir_;
  std::filesystem::path          temp_dir_path_;
  std::filesystem::path          audio_file_path_;
  std::filesystem::path          midi_file_path_;
  std::filesystem::path          unsupported_file_path_;
};

// Test audio file detection
TEST_F (FileImportTest, DetectsAudioFile)
{
  // Test valid audio file
  EXPECT_TRUE (is_audio_file (audio_file_path_));
  // Test MIDI file (should not be detected as audio)
  EXPECT_FALSE (is_audio_file (midi_file_path_));
  // Test unsupported file
  EXPECT_FALSE (is_audio_file (unsupported_file_path_));
  // Test non-existent file
  EXPECT_FALSE (is_audio_file (temp_dir_path_ / "missing.wav"));
}

// Test MIDI file detection
TEST_F (FileImportTest, DetectsMidiFile)
{
  // Test valid MIDI file
  EXPECT_TRUE (is_midi_file (midi_file_path_));
  // Test audio file (should not be detected as MIDI)
  EXPECT_FALSE (is_midi_file (audio_file_path_));
  // Test unsupported file
  EXPECT_FALSE (is_midi_file (unsupported_file_path_));
  // Test non-existent file
  EXPECT_FALSE (is_midi_file (temp_dir_path_ / "missing.mid"));
}

// File kinds are detected from the file content
TEST_F (FileImportTest, GetFileKindClassifiesFiles)
{
  EXPECT_EQ (get_file_kind (midi_file_path_), FileKind::Midi);
  EXPECT_EQ (get_file_kind (audio_file_path_), FileKind::Audio);
  EXPECT_EQ (get_file_kind (unsupported_file_path_), FileKind::Unsupported);
  EXPECT_EQ (
    get_file_kind (temp_dir_path_ / "missing.mid"), FileKind::Unsupported);
}

TEST_F (FileImportTest, ReadsMidiNoteTracks)
{
  const auto note_tracks = read_midi_note_tracks (midi_file_path_);
  ASSERT_TRUE (note_tracks.has_value ()) << note_tracks.error ().view ();
  ASSERT_EQ (note_tracks->size (), 1u);
  const auto &note_track = (*note_tracks)[0];
  EXPECT_TRUE (note_track.name.empty ());
  ASSERT_EQ (note_track.notes.size (), 1u);
  // The mock MIDI file holds one note from tick 0 to file tick 96 at 96
  // PPQN, which is 960 Zrythm ticks
  const auto &note = note_track.notes.front ();
  EXPECT_EQ (note.pitch, 60);
  EXPECT_EQ (note.velocity, 64);
  EXPECT_EQ (note.midi_channel, 0);
  EXPECT_DOUBLE_EQ (note.start_ticks.in (units::ticks), 0.0);
  EXPECT_DOUBLE_EQ (note.end_ticks.in (units::ticks), 960.0);
}

TEST_F (FileImportTest, ReadsMultiTrackMidiFile)
{
  const auto note_tracks = read_midi_note_tracks (
    std::filesystem::path (TEST_MIDI_FILES_DIR)
    / "format_1_two_tracks_with_data.mid");
  ASSERT_TRUE (note_tracks.has_value ()) << note_tracks.error ().view ();
  EXPECT_EQ (note_tracks->size (), 2u);
  for (const auto &note_track : *note_tracks)
    {
      EXPECT_FALSE (note_track.notes.empty ());
    }
}

TEST_F (FileImportTest, ReadsEmptyMidiFileAsNoNoteTracks)
{
  const auto note_tracks = read_midi_note_tracks (
    std::filesystem::path (TEST_MIDI_FILES_DIR) / "empty_midi_file_type1.mid");
  ASSERT_TRUE (note_tracks.has_value ()) << note_tracks.error ().view ();
  EXPECT_TRUE (note_tracks->empty ());
}

TEST_F (FileImportTest, ReadMidiNoteTracksReportsAnUnreadableFile)
{
  const auto           broken_path = temp_dir_path_ / "broken.mid";
  std::vector<uint8_t> broken = { 'M', 'T', 'h', 'd', 0x7f, 0x00, 0x00, 0x00 };
  utils::io::set_file_contents (
    broken_path, reinterpret_cast<const char *> (broken.data ()),
    broken.size ());

  EXPECT_TRUE (is_midi_file (broken_path));
  const auto note_tracks = read_midi_note_tracks (broken_path);
  ASSERT_FALSE (note_tracks.has_value ());
  EXPECT_FALSE (note_tracks.error ().empty ());
}

// The probed duration of a MIDI file is the furthest note end, in ticks
TEST_F (FileImportTest, DurationTicksOfMidiFileIsTheFurthestNoteEnd)
{
  const dsp::TempoMap tempo_map (units::sample_rate (44100.0));
  EXPECT_DOUBLE_EQ (get_duration_ticks (midi_file_path_, tempo_map), 960.0);
}

TEST_F (FileImportTest, DurationTicksOfMidiFileTakesTheFurthestNoteEnd)
{
  const dsp::MidiFile::NoteTrack longest{
    .name = utils::Utf8String::from_utf8_encoded_string ("longest"),
    .notes = { { .pitch = 60,
                 .velocity = 100,
                 .midi_channel = 0,
                 .start_ticks = units::ticks (0.0),
                 .end_ticks = units::ticks (1920.0) } },
  };
  const dsp::MidiFile::NoteTrack shorter{
    .name = utils::Utf8String::from_utf8_encoded_string ("shorter"),
    .notes = { { .pitch = 64,
                 .velocity = 100,
                 .midi_channel = 0,
                 .start_ticks = units::ticks (0.0),
                 .end_ticks = units::ticks (960.0) } },
  };
  const std::array<const dsp::MidiFile::NoteTrack, 2> tracks{ longest, shorter };
  const auto file_path = temp_dir_path_ / "two_note_ends.mid";
  dsp::MidiFile::write_to_file (
    file_path, dsp::MidiFile::Format::MIDI1, units::bpm (120.0),
    dsp::TimeSignature{ 4, 4 }, tracks);

  // The furthest end is in the first note track
  const dsp::TempoMap tempo_map (units::sample_rate (44100.0));
  EXPECT_DOUBLE_EQ (get_duration_ticks (file_path, tempo_map), 1920.0);
}

// The probed duration of an audio file is its length converted to ticks
// at the tempo map's base tempo
TEST_F (FileImportTest, DurationTicksOfAudioFileConvertsAtTheTempoMapTempo)
{
  // The mock WAV file holds 2048 samples at 44100 Hz; at 120 BPM and 960
  // PPQN one second is 1920 ticks
  const dsp::TempoMap tempo_map (units::sample_rate (44100.0));
  const auto          expected_ticks = 2048.0 / 44100.0 * 1920.0;
  EXPECT_NEAR (
    get_duration_ticks (audio_file_path_, tempo_map), expected_ticks, 1e-9);
}

// The probed duration of an audio file maps seconds to timeline ticks from
// tick 0 through the tempo events
TEST_F (FileImportTest, DurationTicksOfAudioFileFollowsTempoEvents)
{
  dsp::TempoMap tempo_map (units::sample_rate (44100.0));
  // At 120 BPM one second is 1920 ticks; from tick 24 on, 240 BPM doubles
  // the tick rate
  tempo_map.set_base_bpm (units::bpm (120.0));
  tempo_map.add_tempo_event (
    units::ticks (24), units::bpm (240.0), dsp::TempoMap::CurveType::Constant);

  const auto seconds = 2048.0 / 44100.0;
  const auto expected_ticks = 24.0 + (seconds - 24.0 / 1920.0) * 3840.0;
  EXPECT_NEAR (
    get_duration_ticks (audio_file_path_, tempo_map), expected_ticks, 1e-9);
}

// Durations that cannot be determined are reported as negative values
TEST_F (FileImportTest, DurationTicksOfUnusableFilesIsNegative)
{
  const dsp::TempoMap tempo_map (units::sample_rate (44100.0));
  EXPECT_DOUBLE_EQ (
    get_duration_ticks (unsupported_file_path_, tempo_map), -1.0);
  EXPECT_DOUBLE_EQ (
    get_duration_ticks (temp_dir_path_ / "missing.mid", tempo_map), -1.0);
}

} // namespace zrythm::services
