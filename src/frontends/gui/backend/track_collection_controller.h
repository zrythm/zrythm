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

namespace zrythm::frontends::gui
{

class OperationReporter;

/**
 * @brief Adds and edits tracks and the track clipboard through the
 * track.* operations.
 *
 * A call that its operation refuses or that fails is reported to the
 * user. A paste or a duplication that attaches tracks emits
 * tracksAttached() when they joined the collection.
 */
class TrackCollectionController : public QObject
{
  Q_OBJECT
  Q_PROPERTY (
    bool canPasteTracks READ canPasteTracks NOTIFY canPasteTracksChanged FINAL)
  QML_ELEMENT
  QML_UNCREATABLE ("Needs an operation dispatcher")

public:
  explicit TrackCollectionController (
    operations::OperationDispatcher &operation_dispatcher,
    OperationReporter               &reporter,
    QObject *                        parent = nullptr);

  /** Whether the clipboard holds tracks that can be pasted. */
  [[nodiscard]] bool canPasteTracks () const;

  /**
   * @brief Adds an empty track of @p trackType through track.add and
   * returns it, or null when the operation refused or failed. The reason
   * is logged.
   */
  Q_INVOKABLE structure::tracks::Track *
              addTrack (structure::tracks::Track::Type trackType);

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
   * track, is reported to the user and changes nothing.
   */
  Q_INVOKABLE void
  deleteTracks (const QList<zrythm::structure::tracks::Track *> &tracks);

  /**
   * @brief Deletes the given lane from its track.
   *
   * The lane's clips stay owned by the lane, so undoing the deletion
   * restores the lane with its contents. A refusal is reported to the
   * user.
   */
  Q_INVOKABLE void deleteLane (zrythm::structure::tracks::TrackLane * lane);

  /**
   * @brief Copies the closure of @p tracks (each track with its lanes,
   * clips, automation, channel and plugins) to the clipboard.
   *
   * Folder tracks are expanded to their descendants.
   *
   * @return false if the selection is empty or the copy was refused, in
   * which case the clipboard keeps its previous payload and the refusal
   * is reported to the user.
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
   * operation refuses or that fails is reported to the user. A paste
   * whose content had to be modified is reported to the user as a
   * warning.
   */
  Q_INVOKABLE void pasteTracks (int target_position);

  /**
   * @brief Duplicates @p tracks, inserting after the last of them.
   *
   * The duplicates are cloned directly without touching the clipboard
   * contents.
   *
   * The copies emit tracksAttached() as pasteTracks() describes, and a
   * refusal or failure is reported to the user.
   */
  Q_INVOKABLE void
  duplicateTracks (const QList<zrythm::structure::tracks::Track *> &tracks);

Q_SIGNALS:
  /**
   * @brief Emitted when the tracks of a paste or a duplication joined the
   * collection.
   *
   * @param uuidStrings The UUIDs of the tracks, without braces.
   */
  void tracksAttached (const QStringList &uuidStrings);

  void canPasteTracksChanged ();

private:
  /**
   * Reports @p report of the call @p what that attaches tracks: reports
   * the attached tracks in the call when the report has no job, and when
   * the job ended otherwise.
   */
  void report_when_attached (
    std::string_view                   what,
    const operations::OperationReport &report,
    bool                               report_content_modified);

  /**
   * Emits tracksAttached() for the attached tracks of @p report and, when
   * @p report_content_modified is true, reports the content the paste
   * had to discard as a warning. Reports the call @p what when it did
   * not apply.
   */
  void report_tracks_attached (
    std::string_view                   what,
    const operations::OperationReport &report,
    bool                               report_content_modified);

  operations::OperationDispatcher &operation_dispatcher_;
  OperationReporter               &reporter_;
};

} // namespace zrythm::frontends::gui
