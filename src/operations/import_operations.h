// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "dsp/tick_types.h"
#include "utils/utf8_string.h"

#include "operations/operation.h"
#include "operations/operation_context.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"

namespace zrythm::structure::scenes
{
class ClipSlot;
} // namespace zrythm::structure::scenes

namespace zrythm::structure::tracks
{
class Track;
class TrackLane;
} // namespace zrythm::structure::tracks

namespace zrythm::operations
{

/** The most file paths one project.import_files call takes. */
inline constexpr std::size_t kMaxImportFilesPerCall = 1000;

/** The paths of a file import; at least one. */
using FilePathsParam =
  ArrayParam<StringParam<1, kMaxPathBytes>, 1, kMaxImportFilesPerCall>;

namespace detail
{

/**
 * Imports @p paths under the contract of project_import_files_operation()
 * and returns the report of the call.
 */
[[nodiscard]] OperationReport
import_files (
  OperationContext                                    &ctx,
  std::span<const utils::Utf8String>                   paths,
  const std::optional<dsp::TimelineTick>              &ticks,
  const std::optional<structure::tracks::Track *>     &track,
  const std::optional<structure::tracks::TrackLane *> &lane);

/**
 * Imports the file at @p path into @p slot under the contract of
 * clip_import_file_operation() and returns the report of the call.
 */
[[nodiscard]] OperationReport
import_file_to_clip_slot (
  OperationContext             &ctx,
  structure::scenes::ClipSlot * slot,
  const utils::Utf8String      &path);

} // namespace detail

/**
 * Imports audio and MIDI files into the project. Edit; takes the paths of
 * the files (at least one), optionally the position on the timeline in
 * ticks where the clips of every file start (0 when absent, a quarter note
 * is 960 ticks), optionally the track to import into and optionally the
 * lane of that track where the first clip lands.
 *
 * Without a track, each file creates a track of the kind of the file, named
 * after the file's basename made unique against the track collection. With
 * a track, the clips of a file land in consecutive lanes starting at the
 * given lane (the first lane when absent), and the clips of the next file
 * follow in the lanes after them. A multi-track MIDI file creates one clip
 * per note track in consecutive lanes.
 *
 * One call is one undo step, "Import Files". A file that fails (unsupported
 * kind, unreadable, no notes, a track that takes no clip of its kind, or a
 * clip that would end past the tick bound) adds one entry to `warnings`, an
 * object with `path` and `message`, and the other files still import. The
 * result lists the UUIDs of the created tracks in `tracks` and of the
 * created clips in `clips`, in creation order.
 *
 * Refuses the call, importing nothing, when the lane is given without the
 * track, when a lane is given for a track that has no lanes, or when the
 * lane is not a lane of the track (InvalidParameter).
 */
inline const auto &
project_import_files_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      "project", "import_files"
  },
    "Import audio and MIDI files into the project",
    std::array<ParamSpec, 4>{
      { { "paths", "Paths of the files to import" },
        { "ticks",
          "Start of the clips of every file on the timeline in ticks; 0 "
          "when absent; 960 ticks per quarter note" },
        { "track",
          "UUID of the track to import into; absent creates a track per "
          "file" },
        { "lane",
          "UUID of the lane of the track where the first clip lands; "
          "absent starts at the first lane" } } },
    "Returns the created tracks and clips and the failures: `tracks` "
    "holds the UUIDs of the created tracks, `clips` holds the UUIDs "
    "of the created clips, and `warnings` holds one object per failed "
    "file or clip, each with `path` and `message`.",
    [] (
      OperationContext &ctx, FilePathsParam paths,
      OptionalParam<TimelineTicksParam> ticks, OptionalParam<TrackParam> track,
      OptionalParam<TrackLaneParam> lane) -> OperationReport {
      return detail::import_files (
        ctx, paths.value (), ticks.value (), track.value (), lane.value ());
    });
  return operation;
}

/**
 * Imports one audio or MIDI file into a clip slot. Edit; takes the clip
 * slot and the path of the file. The clip starts at 0 and replaces the clip
 * the slot holds. A MIDI file with several note tracks becomes one clip
 * holding the notes of all of them, named after the first named note track.
 * One call is one undo step, "Import File". Returns the UUID of the clip in
 * `clip`.
 *
 * Refuses with Unsupported when the path names no supported file, when the
 * track of the slot takes no clip of the file's kind or when the slot is in
 * no scene; with NotFound when nothing exists at the path; with
 * InvalidParameter when the path is not a file, the MIDI file cannot be
 * read or has no notes; and with OutOfRange when the clip would end past
 * the tick bound.
 */
inline const auto &
clip_import_file_operation ()
{
  static const auto operation = TypedOperation (
    OperationKind::Edit,
    OperationId{
      "clip", "import_file"
  },
    "Import an audio or MIDI file into a clip slot",
    std::array<ParamSpec, 2>{
      { { "clip_slot", "UUID of the clip slot that receives the clip" },
        { "path", "Path of the audio or MIDI file to import" } } },
    "Returns the UUID of the imported clip under `clip`.",
    [] (
      OperationContext &ctx, ClipSlotParam clip_slot,
      StringParam<1, kMaxPathBytes> path) -> OperationReport {
      return detail::import_file_to_clip_slot (
        ctx, clip_slot.value (), path.value ());
    });
  return operation;
}

/** The project.* and clip.* import operations. */
std::vector<Operation>
make_import_operations ();

} // namespace zrythm::operations
