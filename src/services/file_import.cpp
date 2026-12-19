// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <exception>
#include <memory>
#include <ranges>
#include <utility>

#include "dsp/midi_file.h"
#include "dsp/tempo_map.h"
#include "services/file_import.h"
#include "utils/exceptions.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace zrythm::services
{

namespace
{

juce::AudioFormatManager &
audio_format_manager ()
{
  static const auto manager = [] {
    auto format_manager = std::make_unique<juce::AudioFormatManager> ();
    format_manager->registerBasicFormats ();
    return format_manager;
  }();
  return *manager;
}

} // namespace

bool
is_audio_file (const std::filesystem::path &path)
{
  auto file = utils::Utf8String::from_path (path).to_juce_file ();
  if (!file.existsAsFile ())
    {
      return false;
    }
  const auto reader = std::unique_ptr<juce::AudioFormatReader> (
    audio_format_manager ().createReaderFor (file));
  return reader != nullptr;
}

bool
is_midi_file (const std::filesystem::path &path)
{
  return dsp::MidiFile::is_midi_file (path);
}

FileKind
get_file_kind (const std::filesystem::path &path)
{
  if (is_midi_file (path))
    {
      return FileKind::Midi;
    }
  if (is_audio_file (path))
    {
      return FileKind::Audio;
    }
  return FileKind::Unsupported;
}

std::expected<std::vector<dsp::MidiFile::NoteTrack>, utils::Utf8String>
read_midi_note_tracks (const std::filesystem::path &path)
{
  try
    {
      dsp::MidiFile                         midi_file (path);
      std::vector<dsp::MidiFile::NoteTrack> note_tracks;
      for (const auto i : std::views::iota (0, midi_file.num_note_tracks ()))
        {
          note_tracks.push_back (midi_file.read_note_track (i));
        }
      return note_tracks;
    }
  catch (const utils::ZrythmException &e)
    {
      return std::unexpected (e.what_string ());
    }
  catch (const std::exception &e)
    {
      return std::unexpected (
        utils::Utf8String::from_utf8_encoded_string (e.what ()));
    }
}

double
get_duration_ticks (
  const std::filesystem::path &path,
  const dsp::TempoMap         &tempo_map)
{
  switch (get_file_kind (path))
    {
    case FileKind::Midi:
      {
        const auto note_tracks = read_midi_note_tracks (path);
        if (!note_tracks.has_value ())
          {
            return -1.0;
          }
        const auto note_ends =
          *note_tracks | std::views::transform (&dsp::MidiFile::NoteTrack::notes)
          | std::views::join
          | std::views::transform ([] (const dsp::MidiFile::Note &note) {
              return note.end_ticks.in (units::ticks);
            });
        const auto furthest_end = std::ranges::max_element (note_ends);
        return furthest_end == note_ends.end () ? 0.0 : *furthest_end;
      }
    case FileKind::Audio:
      {
        const auto file = utils::Utf8String::from_path (path).to_juce_file ();
        const auto reader = std::unique_ptr<juce::AudioFormatReader> (
          audio_format_manager ().createReaderFor (file));
        if (
          reader == nullptr || reader->sampleRate <= 0.0
          || reader->lengthInSamples <= 0)
          {
            return -1.0;
          }
        const auto seconds =
          static_cast<double> (reader->lengthInSamples) / reader->sampleRate;
        return tempo_map.seconds_to_tick (units::seconds (seconds)).asDouble ();
      }
    case FileKind::Unsupported:
      return -1.0;
    }
  std::unreachable ();
}

}
