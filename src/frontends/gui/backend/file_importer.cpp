// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "dsp/tempo_map.h"
#include "dsp/tick_types.h"
#include "frontends/gui/backend/file_importer.h"
#include "frontends/gui/backend/operation_reporter.h"
#include "services/file_import.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include "operations/import_operations.h"
#include "operations/operation_dispatcher.h"

namespace zrythm::frontends::gui
{

namespace
{

/** The UTF-8 paths of @p file_paths. */
std::vector<utils::Utf8String>
utf8_paths (const QStringList &file_paths)
{
  return file_paths | std::views::transform ([] (const QString &path) {
           return utils::Utf8String::from_qstring (path);
         })
         | std::ranges::to<std::vector> ();
}

} // namespace

FileImporter::FileImporter (
  operations::OperationDispatcher &operation_dispatcher,
  const dsp::TempoMap             &tempo_map,
  OperationReporter               &reporter,
  QObject *                        parent)
    : QObject (parent), operation_dispatcher_ (operation_dispatcher),
      tempo_map_ (tempo_map), reporter_ (reporter)
{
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
  if (filePaths.empty ())
    {
      return;
    }
  std::optional<structure::tracks::Track *> track_arg;
  if (track != nullptr)
    {
      track_arg = track;
    }
  std::optional<structure::tracks::TrackLane *> lane_arg;
  if (lane != nullptr)
    {
      lane_arg = lane;
    }
  const auto report = operation_dispatcher_.invoke (
    operations::project_import_files_operation (), utf8_paths (filePaths),
    std::optional<dsp::TimelineTick>{
      dsp::TimelineTick{ units::ticks (startTicks) } },
    track_arg, lane_arg);
  if (!report.applied ())
    {
      report_failure (filePaths.front (), report);
      return;
    }
  report_warnings (report);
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
      reporter_.report_failed_import (
        filePath, tr ("No clip slot found for the track"));
      return;
    }
  const auto report = operation_dispatcher_.invoke (
    operations::clip_import_file_operation (), clipSlot,
    utils::Utf8String::from_qstring (filePath));
  if (!report.applied ())
    {
      report_failure (filePath, report);
    }
}

FileImporter::FileType
FileImporter::getFileType (const QString &filePath) const
{
  switch (services::get_file_kind (
    utils::Utf8String::from_qstring (filePath).to_path ()))
    {
    case services::FileKind::Audio:
      return FileType::Audio;
    case services::FileKind::Midi:
      return FileType::Midi;
    case services::FileKind::Unsupported:
      return FileType::Unsupported;
    }
  std::unreachable ();
}

bool
FileImporter::isAudioFile (const QString &filePath) const
{
  return services::is_audio_file (
    utils::Utf8String::from_qstring (filePath).to_path ());
}

bool
FileImporter::isMidiFile (const QString &filePath) const
{
  return services::is_midi_file (
    utils::Utf8String::from_qstring (filePath).to_path ());
}

double
FileImporter::getFileDurationTicks (const QString &filePath) const
{
  return services::get_duration_ticks (
    utils::Utf8String::from_qstring (filePath).to_path (), tempo_map_);
}

void
FileImporter::report_warnings (const operations::OperationReport &report)
{
  if (!report.result.is_object ())
    {
      return;
    }
  const auto warnings = report.result.find ("warnings");
  if (warnings == report.result.end () || !warnings->is_array ())
    {
      return;
    }
  for (const auto &warning : *warnings)
    {
      if (!warning.is_object ())
        {
          continue;
        }
      const auto path = warning.find ("path");
      const auto message = warning.find ("message");
      if (
        path == warning.end () || message == warning.end ()
        || !path->is_string () || !message->is_string ())
        {
          continue;
        }
      reporter_.report_failed_import (
        utils::Utf8String::from_utf8_encoded_string (
          path->get_ref<const std::string &> ())
          .to_qstring (),
        utils::Utf8String::from_utf8_encoded_string (
          message->get_ref<const std::string &> ())
          .to_qstring ());
    }
}

void
FileImporter::report_failure (
  const QString                     &file_path,
  const operations::OperationReport &report)
{
  reporter_.report_failed_import (
    file_path,
    utils::Utf8String::from_utf8_encoded_string (report.message).to_qstring ());
}

} // namespace zrythm::frontends::gui
