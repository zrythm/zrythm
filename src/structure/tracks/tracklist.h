// SPDX-FileCopyrightText: © 2018-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "structure/arrangement/arranger_object.h"
#include "structure/tracks/channel_send_routing.h"
#include "structure/tracks/singleton_tracks.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_routing.h"

#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::structure::tracks
{

/**
 * @brief A higher level wrapper over a track collection that serves as the
 * project's only tracklist.
 */
class Tracklist : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  Q_PROPERTY (
    zrythm::structure::tracks::TrackRouting * trackRouting READ trackRouting
      CONSTANT)
  Q_PROPERTY (
    zrythm::structure::tracks::ChannelSendRouting * channelSendRouting READ
      channelSendRouting CONSTANT)
  Q_PROPERTY (
    zrythm::structure::tracks::SingletonTracks * singletonTracks READ
      singletonTracks CONSTANT)
  Q_PROPERTY (
    zrythm::structure::tracks::TrackCollection * collection READ collection
      CONSTANT)
  Q_PROPERTY (
    int pinnedTracksCutoff READ pinnedTracksCutoff WRITE setPinnedTracksCutoff
      NOTIFY pinnedTracksCutoffChanged)
  QML_UNCREATABLE ("")

public:
  using ArrangerObjectPtrVariant = arrangement::ArrangerObjectPtrVariant;
  using ArrangerObject = arrangement::ArrangerObject;

public:
  explicit Tracklist (
    utils::IObjectRegistry &registry,
    QObject *               parent = nullptr);
  Q_DISABLE_COPY_MOVE (Tracklist)
  ~Tracklist () override;

  // ========================================================================
  // QML Interface
  // ========================================================================

  TrackCollection * collection () const { return track_collection_.get (); }

  SingletonTracks * singletonTracks () const
  {
    return singleton_tracks_.get ();
  }

  /**
   * Returns the track that owns @p timelineObject, or null when no
   * track owns it.
   */
  Q_INVOKABLE Track * getTrackForTimelineObject (
    const arrangement::ArrangerObject * timelineObject) const;

  /**
   * Returns the lane that owns @p timelineObject, or null when no lane
   * owns it.
   */
  Q_INVOKABLE TrackLane * getTrackLaneForObject (
    const arrangement::ArrangerObject * timelineObject) const;

  /**
   * @brief Returns the automation track that owns the given automation clip,
   * or nullptr if none does.
   */
  AutomationTrack *
  getAutomationTrackForObject (const arrangement::AutomationClip * clip) const;

  /**
   * @brief Calls @p visitor for every arranger object owned by the
   * tracklist.
   *
   * Covers all clips across all track lanes, chord clips, scale objects,
   * markers and automation clips. Tempo/time-signature objects are not
   * included (they are owned by the project's TempoObjectManager).
   */
  void for_each_arranger_object (
    const std::function<void (arrangement::ArrangerObjectUuidReference)>
      &visitor) const;

  Q_INVOKABLE bool isTrackPinned (const Track * track) const
  {
    return is_track_pinned (track->get_uuid ());
  }

  Q_INVOKABLE bool shouldBeVisible (const Track * track) const
  {
    return should_be_visible (track->get_uuid ());
  }

  Q_INVOKABLE bool hasChannel (const Track * track) const
  {
    return track->channel () != nullptr;
  }

  TrackRouting * trackRouting () const { return track_routing_.get (); }

  ChannelSendRouting * channelSendRouting () const
  {
    return channel_send_routing_.get ();
  }

  int  pinnedTracksCutoff () const { return pinned_tracks_cutoff_; }
  void setPinnedTracksCutoff (int index)
  {
    if (index == pinned_tracks_cutoff_)
      return;

    pinned_tracks_cutoff_ = index;
    Q_EMIT pinnedTracksCutoffChanged (index);
  }
  Q_SIGNAL void pinnedTracksCutoffChanged (int index);

  // ========================================================================

  friend void init_from (
    Tracklist             &obj,
    const Tracklist       &other,
    utils::ObjectCloneType clone_type);

  Track * get_track (const TrackUuid &id) const
  {
    const auto &tracks = collection ()->tracks ();
    auto        it = std::ranges::find (tracks, id, &TrackUuidReference::id);
    return it != tracks.end () ? it->get () : nullptr;
  }

  /**
   * Returns the Track after delta visible Track's.
   *
   * Negative delta searches backwards.
   *
   * This function searches tracks only in the same Tracklist as the given one
   * (ie, pinned or not).
   */
  std::optional<TrackPtrVariant>
  get_visible_track_after_delta (Track::Uuid track_id, int delta) const;

  /**
   * Multiplies all tracks' heights and returns if the operation was valid.
   *
   * @param visible_only Only apply to visible tracks.
   */
  bool multiply_track_heights (
    double multiplier,
    bool   visible_only,
    bool   check_only,
    bool   fire_events);

  /**
   * Handle a click selection.
   */
  void handle_click (TrackUuid track_id, bool ctrl, bool shift, bool dragged);

  std::optional<TrackUuidReference>
  get_track_for_plugin (const plugins::Plugin::Uuid &plugin_id) const;

  /**
   * Returns whether the track should be visible.
   *
   * Takes into account Track.visible and whether any of the track's foldable
   * parents are folded.
   */
  bool should_be_visible (const Track::Uuid &track_id) const;

  /**
   * @brief Returns whether the track at @p index is pinned.
   */
  bool is_track_pinned (int index) const
  {
    return index < pinned_tracks_cutoff_;
  }

  bool is_track_pinned (Track::Uuid track_id) const
  {
    return is_track_pinned (
      static_cast<int> (collection ()->get_track_index (track_id)));
  }

  auto get_track_route_target (const TrackUuid &source_track) const
  {
    return track_routing_->get_output_track (source_track);
  }

  /**
   * Marks the track for bouncing.
   *
   * @param mark_children Whether to mark all children tracks as well. Used
   * when exporting stems on the specific track stem only. IMPORTANT:
   * Track.bounce_to_master must be set beforehand if this is true.
   * @param mark_parents Whether to mark all parent tracks as well.
   */
  void mark_track_for_bounce (
    TrackPtrVariant track_var,
    bool            bounce,
    bool            mark_clips,
    bool            mark_children,
    bool            mark_parents);

private:
  static constexpr auto kPinnedTracksCutoffKey = "pinnedTracksCutoff"sv;
  static constexpr auto kTracksKey = "tracks"sv;
  friend void           to_json (nlohmann::json &j, const Tracklist &t);
  friend void           from_json (const nlohmann::json &j, Tracklist &t);

private:
  auto &get_registry () const { return registry_; }
  auto &get_registry () { return registry_; }

private:
  utils::IObjectRegistry &registry_;

  /**
   * All tracks that exist.
   *
   * These should always be sorted in the same way they should appear in the
   * GUI and include hidden tracks.
   *
   * Pinned tracks should have lower indices. Ie, the sequence must be:
   * {
   *   pinned track,
   *   pinned track,
   *   pinned track,
   *   track,
   *   track,
   *   track,
   *   ...
   * }
   */
  utils::QObjectUniquePtr<TrackCollection> track_collection_;

  utils::QObjectUniquePtr<TrackRouting> track_routing_;

  utils::QObjectUniquePtr<ChannelSendRouting> channel_send_routing_;

  utils::QObjectUniquePtr<SingletonTracks> singleton_tracks_;

  /**
   * Index starting from which tracks are unpinned.
   *
   * Tracks before this position will be considered as pinned.
   */
  int pinned_tracks_cutoff_ = 0;
};
}
