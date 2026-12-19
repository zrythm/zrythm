// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
#include <filesystem>
#include <vector>

#include "dsp/midi_file.h"
#include "dsp/tempo_map.h"
#include "utils/utf8_string.h"

namespace zrythm::services
{

/** The kind of a file that can be imported into the project. */
enum class FileKind
{
  Audio,
  Midi,
  Unsupported,
};

/**
 * Returns whether @p path is an audio file that an audio format reader can
 * open.
 */
[[nodiscard]] bool
is_audio_file (const std::filesystem::path &path);

/**
 * Returns whether @p path starts with the Standard MIDI File header.
 *
 * This is a cheap check that does not parse the file.
 */
[[nodiscard]] bool
is_midi_file (const std::filesystem::path &path);

/**
 * Returns the kind of @p path. MIDI is checked before audio, so a file
 * that passes both checks is MIDI.
 */
[[nodiscard]] FileKind
get_file_kind (const std::filesystem::path &path);

/**
 * Reads the note content of the MIDI file at @p path.
 *
 * @return The note tracks, possibly empty when the file contains no
 * notes, or the reason when the file cannot be read.
 */
[[nodiscard]] std::
  expected<std::vector<dsp::MidiFile::NoteTrack>, utils::Utf8String>
  read_midi_note_tracks (const std::filesystem::path &path);

/**
 * Returns the duration of @p path in timeline ticks: an audio file's
 * length in seconds is mapped to timeline ticks through @p tempo_map from
 * tick 0, and a MIDI file is the furthest note end.
 *
 * @return The duration in ticks, or a negative value when the file is
 * unsupported or its duration cannot be determined.
 */
[[nodiscard]] double
get_duration_ticks (
  const std::filesystem::path &path,
  const dsp::TempoMap         &tempo_map);

}
