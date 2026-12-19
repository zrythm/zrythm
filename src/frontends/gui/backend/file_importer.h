// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "dsp/tempo_map.h"
#include "structure/scenes/clip_slot.h"
#include "structure/scenes/scene.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_lane.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQmlIntegration/qqmlintegration.h>

#include "operations/operation.h"

namespace zrythm::operations
{
class OperationDispatcher;
}

namespace zrythm::frontends::gui
{

class OperationReporter;

/**
 * @brief Imports audio and MIDI files into the project through
 * project.import_files and clip.import_file.
 *
 * A file that cannot be imported is reported to the user through the
 * reporter.
 */
class FileImporter : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("One instance per project")

public:
  explicit FileImporter (
    operations::OperationDispatcher &operation_dispatcher,
    const dsp::TempoMap             &tempo_map,
    OperationReporter               &reporter,
    QObject *                        parent = nullptr);

  /**
   * @brief Enumeration for supported file types.
   */
  enum class FileType
  {
    Audio,
    Midi,
    Unsupported
  };

  Q_ENUM (FileType)

  /**
   * @brief Imports the given files.
   *
   * Each file is imported into @p track, when given, otherwise into a newly
   * created track named after the imported file. Files imported into the
   * same track place their clips in consecutive lanes. All files are
   * imported in one undo step. A file that cannot be imported is reported
   * to the user.
   *
   * @param filePaths Files to import.
   * @param startTicks Timeline position to import the contents at.
   * @param track Track to import into, or null to create a new track.
   */
  Q_INVOKABLE void importFiles (
    const QStringList         &filePaths,
    double                     startTicks,
    structure::tracks::Track * track);

  /**
   * @brief Imports the given files, targeting a specific lane.
   *
   * Like importFiles(), but the clips land in consecutive lanes starting at
   * @p lane when @p track is given. A null @p lane starts at the first
   * lane.
   *
   * @param filePaths Files to import.
   * @param startTicks Timeline position to import the contents at.
   * @param track Track to import into, or null to create a new track.
   * @param lane Lane to import into, or null for the first lane.
   */
  Q_INVOKABLE void importFilesToLane (
    const QStringList             &filePaths,
    double                         startTicks,
    structure::tracks::Track *     track,
    structure::tracks::TrackLane * lane);

  /**
   * @brief Imports one file into a clip slot.
   *
   * A missing @p track, @p scene or @p clipSlot is reported to the
   * user.
   *
   * @param filePath File to import.
   * @param track Track that owns @p clipSlot.
   * @param scene Scene that owns @p clipSlot.
   * @param clipSlot Clip slot that receives the clip.
   */
  Q_INVOKABLE void importFileToClipSlot (
    const QString                &filePath,
    structure::tracks::Track *    track,
    structure::scenes::Scene *    scene,
    structure::scenes::ClipSlot * clipSlot);

  /**
   * @brief Determines the type of a file.
   *
   * @param filePath Path to the file to check.
   * @return FileType indicating whether the file is audio, MIDI, or
   * unsupported.
   */
  Q_INVOKABLE FileType getFileType (const QString &filePath) const;

  /**
   * @brief Checks if a file is an audio file.
   *
   * @param filePath Path to the file to check.
   * @return true if the file is a supported audio format, false otherwise.
   */
  Q_INVOKABLE bool isAudioFile (const QString &filePath) const;

  /**
   * @brief Checks if a file is a MIDI file.
   *
   * @param filePath Path to the file to check.
   * @return true if the file is a valid MIDI file, false otherwise.
   */
  Q_INVOKABLE bool isMidiFile (const QString &filePath) const;

  /**
   * @brief Returns the duration of a file in timeline ticks.
   *
   * Audio durations are mapped to timeline ticks through the tempo map
   * from tick 0; MIDI durations are the furthest note end.
   *
   * @param filePath Path to the file to probe.
   * @return The duration in ticks, or a negative value when it cannot be
   * determined.
   */
  Q_INVOKABLE double getFileDurationTicks (const QString &filePath) const;

private:
  /** Reports each failed file of the "warnings" array of @p report. */
  void report_warnings (const operations::OperationReport &report);

  /** Reports the file @p file_path with the message of @p report, which is
   * not an applied report. */
  void report_failure (
    const QString                     &file_path,
    const operations::OperationReport &report);

  operations::OperationDispatcher &operation_dispatcher_;
  const dsp::TempoMap             &tempo_map_;
  OperationReporter               &reporter_;
};

} // namespace zrythm::frontends::gui
