// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <unordered_map>

#include "structure/tracks/track_fwd.h"

#include <QHash>
#include <QUuid>

namespace zrythm::plugins
{
class PluginGroup;
}

namespace zrythm::structure::tracks
{

class TrackCollection;
class SingletonTracks;

/**
 * The group that holds a plugin, and the track that holds the group.
 */
struct PluginOwner
{
  /** The group that holds the plugin. */
  plugins::PluginGroup &group;
  /**
   * The track that holds the group, or no value when the group is the
   * rack of the modulators that belong to no track.
   */
  std::optional<std::reference_wrapper<Track>> track;
};

/**
 * Returns the group that holds the plugin with the UUID @p plugin_id,
 * and the track that holds the group.
 *
 * The groups are those of the tracks of @p singleton_tracks and then
 * those of @p tracks, in order: the MIDI FX, the instruments and the
 * inserts of the channel, then the modulators. @p global_rack is the
 * rack of the modulators that belong to no track, when the session has
 * one.
 *
 * @return No value when no group holds a plugin with that UUID.
 */
[[nodiscard]] std::optional<PluginOwner>
find_plugin_owner (
  const TrackCollection                                      &tracks,
  const SingletonTracks                                      &singleton_tracks,
  std::optional<std::reference_wrapper<plugins::PluginGroup>> global_rack,
  const QUuid                                                &plugin_id);

/** Hash for plugin UUID keys. */
struct PluginOwnerHash
{
  std::size_t operator() (const QUuid &id) const noexcept { return qHash (id); }
};

/** The owner of every plugin, keyed by plugin UUID. */
using PluginOwnerMap = std::unordered_map<QUuid, PluginOwner, PluginOwnerHash>;

/**
 * Returns the group and the track of every plugin held by the groups of
 * the tracks of @p singleton_tracks and @p tracks and by @p global_rack,
 * keyed by plugin UUID.
 */
[[nodiscard]] PluginOwnerMap
find_all_plugin_owners (
  const TrackCollection                                      &tracks,
  const SingletonTracks                                      &singleton_tracks,
  std::optional<std::reference_wrapper<plugins::PluginGroup>> global_rack);

/**
 * Returns the track that holds @p group among the tracks of @p
 * singleton_tracks and then those of @p tracks, or no value when no
 * track holds it.
 */
[[nodiscard]] std::optional<std::reference_wrapper<Track>>
find_track_holding (
  const plugins::PluginGroup &group,
  const TrackCollection      &tracks,
  const SingletonTracks      &singleton_tracks);

} // namespace zrythm::structure::tracks
