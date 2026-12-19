// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <concepts>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "commands/rename_track_command.h"
#include "dsp/midi_file.h"
#include "dsp/tick_types.h"
#include "services/file_import.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_factory.h"
#include "structure/arrangement/arranger_object_fwd.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/scenes/clip_slot.h"
#include "structure/tracks/singleton_tracks.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_lane.h"
#include "structure/tracks/track_lane_list.h"
#include "undo/undo_stack.h"
#include "utils/exceptions.h"
#include "utils/refusal.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QObject>

#include "operations/arranger_object_operations.h"
#include "operations/import_operations.h"
#include "operations/operation_context.h"
#include "operations/track_operations.h"
#include <fmt/format.h>
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

namespace detail
{

namespace
{

using structure::arrangement::ArrangerObject;
using structure::arrangement::ArrangerObjectUuidReference;
using structure::arrangement::AudioClip;
using structure::arrangement::MidiClip;
using structure::tracks::Track;
using structure::tracks::TrackLane;

/** A clip owner parameter naming @p target. */
ClipOwnerParam
clip_owner_of (auto * target)
{
  auto owner = ClipOwnerParam::from_value (ClipOwnerParam::ValueType{ target });
  assert (owner.has_value ());
  return *owner;
}

/** The string the result of @p report carries under @p key, if any. */
std::optional<std::string>
result_string (const OperationReport &report, std::string_view key)
{
  if (!report.result.is_object ())
    {
      return std::nullopt;
    }
  const auto it = report.result.find (std::string (key));
  if (it == report.result.end () || !it->is_string ())
    {
      return std::nullopt;
    }
  return it->get<std::string> ();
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

/** A MIDI clip at @p start holding @p notes and named @p name. */
std::expected<ArrangerObjectUuidReference, Refusal>
build_midi_clip_from_notes (
  OperationContext                    &ctx,
  units::precise_tick_t                start,
  std::span<const dsp::MidiFile::Note> notes,
  const utils::Utf8String             &name)
{
  const auto length = detail::accepted_length (
    start, std::optional{ detail::end_of_last_note (notes) }, "clip");
  if (!length.has_value ())
    {
      return std::unexpected (length.error ());
    }
  auto  &factory = ctx.environment ().arranger_object_factory ();
  auto   clip_ref = detail::build_clip<MidiClip> (factory, start, *length);
  auto * clip = clip_ref.get_object_as<MidiClip> ();
  detail::populate_midi_clip (factory, *clip, notes);
  if (!name.empty ())
    {
      clip->name ()->setName (name.to_qstring ());
    }
  return clip_ref;
}

/** An audio clip of @p path at @p start. */
std::expected<ArrangerObjectUuidReference, Refusal>
build_audio_clip_from_file (
  OperationContext        &ctx,
  units::precise_tick_t    start,
  const utils::Utf8String &path)
{
  auto &factory = ctx.environment ().arranger_object_factory ();
  try
    {
      auto clip_ref =
        factory.create_audio_clip_from_file (path.to_qstring (), start);
      auto *     clip = clip_ref.get_object_as<AudioClip> ();
      const auto checked = detail::check_end (
        structure::arrangement::timeline_end_ticks (*clip).asQuantity (),
        "clip");
      if (!checked.has_value ())
        {
          return std::unexpected (checked.error ());
        }
      return clip_ref;
    }
  catch (const utils::ZrythmException &e)
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::InvalidParameter, utils::format_exception (e) });
    }
  catch (const std::exception &e)
    {
      return std::unexpected (
        Refusal{
          utils::RefusalKind::InvalidParameter,
          utils::Utf8String::from_utf8_encoded_string (e.what ()).str () });
    }
}

/**
 * Adds an empty track of @p type named after @p file_path's basename, made
 * unique against the track collection. @p warning receives the reason when
 * the track could not be added, and the return value is null then.
 */
Track *
add_imported_track (
  OperationContext            &ctx,
  Track::Type                  type,
  const std::filesystem::path &file_path,
  std::string                 &warning)
{
  const auto kind_name = type == Track::Type::Midi ? "MIDI" : "audio";
  const auto added = detail::add_empty_track (ctx, type);
  if (!added.has_value ())
    {
      warning = fmt::format (
        "Failed to add an {} track ({})", kind_name, added.error ().reason);
      return nullptr;
    }
  if (!added->has_value ())
    {
      warning = fmt::format ("Failed to add an {} track", kind_name);
      return nullptr;
    }
  auto *     track = **added;
  const auto base_name = utils::Utf8String::from_path (file_path.stem ());
  const auto unique_name =
    ctx.environment ().track_collection ().get_unique_name_for_track (
      track->get_uuid (), base_name);
  std::ignore = ctx.push_command (
    std::make_unique<commands::RenameTrackCommand> (
      *track, unique_name.to_qstring ()));
  return track;
}

/**
 * Builds and attaches a clip of @p ClipT to lane @p lane_index of @p track
 * at @p ticks, showing the track's lanes when the clip lands beyond the
 * first lane. A refused build or push leaves no lane behind.
 */
template <structure::arrangement::LaneOwnedObject ClipT, typename Build>
OperationReport
add_clip_in_lane (
  OperationContext                       &ctx,
  Track                                  &track,
  size_t                                  lane_index,
  const std::optional<dsp::TimelineTick> &ticks,
  Build                                 &&build)
{
  constexpr auto key =
    std::same_as<ClipT, MidiClip>
      ? detail::result_keys::midi_clip
      : detail::result_keys::audio_clip;
  const auto start =
    ticks.has_value () ? ticks->asQuantity () : units::ticks (0.0);
  auto built = build (start);
  if (!built.has_value ())
    {
      return ctx.refused (built.error ().kind, built.error ().reason);
    }
  auto   clip_ref = std::move (*built);
  auto * lanes = track.lanes ();
  assert (lanes != nullptr);
  const auto lane_count_before = lanes->size ();
  const auto failed_pushes_before = ctx.failed_push_count ();
  lanes->create_missing_lanes (lane_index);
  const auto report = detail::add_clip_to_owner<ClipT> (
    ctx, clip_owner_of (lanes->at (lane_index)), ticks, key,
    [&clip_ref] (units::precise_tick_t)
      -> std::expected<ArrangerObjectUuidReference, Refusal> {
      return std::expected<ArrangerObjectUuidReference, Refusal> (
        std::move (clip_ref));
    });
  if (!report.applied () || ctx.failed_push_count () > failed_pushes_before)
    {
      while (lanes->size () > (std::max) (lane_count_before, size_t{ 1 }))
        {
          lanes->removeLane (lanes->size () - 1);
        }
      return report;
    }
  if (lane_index > 0)
    {
      lanes->setLanesVisible (true);
    }
  return report;
}

/**
 * Returns why the clip of @p note_track starting at @p start does not fit
 * in the tick bound, or no value when it does.
 */
std::optional<std::string>
midi_clip_warning (
  dsp::TimelineTick               start,
  const dsp::MidiFile::NoteTrack &note_track)
{
  const auto notes = std::span<const dsp::MidiFile::Note>{ note_track.notes };
  if (notes.empty ())
    {
      return std::string ("the note track holds no notes");
    }
  const auto accepted = detail::accepted_length (
    start.asQuantity (), std::optional{ detail::end_of_last_note (notes) },
    "clip");
  if (!accepted.has_value ())
    {
      return accepted.error ().reason;
    }
  return std::nullopt;
}

/**
 * Returns the warning when a clip of @p note_tracks starting at @p start
 * does not fit in the tick bound, or no value when every clip does.
 */
std::optional<std::string>
midi_clips_warning (
  dsp::TimelineTick                         start,
  std::span<const dsp::MidiFile::NoteTrack> note_tracks)
{
  for (const auto i : std::views::iota (0uz, note_tracks.size ()))
    {
      if (const auto reason = midi_clip_warning (start, note_tracks[i]))
        {
          return fmt::format (
            "Failed to import MIDI track {} ({})", i + 1, *reason);
        }
    }
  return std::nullopt;
}

/**
 * Adds one MIDI clip per note track of @p note_tracks to @p track, in
 * consecutive lanes starting at @p first_lane. On failure @p warning
 * receives the reason, and the clips created before the failure are still
 * returned.
 */
std::vector<std::string>
add_midi_clips (
  OperationContext                         &ctx,
  Track                                    &track,
  std::span<const dsp::MidiFile::NoteTrack> note_tracks,
  dsp::TimelineTick                         start,
  size_t                                    first_lane,
  std::string                              &warning)
{
  std::vector<std::string> clips;
  for (const auto i : std::views::iota (0uz, note_tracks.size ()))
    {
      const auto &note_track = note_tracks[i];
      const auto  notes =
        std::span<const dsp::MidiFile::Note>{ note_track.notes };
      const auto report = add_clip_in_lane<MidiClip> (
        ctx, track, first_lane + i, std::optional<dsp::TimelineTick>{ start },
        [&] (units::precise_tick_t clip_start) {
          return build_midi_clip_from_notes (
            ctx, clip_start, notes, note_track.name);
        });
      if (!report.applied ())
        {
          warning = fmt::format (
            "Failed to import MIDI track {} ({})", i + 1, report.message);
          break;
        }
      if (
        const auto uuid = result_string (report, detail::result_keys::midi_clip))
        {
          clips.push_back (*uuid);
        }
    }
  return clips;
}

/**
 * Adds an audio clip of @p path to @p track at @p start in lane
 * @p lane_index. Returns the UUID of the clip, or no value with @p warning
 * set when the clip could not be added.
 */
std::optional<std::string>
add_audio_clip (
  OperationContext        &ctx,
  Track                   &track,
  const utils::Utf8String &path,
  dsp::TimelineTick        start,
  size_t                   lane_index,
  std::string             &warning)
{
  const auto report = add_clip_in_lane<AudioClip> (
    ctx, track, lane_index, std::optional<dsp::TimelineTick>{ start },
    [&] (units::precise_tick_t clip_start) {
      return build_audio_clip_from_file (ctx, clip_start, path);
    });
  if (!report.applied ())
    {
      warning = fmt::format ("Failed to import audio file ({})", report.message);
      return std::nullopt;
    }
  return result_string (report, detail::result_keys::audio_clip);
}

/**
 * Returns @p report with the UUID of the clip it added under `clip`; a
 * refused @p report is returned unchanged.
 */
OperationReport
clip_result (
  OperationContext      &ctx,
  const OperationReport &report,
  std::string_view       key)
{
  if (!report.applied ())
    {
      return report;
    }
  const auto uuid = result_string (report, key);
  assert (uuid.has_value ());
  return ctx.applied (
    nlohmann::json{
      { "clip", *uuid }
  });
}

} // namespace

OperationReport
import_files (
  OperationContext                                    &ctx,
  std::span<const utils::Utf8String>                   paths,
  const std::optional<dsp::TimelineTick>              &ticks,
  const std::optional<structure::tracks::Track *>     &track,
  const std::optional<structure::tracks::TrackLane *> &lane)
{
  std::optional<size_t> first_lane_index;
  if (lane.has_value ())
    {
      if (!track.has_value ())
        {
          return ctx.refused (
            utils::RefusalKind::InvalidParameter,
            "the lane requires the track it belongs to");
        }
      const auto * lanes = track.value ()->lanes ();
      if (lanes == nullptr)
        {
          return ctx.refused (
            utils::RefusalKind::InvalidParameter, "the track has no lanes");
        }
      first_lane_index = lanes->indexOfLane (lane.value ());
      if (!first_lane_index.has_value ())
        {
          return ctx.refused (
            utils::RefusalKind::InvalidParameter,
            "the lane does not belong to the track");
        }
    }

  const auto start = ticks.value_or (dsp::TimelineTick{ units::ticks (0.0) });
  auto      &env = ctx.environment ();

  std::vector<std::string>    created_tracks;
  std::vector<std::string>    created_clips;
  std::vector<nlohmann::json> warnings;
  size_t                      lane_offset = 0;

  undo::UndoStack::ScopedMacro macro (
    env.undo_stack (), QObject::tr ("Import Files"));

  for (const auto &path : paths)
    {
      const auto file_path = path.to_path ();
      const auto record_warning = [&] (std::string message) {
        warnings.push_back (
          nlohmann::json{
            { "path",    std::string (path.view ()) },
            { "message", std::move (message)        },
        });
      };
      try
        {
          const auto kind = services::get_file_kind (file_path);
          if (kind == services::FileKind::Unsupported)
            {
              record_warning ("Unsupported file type");
              continue;
            }

          if (track.has_value ())
            {
              auto      &target_track = *track.value ();
              const auto clip_type =
                kind == services::FileKind::Midi
                  ? ArrangerObject::Type::MidiClip
                  : ArrangerObject::Type::AudioClip;
              if (
                !Track::type_can_have_clip_type (target_track.type (), clip_type))
                {
                  record_warning (
                    kind == services::FileKind::Midi
                      ? "MIDI files can only be imported into MIDI or "
                        "instrument tracks"
                      : "Audio files can only be imported into audio tracks");
                  continue;
                }
              const auto base_lane = first_lane_index.value_or (0) + lane_offset;
              if (kind == services::FileKind::Midi)
                {
                  const auto note_tracks =
                    services::read_midi_note_tracks (file_path);
                  if (!note_tracks.has_value ())
                    {
                      record_warning (
                        fmt::format (
                          "Failed to read MIDI file ({})",
                          note_tracks.error ().view ()));
                      continue;
                    }
                  if (note_tracks->empty ())
                    {
                      record_warning ("MIDI file contains no notes");
                      continue;
                    }
                  if (
                    const auto warning = midi_clips_warning (start, *note_tracks))
                    {
                      record_warning (*warning);
                      continue;
                    }
                  std::string warning;
                  auto        clips = add_midi_clips (
                    ctx, target_track, *note_tracks, start, base_lane, warning);
                  if (!warning.empty ())
                    {
                      record_warning (std::move (warning));
                    }
                  lane_offset += clips.size ();
                  created_clips.append_range (std::move (clips));
                }
              else
                {
                  std::string warning;
                  const auto  clip = add_audio_clip (
                    ctx, target_track, path, start, base_lane, warning);
                  if (!warning.empty ())
                    {
                      record_warning (std::move (warning));
                    }
                  else if (clip.has_value ())
                    {
                      created_clips.push_back (*clip);
                    }
                  if (clip.has_value ())
                    {
                      ++lane_offset;
                    }
                }
              continue;
            }

          if (kind == services::FileKind::Midi)
            {
              const auto note_tracks =
                services::read_midi_note_tracks (file_path);
              if (!note_tracks.has_value ())
                {
                  record_warning (
                    fmt::format (
                      "Failed to read MIDI file ({})",
                      note_tracks.error ().view ()));
                  continue;
                }
              if (note_tracks->empty ())
                {
                  record_warning ("MIDI file contains no notes");
                  continue;
                }
              if (const auto warning = midi_clips_warning (start, *note_tracks))
                {
                  record_warning (*warning);
                  continue;
                }
              std::string warning;
              auto *      added =
                add_imported_track (ctx, Track::Type::Midi, file_path, warning);
              if (added == nullptr)
                {
                  record_warning (std::move (warning));
                  continue;
                }
              created_tracks.push_back (uuid_to_string (*added));
              auto clips =
                add_midi_clips (ctx, *added, *note_tracks, start, 0, warning);
              if (!warning.empty ())
                {
                  record_warning (std::move (warning));
                }
              created_clips.append_range (std::move (clips));
            }
          else
            {
              if (env.singleton_tracks ().masterTrack () == nullptr)
                {
                  record_warning (
                    "Failed to add an audio track (this session has no master "
                    "track to route to)");
                  continue;
                }
              const auto built =
                build_audio_clip_from_file (ctx, start.asQuantity (), path);
              if (!built.has_value ())
                {
                  record_warning (
                    fmt::format (
                      "Failed to import audio file ({})", built.error ().reason));
                  continue;
                }
              std::string warning;
              auto *      added = add_imported_track (
                ctx, Track::Type::Audio, file_path, warning);
              if (added == nullptr)
                {
                  record_warning (std::move (warning));
                  continue;
                }
              created_tracks.push_back (uuid_to_string (*added));
              const auto report = add_clip_in_lane<AudioClip> (
                ctx, *added, 0, std::optional<dsp::TimelineTick>{ start },
                [clip_ref = std::move (*built)] (units::precise_tick_t) mutable
                  -> std::expected<ArrangerObjectUuidReference, Refusal> {
                  return std::expected<ArrangerObjectUuidReference, Refusal> (
                    std::move (clip_ref));
                });
              if (!report.applied ())
                {
                  record_warning (
                    fmt::format (
                      "Failed to import audio file ({})", report.message));
                  continue;
                }
              if (
                const auto uuid =
                  result_string (report, detail::result_keys::audio_clip))
                {
                  created_clips.push_back (*uuid);
                }
            }
        }
      catch (const utils::ZrythmException &e)
        {
          record_warning (
            fmt::format ("Failed to import file ({})", e.what_string ().view ()));
        }
      catch (const std::exception &e)
        {
          record_warning (
            fmt::format (
              "Failed to import file ({})",
              utils::Utf8String::from_utf8_encoded_string (e.what ()).view ()));
        }
    }

  return ctx.applied (
    nlohmann::json{
      { "tracks",   std::move (created_tracks) },
      { "clips",    std::move (created_clips)  },
      { "warnings", std::move (warnings)       },
  });
}

OperationReport
import_file_to_clip_slot (
  OperationContext             &ctx,
  structure::scenes::ClipSlot * slot,
  const utils::Utf8String      &path)
{
  const auto file_path = path.to_path ();
  if (const auto existing = detail::existing_file (path); !existing.has_value ())
    {
      return ctx.refused (existing.error ().kind, existing.error ().reason);
    }
  const auto kind = services::get_file_kind (file_path);
  if (kind == services::FileKind::Unsupported)
    {
      return ctx.refused (
        utils::RefusalKind::Unsupported, "Unsupported file type");
    }
  undo::UndoStack::ScopedMacro macro (
    ctx.environment ().undo_stack (), QObject::tr ("Import File"));
  if (kind == services::FileKind::Midi)
    {
      const auto report = detail::add_clip_to_owner<MidiClip> (
        ctx, clip_owner_of (slot), std::optional<dsp::TimelineTick>{},
        detail::result_keys::midi_clip,
        [&] (units::precise_tick_t)
          -> std::expected<ArrangerObjectUuidReference, Refusal> {
          const auto note_tracks = services::read_midi_note_tracks (file_path);
          if (!note_tracks.has_value ())
            {
              return std::unexpected (
                Refusal{
                  utils::RefusalKind::InvalidParameter,
                  fmt::format (
                    "Failed to read MIDI file ({})",
                    note_tracks.error ().view ()) });
            }
          if (note_tracks->empty ())
            {
              return std::unexpected (
                Refusal{
                  utils::RefusalKind::InvalidParameter,
                  "MIDI file contains no notes" });
            }
          const auto notes = all_notes (*note_tracks);
          const auto length = detail::end_of_last_note (notes);
          const auto accepted = detail::accepted_length (
            units::ticks (0.0), std::optional{ length }, "clip");
          if (!accepted.has_value ())
            {
              return std::unexpected (accepted.error ());
            }
          auto &factory = ctx.environment ().arranger_object_factory ();
          auto  clip_ref = detail::build_clip<MidiClip> (
            factory, units::ticks (0.0), *accepted);
          auto * clip = clip_ref.get_object_as<MidiClip> ();
          detail::populate_midi_clip (factory, *clip, notes);
          const auto name = clip_name (*note_tracks);
          if (!name.empty ())
            {
              clip->name ()->setName (name.to_qstring ());
            }
          return clip_ref;
        });
      return clip_result (ctx, report, detail::result_keys::midi_clip);
    }

  const auto report = detail::add_clip_to_owner<AudioClip> (
    ctx, clip_owner_of (slot), std::optional<dsp::TimelineTick>{},
    detail::result_keys::audio_clip, [&] (units::precise_tick_t clip_start) {
      return build_audio_clip_from_file (ctx, clip_start, path);
    });
  return clip_result (ctx, report, detail::result_keys::audio_clip);
}

} // namespace detail

std::vector<Operation>
make_import_operations ()
{
  return {
    Operation{ project_import_files_operation () },
    Operation{ clip_import_file_operation () },
  };
}

} // namespace zrythm::operations
