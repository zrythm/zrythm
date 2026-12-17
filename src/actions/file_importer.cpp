// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <optional>

#include "utils/format_qt.h"

#include "actions/file_importer.h"
#include "dsp/tick_types.h"
#include "utils/exceptions.h"
#include "utils/logger.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include "operations/arranger_object_operations.h"
#include "operations/track_operations.h"

using zrythm::utils::ZrythmException;

namespace zrythm::actions
{
namespace
{
QString
path_to_qstring (const std::filesystem::path &path)
{
  return utils::Utf8String::from_path (path).to_qstring ();
}

/** The notes of @p note_tracks, in the order of the tracks. */
std::vector<dsp::MidiFile::Note>
all_notes (const std::vector<dsp::MidiFile::NoteTrack> &note_tracks)
{
  return note_tracks | std::views::transform (&dsp::MidiFile::NoteTrack::notes)
         | std::views::join | std::ranges::to<std::vector> ();
}

/** The name of the first of @p note_tracks that has one, or empty. */
utils::Utf8String
clip_name (const std::vector<dsp::MidiFile::NoteTrack> &note_tracks)
{
  const auto named = std::ranges::find_if (
    note_tracks, [] (const dsp::MidiFile::NoteTrack &note_track) {
      return !note_track.name.empty ();
    });
  return named == note_tracks.end () ? utils::Utf8String () : named->name;
}

/** The reason of a report that did not apply. */
QString
failure_reason (const operations::OperationReport &report)
{
  return utils::Utf8String::from_utf8_encoded_string (report.message)
    .to_qstring ();
}
}

FileImporter::FileImporter (
  undo::UndoStack                    &undo_stack,
  operations::OperationDispatcher    &operation_dispatcher,
  ::zrythm::actions::TrackCreator    &track_creator,
  structure::tracks::TrackCollection &track_collection,
  const dsp::TempoMap                &tempo_map,
  QObject *                           parent)
    : QObject (parent), track_creator_ (track_creator),
      operation_dispatcher_ (operation_dispatcher),
      track_collection_ (track_collection), undo_stack_ (undo_stack),
      tempo_map_ (tempo_map)
{
  // Initialize the audio format manager with basic formats
  audio_format_manager_.registerBasicFormats ();
}

void
FileImporter::importFiles (
  const QStringList         &filePaths,
  double                     startTicks,
  structure::tracks::Track * track)
{
  importFilesToLane (filePaths, startTicks, track, nullptr);
}

void
FileImporter::importFilesToLane (
  const QStringList             &filePaths,
  double                         startTicks,
  structure::tracks::Track *     track,
  structure::tracks::TrackLane * lane)
{
  z_debug ("Importing {} files: {}", filePaths.size (), filePaths);

  if (filePaths.empty ())
    {
      return;
    }

  std::optional<size_t> first_lane_index;
  if (track != nullptr && lane != nullptr)
    {
      first_lane_index = track->lanes ()->indexOfLane (lane);
      if (!first_lane_index.has_value ())
        {
          Q_EMIT importFailed (
            filePaths.front (),
            tr ("The track lane could not be found for importing"));
          return;
        }
    }

  undo::UndoStack::ScopedMacro macro (
    undo_stack_, QString::fromUtf8 ("Import Files"));
  size_t lane_offset = 0;
  for (const auto &filepath : filePaths)
    {
      const auto file_path =
        utils::Utf8String::from_qstring (filepath).to_path ();
      try
        {
          const auto target_lane_index =
            first_lane_index.has_value ()
              ? std::optional<size_t> (*first_lane_index + lane_offset)
              : std::nullopt;
          size_t clips_created = 0;
          if (isMidiFile (filepath))
            {
              clips_created = import_midi_file (
                file_path, startTicks, track, target_lane_index);
            }
          else if (isAudioFile (filepath))
            {
              clips_created = import_audio_file (
                file_path, startTicks, track, target_lane_index);
            }
          else
            {
              Q_EMIT importFailed (filepath, tr ("Unsupported file type"));
            }

          // Files imported into the same track place their clips in their
          // own lanes, all starting at the drop position; each file into
          // its own new track starts at the first lane
          if (track != nullptr)
            {
              lane_offset += clips_created;
            }
        }
      catch (const ZrythmException &e)
        {
          Q_EMIT importFailed (
            filepath,
            tr ("Failed to import file (%1)")
              .arg (e.what_string ().to_qstring ()));
        }
      catch (const std::exception &e)
        {
          Q_EMIT importFailed (
            filepath,
            tr ("Failed to import file (%1)")
              .arg (
                utils::Utf8String::from_utf8_encoded_string (e.what ())
                  .to_qstring ()));
        }
    }
}

void
FileImporter::importFileToClipSlot (
  const QString                &filePath,
  structure::tracks::Track *    track,
  structure::scenes::Scene *    scene,
  structure::scenes::ClipSlot * clipSlot)
{
  if (track == nullptr || scene == nullptr || clipSlot == nullptr)
    {
      Q_EMIT importFailed (filePath, tr ("No clip slot found for the track"));
      return;
    }

  const auto file_path = utils::Utf8String::from_qstring (filePath).to_path ();
  try
    {
      if (isMidiFile (filePath))
        {
          const auto track_type = track->type ();
          if (
            track_type != structure::tracks::Track::Type::Midi
            && track_type != structure::tracks::Track::Type::Instrument)
            {
              Q_EMIT importFailed (
                filePath,
                tr (
                  "MIDI files can only be imported into MIDI or instrument tracks"));
              return;
            }

          const auto note_tracks = parse_midi_note_tracks (file_path);
          if (!note_tracks.has_value ())
            {
              Q_EMIT importFailed (
                filePath,
                tr ("Failed to read MIDI file (%1)")
                  .arg (note_tracks.error ().to_qstring ()));
              return;
            }
          if (note_tracks->empty ())
            {
              Q_EMIT importFailed (filePath, tr ("MIDI file contains no notes"));
              return;
            }

          const auto report = operation_dispatcher_.invoke (
            operations::clip_add_midi_operation (), clipSlot, std::nullopt,
            std::nullopt, all_notes (*note_tracks), clip_name (*note_tracks));
          if (!report.applied ())
            {
              Q_EMIT importFailed (
                filePath,
                tr ("Failed to import MIDI file (%1)")
                  .arg (failure_reason (report)));
            }
        }
      else if (isAudioFile (filePath))
        {
          if (track->type () != structure::tracks::Track::Type::Audio)
            {
              Q_EMIT importFailed (
                filePath,
                tr ("Audio files can only be imported into audio tracks"));
              return;
            }
          const auto report = operation_dispatcher_.invoke (
            operations::clip_add_audio_operation (), clipSlot, std::nullopt,
            utils::Utf8String::from_qstring (filePath));
          if (!report.applied ())
            {
              Q_EMIT importFailed (
                filePath,
                tr ("Failed to import audio file (%1)")
                  .arg (failure_reason (report)));
            }
        }
      else
        {
          Q_EMIT importFailed (filePath, tr ("Unsupported file type"));
        }
    }
  catch (const ZrythmException &e)
    {
      Q_EMIT importFailed (
        filePath,
        tr ("Failed to import file (%1)").arg (e.what_string ().to_qstring ()));
    }
  catch (const std::exception &e)
    {
      Q_EMIT importFailed (
        filePath,
        tr ("Failed to import file (%1)")
          .arg (
            utils::Utf8String::from_utf8_encoded_string (e.what ())
              .to_qstring ()));
    }
}

size_t
FileImporter::import_audio_file (
  const std::filesystem::path &filePath,
  double                       startTicks,
  structure::tracks::Track *   track,
  std::optional<size_t>        lane_index)
{
  auto * audio_track = qobject_cast<structure::tracks::AudioTrack *> (track);
  if (track != nullptr && audio_track == nullptr)
    {
      Q_EMIT importFailed (
        path_to_qstring (filePath),
        tr ("Audio files can only be imported into audio tracks"));
      return 0;
    }

  if (audio_track == nullptr)
    {
      auto * added_track = track_creator_.addEmptyTrackFromType (
        structure::tracks::Track::Type::Audio);
      if (added_track == nullptr)
        {
          Q_EMIT importFailed (
            path_to_qstring (filePath), tr ("Failed to add an audio track"));
          return 0;
        }
      audio_track = qobject_cast<structure::tracks::AudioTrack *> (added_track);
      rename_track_to_file_basename (*audio_track, filePath);
    }

  const auto target_lane_index = lane_index.value_or (0);
  audio_track->lanes ()->create_missing_lanes (target_lane_index);
  auto *     target_lane = audio_track->lanes ()->at (target_lane_index);
  const auto report = operation_dispatcher_.invoke (
    operations::clip_add_audio_operation (), target_lane,
    dsp::TimelineTick{ units::ticks (startTicks) },
    utils::Utf8String::from_path (filePath));
  if (!report.applied ())
    {
      Q_EMIT importFailed (
        path_to_qstring (filePath),
        tr ("Failed to import audio file (%1)").arg (failure_reason (report)));
      return 0;
    }

  // show the lanes so clips beyond the first lane are visible
  if (target_lane_index > 0)
    {
      audio_track->lanes ()->setLanesVisible (true);
    }
  return 1;
}

size_t
FileImporter::import_midi_file (
  const std::filesystem::path &filePath,
  double                       startTicks,
  structure::tracks::Track *   track,
  std::optional<size_t>        lane_index)
{
  const auto track_type =
    track != nullptr ? track->type () : structure::tracks::Track::Type::Midi;
  const bool track_accepts_midi =
    track_type == structure::tracks::Track::Type::Midi
    || track_type == structure::tracks::Track::Type::Instrument;
  if (track != nullptr && !track_accepts_midi)
    {
      Q_EMIT importFailed (
        path_to_qstring (filePath),
        tr ("MIDI files can only be imported into MIDI or instrument tracks"));
      return 0;
    }

  const auto note_tracks = parse_midi_note_tracks (filePath);
  if (!note_tracks.has_value ())
    {
      Q_EMIT importFailed (
        path_to_qstring (filePath),
        tr ("Failed to read MIDI file (%1)")
          .arg (note_tracks.error ().to_qstring ()));
      return 0;
    }
  if (note_tracks->empty ())
    {
      Q_EMIT importFailed (
        path_to_qstring (filePath), tr ("MIDI file contains no notes"));
      return 0;
    }

  auto * midi_track = track;
  if (midi_track == nullptr)
    {
      midi_track = track_creator_.addEmptyTrackFromType (
        structure::tracks::Track::Type::Midi);
      if (midi_track == nullptr)
        {
          Q_EMIT importFailed (
            path_to_qstring (filePath), tr ("Failed to add a MIDI track"));
          return 0;
        }
      rename_track_to_file_basename (*midi_track, filePath);
    }

  auto *       lanes = midi_track->lanes ();
  const size_t first_lane_index = lane_index.value_or (0);
  for (const auto i : std::views::iota (0uz, note_tracks->size ()))
    {
      lanes->create_missing_lanes (first_lane_index + i);
      const auto &note_track = (*note_tracks)[i];
      const auto  notes = std::vector<dsp::MidiFile::Note> (note_track.notes);
      const auto  name = note_track.name;
      const auto  report = operation_dispatcher_.invoke (
        operations::clip_add_midi_operation (), lanes->at (first_lane_index + i),
        dsp::TimelineTick{ units::ticks (startTicks) }, std::nullopt, notes,
        name);
      if (!report.applied ())
        {
          Q_EMIT importFailed (
            path_to_qstring (filePath),
            tr ("Failed to import MIDI track %1 (%2)")
              .arg (static_cast<int> (i) + 1)
              .arg (failure_reason (report)));
          return i;
        }
      // show the lanes so clips beyond the first lane are visible
      if (first_lane_index + i > 0)
        {
          lanes->setLanesVisible (true);
        }
    }
  return note_tracks->size ();
}

std::expected<std::vector<dsp::MidiFile::NoteTrack>, utils::Utf8String>
FileImporter::parse_midi_note_tracks (const std::filesystem::path &filePath)
{
  try
    {
      dsp::MidiFile                         midi_file{ filePath };
      std::vector<dsp::MidiFile::NoteTrack> note_tracks;
      for (const auto i : std::views::iota (0, midi_file.num_note_tracks ()))
        {
          note_tracks.push_back (midi_file.read_note_track (i));
        }
      return note_tracks;
    }
  catch (const ZrythmException &e)
    {
      return std::unexpected (e.what_string ());
    }
}

void
FileImporter::rename_track_to_file_basename (
  structure::tracks::Track    &track,
  const std::filesystem::path &filePath)
{
  const auto base_name = utils::Utf8String::from_path (filePath.stem ());
  const auto unique_name =
    track_collection_.get_unique_name_for_track (track.get_uuid (), base_name);
  const auto report = operation_dispatcher_.invoke (
    operations::track_set_name_operation (), &track, unique_name);
  if (!report.applied ())
    {
      z_warning ("Renaming the imported track failed: {}", report.message);
    }
}

FileImporter::FileType
FileImporter::getFileType (const QString &filePath) const
{
  if (isMidiFile (filePath))
    {
      return FileType::Midi;
    }

  if (isAudioFile (filePath))
    {
      return FileType::Audio;
    }

  return FileType::Unsupported;
}

bool
FileImporter::isAudioFile (const QString &filePath) const
{
  auto file = utils::Utf8String::from_qstring (filePath).to_juce_file ();

  if (!file.existsAsFile ())
    {
      return false;
    }

  // Try to create an audio reader for the file
  const auto reader = std::unique_ptr<juce::AudioFormatReader> (
    audio_format_manager_.createReaderFor (file));

  return reader != nullptr;
}

bool
FileImporter::isMidiFile (const QString &filePath) const
{
  return dsp::MidiFile::is_midi_file (
    utils::Utf8String::from_qstring (filePath).to_path ());
}

double
FileImporter::getFileDurationTicks (const QString &filePath) const
{
  const auto file_path = utils::Utf8String::from_qstring (filePath).to_path ();
  if (isMidiFile (filePath))
    {
      const auto note_tracks = parse_midi_note_tracks (file_path);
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

  if (isAudioFile (filePath))
    {
      const auto file =
        utils::Utf8String::from_qstring (filePath).to_juce_file ();
      const auto reader = std::unique_ptr<juce::AudioFormatReader> (
        audio_format_manager_.createReaderFor (file));
      if (
        reader == nullptr || reader->sampleRate <= 0.0
        || reader->lengthInSamples <= 0)
        {
          return -1.0;
        }
      const auto seconds =
        static_cast<double> (reader->lengthInSamples) / reader->sampleRate;
      return tempo_map_.seconds_to_tick (units::seconds (seconds)).asDouble ();
    }

  return -1.0;
}
}
