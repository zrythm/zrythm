// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <string_view>

#include "structure/tracks/track_all.h"
#include "structure/tracks/track_lane.h"

#include <QList>
#include <QObject>
#include <QStringList>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::operations
{
class OperationDispatcher;
struct OperationReport;
}

namespace zrythm::actions
{

/**
 * @brief Sends track list and track clipboard requests to the track.*
 * operations.
 *
 * A call that its operation refuses or that fails emits
 * operationRefused(). A paste or a duplication that attaches tracks
 * emits tracksAttached() when they joined the collection.
 */
class TrackCollectionOperator : public QObject
{
  Q_OBJECT
  Q_PROPERTY (
    bool canPasteTracks READ canPasteTracks NOTIFY canPasteTracksChanged FINAL)
  QML_ELEMENT
  QML_UNCREATABLE ("Needs an operation dispatcher")

public:
  explicit TrackCollectionOperator (
    operations::OperationDispatcher &operation_dispatcher,
    QObject *                        parent = nullptr);

  /** Whether the clipboard holds tracks that can be pasted. */
  [[nodiscard]] bool canPasteTracks () const;

  /**
   * @brief Moves tracks to a new position in the track list.
   *
   * @param tracks Tracks to move, in their current order.
   * @param targetPosition The position where the first track should end up.
   * @param targetFolder If non-null, the folder track to make the moved
   *   tracks children of. If null and the target position is inside a
   *   folder, the enclosing folder is used.
   */
  Q_INVOKABLE void moveTracks (
    const QList<zrythm::structure::tracks::Track *> &tracks,
    int                                              targetPosition,
    zrythm::structure::tracks::Track *               targetFolder);

  /**
   * @brief Convenience overload for QML - moves without specifying a folder.
   *
   * QML cannot resolve C++ default parameters on Q_INVOKABLE methods.
   */
  Q_INVOKABLE void moveTracks (
    const QList<zrythm::structure::tracks::Track *> &tracks,
    int                                              targetPosition)
  {
    moveTracks (tracks, targetPosition, nullptr);
  }

  /** Turns solo off on every soloed track, as one undo step. */
  Q_INVOKABLE void unsoloAllTracks ();

  /** Turns mute off on every muted track, as one undo step. */
  Q_INVOKABLE void unmuteAllTracks ();

  /** Turns listen off on every listened track, as one undo step. */
  Q_INVOKABLE void unlistenAllTracks ();

  /**
   * @brief Removes the given tracks (and their descendants if foldable).
   *
   * A call that the operation refuses, such as one naming a singleton
   * track, emits operationRefused() and changes nothing.
   */
  Q_INVOKABLE void
  deleteTracks (const QList<zrythm::structure::tracks::Track *> &tracks);

  /**
   * @brief Deletes the given lane from its track.
   *
   * The lane's clips stay owned by the lane, so undoing the deletion
   * restores the lane with its contents. A refusal is emitted through
   * operationRefused().
   */
  Q_INVOKABLE void deleteLane (zrythm::structure::tracks::TrackLane * lane);

  /**
   * @brief Copies the closure of @p tracks (each track with its lanes,
   * clips, automation, channel and plugins) to the clipboard.
   *
   * Folder tracks are expanded to their descendants.
   *
   * @return false if the selection is empty or the copy was refused, in
   * which case the clipboard keeps its previous payload and a refusal is
   * emitted through operationRefused().
   */
  Q_INVOKABLE bool
  copyTracks (const QList<zrythm::structure::tracks::Track *> &tracks);

  /**
   * @brief Copies @p tracks to the clipboard, then removes them.
   *
   * @return false if the copy step refused the call; the project and the
   * clipboard are then unchanged.
   */
  Q_INVOKABLE bool
  cutTracks (const QList<zrythm::structure::tracks::Track *> &tracks);

  /**
   * @brief Pastes the clipboard's tracks into the collection.
   *
   * @param target_position Position the first pasted track ends up at
   * (-1 appends to the end of the collection).
   *
   * The pasted tracks emit tracksAttached() when they joined the
   * collection, during this call when every plugin instantiated at once
   * and when the job of the paste ended otherwise. A paste that the
   * operation refuses or that fails emits operationRefused(). A paste
   * whose content had to be modified emits pasteContentModified().
   */
  Q_INVOKABLE void pasteTracks (int target_position);

  /**
   * @brief Duplicates @p tracks, inserting after the last of them.
   *
   * The duplicates are cloned directly without touching the clipboard
   * contents.
   *
   * The copies emit tracksAttached() as pasteTracks() describes, and a
   * refusal or failure is emitted through operationRefused().
   */
  Q_INVOKABLE void
  duplicateTracks (const QList<zrythm::structure::tracks::Track *> &tracks);

Q_SIGNALS:
  /**
   * @brief Emitted when an operation is refused or fails, with the reason.
   */
  void operationRefused (const QString &reason);

  /**
   * @brief Emitted after a paste whose content was modified (dropped
   * audio or severed references), with a summary.
   */
  void pasteContentModified (const QString &summary);

  /**
   * @brief Emitted when the tracks of a paste or a duplication joined the
   * collection.
   *
   * @param uuidStrings The UUIDs of the tracks, without braces.
   */
  void tracksAttached (const QStringList &uuidStrings);

  void canPasteTracksChanged ();

private:
  /** Logs @p what and emits operationRefused() for @p report. */
  void report_operation_problem (
    std::string_view                   what,
    const operations::OperationReport &report);

  /**
   * Reports @p report of a call that attaches tracks: reports the
   * attached tracks in the call when the report has no job, and when the
   * job ended otherwise.
   */
  void report_when_attached (
    const operations::OperationReport &report,
    bool                               report_content_modified);

  /**
   * Emits tracksAttached() for the attached tracks of @p report and, when
   * @p report_content_modified is true, pasteContentModified() for the
   * content the paste had to discard. Emits operationRefused() when the
   * call did not apply.
   */
  void report_tracks_attached (
    const operations::OperationReport &report,
    bool                               report_content_modified);

  /** Logs @p reason and emits operationRefused(). */
  void refuse_operation (const QString &reason);

  operations::OperationDispatcher &operation_dispatcher_;
};

} // namespace zrythm::actions
