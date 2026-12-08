// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <iterator>

#include "dsp/timebase.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/clip.h"
#include "structure/tracks/track_collection.h"
#include "utils/typed_uuid_reference.h"

#include <QtQmlIntegration/qqmlintegration.h>

#include <nlohmann/json_fwd.hpp>

namespace zrythm::structure::scenes
{

DEFINE_UUID_TYPE (ClipSlotUuid)

class ClipSlot : public utils::UuidIdentifiableObject
{
  Q_OBJECT
  Q_PROPERTY (
    zrythm::structure::arrangement::Clip * clipObject READ clip WRITE setClip
      NOTIFY clipObjectChanged)
  Q_PROPERTY (ClipState state READ state WRITE setState NOTIFY stateChanged)
  QML_ELEMENT
  QML_UNCREATABLE ("")
  QML_EXTENDED_NAMESPACE (zrythm::structure::tracks)

public:
  DEFINE_UUID_IDENTITY (ClipSlotUuid)
  enum class ClipState
  {
    Stopped,
    PlayQueued,
    Playing,
    StopQueued,
  };
  Q_ENUM (ClipState)

  ClipSlot (utils::IObjectRegistry &registry, QObject * parent = nullptr);

  arrangement::Clip * clip () const
  {
    if (clip_ref_.has_value ())
      {
        return qobject_cast<arrangement::Clip *> (clip_ref_->get ());
      }
    return nullptr;
  }
  /// Returns a copy of the current clip reference (nullopt if empty).
  std::optional<arrangement::ArrangerObjectUuidReference> clipReference () const
  {
    return clip_ref_;
  }
  void          setClip (arrangement::Clip * clip);
  Q_SIGNAL void clipObjectChanged (arrangement::Clip * clip);

  // Clip management
  Q_INVOKABLE void clearClip ()
  {
    if (!clip_ref_.has_value ())
      {
        return;
      }

    if (auto * clip = this->clip ())
      {
        if (auto * tp = clip->timebaseProvider ())
          tp->setSource (nullptr);
      }
    clip_ref_.reset ();
    Q_EMIT clipObjectChanged (nullptr);
  }

  ClipState     state () const { return state_.load (); }
  void          setState (ClipState state);
  Q_SIGNAL void stateChanged (ClipState state);

  dsp::TimebaseProvider * timebaseProvider () const
  {
    return timebase_provider_;
  }
  void setTimebaseProvider (dsp::TimebaseProvider * provider)
  {
    timebase_provider_ = provider;
  }

private:
  static constexpr auto kClipIdKey = "clipId"sv;
  friend void           to_json (nlohmann::json &j, const ClipSlot &slot);
  friend void           from_json (const nlohmann::json &j, ClipSlot &slot);

private:
  std::optional<arrangement::ArrangerObjectUuidReference> clip_ref_;
  utils::IObjectRegistry                                 &registry_;
  QPointer<dsp::TimebaseProvider>                         timebase_provider_;
  std::atomic<ClipState> state_{ ClipState::Stopped };
};

using ClipSlotUuidReference = utils::TypedUuidReference<ClipSlot>;

class ClipSlotList : public QAbstractListModel
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  ClipSlotList (
    utils::IObjectRegistry        &registry,
    const tracks::TrackCollection &track_collection,
    QObject *                      parent = nullptr);
  Q_DISABLE_COPY_MOVE (ClipSlotList)

  enum ClipSlotListRoles
  {
    ClipSlotPtrRole = Qt::UserRole + 1,
  };
  Q_ENUM (ClipSlotListRoles)

  // ========================================================================
  // QML Interface
  // ========================================================================

  Q_INVOKABLE ClipSlot * clipSlotForTrack (const tracks::Track * track) const
  {
    return clip_slots_
      .at (track_collection_.get_track_index (track->get_uuid ()))
      .get ();
  }

  QHash<int, QByteArray> roleNames () const override
  {
    QHash<int, QByteArray> roles;
    roles[ClipSlotPtrRole] = "clipSlot";
    return roles;
  }
  int rowCount (const QModelIndex &parent = QModelIndex ()) const override
  {
    if (parent.isValid ())
      return 0;
    return static_cast<int> (clip_slots_.size ());
  }
  QVariant
  data (const QModelIndex &index, int role = Qt::DisplayRole) const override
  {
    const auto index_int = index.row ();
    if (!index.isValid () || index_int >= static_cast<int> (clip_slots_.size ()))
      return {};

    if (role == ClipSlotPtrRole)
      {
        return QVariant::fromValue (clip_slots_.at (index_int).get ());
      }

    return {};
  }

  // ========================================================================

  auto &clip_slots () const { return clip_slots_; }

  /**
   * @brief Returns the track of the clip slot @p slot, or null when
   * @p slot is not one of this list's slots or the track collection
   * holds no track at the position of the slot.
   */
  tracks::Track * track_for_clip_slot (const ClipSlot * slot) const
  {
    const auto it =
      std::ranges::find (clip_slots_, slot, &ClipSlotUuidReference::get);
    if (it == clip_slots_.end ())
      {
        return nullptr;
      }
    const auto index =
      static_cast<size_t> (std::ranges::distance (clip_slots_.begin (), it));
    if (index >= track_collection_.track_count ())
      {
        return nullptr;
      }
    return track_collection_.get_track_at_index (index);
  }

private:
  friend void to_json (nlohmann::json &j, const ClipSlotList &list);
  friend void from_json (const nlohmann::json &j, ClipSlotList &list);

  /**
   * @brief Sets the timebase provider of the slot at @p index to the
   * one of the track at the same index.
   */
  void update_timebase_provider (size_t index);

private:
  // These must be in the order of tracks in the tracklist.
  std::vector<ClipSlotUuidReference> clip_slots_;

  utils::IObjectRegistry        &registry_;
  const tracks::TrackCollection &track_collection_;
};
}
