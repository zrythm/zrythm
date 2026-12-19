// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

#include "utils/io_utils.h"

namespace zrythm::test_helpers
{

/**
 * Writes a minimal WAV file with 2048 samples of silence at @p path.
 */
inline void
write_mock_wav_file (const std::filesystem::path &path)
{
  // Minimal WAV file header (44 bytes) + some silence
  std::vector<uint8_t> wav_data = {
    // RIFF header
    'R',
    'I',
    'F',
    'F', // ChunkID
    0x24,
    0x08,
    0x00,
    0x00, // ChunkSize (36 + data_size)
    'W',
    'A',
    'V',
    'E', // Format

    // fmt subchunk
    'f',
    'm',
    't',
    ' ', // Subchunk1ID
    0x10,
    0x00,
    0x00,
    0x00, // Subchunk1Size (16)
    0x01,
    0x00, // AudioFormat (1 = PCM)
    0x01,
    0x00, // NumChannels (1)
    0x44,
    0xAC,
    0x00,
    0x00, // SampleRate (44100)
    0x44,
    0xAC,
    0x00,
    0x00, // ByteRate (44100)
    0x01,
    0x00, // BlockAlign (1)
    0x08,
    0x00, // BitsPerSample (8)

    // data subchunk
    'd',
    'a',
    't',
    'a', // Subchunk2ID
    0x00,
    0x08,
    0x00,
    0x00, // Subchunk2Size (2048 samples)
  };

  // Add 2048 samples of silence
  wav_data.insert (wav_data.end (), 2048, 0x80);

  utils::io::set_file_contents (
    path, reinterpret_cast<const char *> (wav_data.data ()), wav_data.size ());
}

/**
 * Writes a minimal MIDI file with one C4 note from tick 0 to tick 96 at
 * 96 PPQN (960 Zrythm ticks) at @p path.
 */
inline void
write_mock_midi_file (const std::filesystem::path &path)
{
  // Minimal MIDI file header and one note
  std::vector<uint8_t> midi_data = {
    // MThd header
    'M', 'T', 'h', 'd',     // Header chunk
    0x00, 0x00, 0x00, 0x06, // Header length (6)
    0x00, 0x00,             // Format type (0)
    0x00, 0x01,             // Number of tracks (1)
    0x00, 0x60,             // Division (96 ticks per quarter note)

    // MTrk header
    'M', 'T', 'r', 'k',     // Track chunk
    0x00, 0x00, 0x00, 0x0C, // Track length (12 bytes)

    // Track events
    0x00,             // Delta time (0)
    0x90, 0x3C, 0x40, // Note on (C4, velocity 64)
    0x60,             // Delta time (96 ticks = 0x60)
    0x80, 0x3C, 0x40, // Note off (C4, velocity 64)
    0x00,             // Delta time (0)
    0xFF, 0x2F, 0x00  // End of track
  };

  utils::io::set_file_contents (
    path, reinterpret_cast<const char *> (midi_data.data ()), midi_data.size ());
}

}
