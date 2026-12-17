// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <functional>
#include <optional>
#include <ranges>
#include <utility>

#include "plugins/plugin_group.h"
#include "structure/tracks/chord_track.h"
#include "structure/tracks/marker_track.h"
#include "structure/tracks/master_track.h"
#include "structure/tracks/plugin_owner_lookup.h"
#include "structure/tracks/singleton_tracks.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_collection.h"

#include <type_safe/strong_typedef.hpp>

namespace zrythm::structure::tracks
{

namespace
{

/** Whether @p group holds the plugin with the UUID @p plugin_id. */
bool
group_holds (const plugins::PluginGroup &group, const QUuid &plugin_id)
{
  const auto plugins = group.get_plugins (false);
  return std::ranges::contains (
    plugins, plugin_id, [] (const plugins::PluginUuidReference &plugin_ref) {
      return type_safe::get (plugin_ref.id ());
    });
}

/**
 * Calls @p visit on each track that may hold plugins: those of @p
 * singleton_tracks and then those of @p tracks, in order. Returns the
 * first result of @p visit that holds a value.
 */
template <typename Visitor>
auto
visit_tracks (
  const SingletonTracks &singleton_tracks,
  const TrackCollection &tracks,
  Visitor                visit) -> decltype (visit (std::declval<Track &> ()))
{
  const std::array<Track *, 3> singleton_candidates{
    singleton_tracks.masterTrack (), singleton_tracks.chordTrack (),
    singleton_tracks.markerTrack ()
  };
  for (auto * track : singleton_candidates)
    {
      if (track == nullptr)
        {
          continue;
        }
      if (auto result = visit (*track))
        {
          return result;
        }
    }
  for (const auto &track_ref : tracks.tracks ())
    {
      if (auto result = visit (*track_ref.get ()))
        {
          return result;
        }
    }
  return std::nullopt;
}

} // namespace

std::optional<PluginOwner>
find_plugin_owner (
  const TrackCollection                                      &tracks,
  const SingletonTracks                                      &singleton_tracks,
  std::optional<std::reference_wrapper<plugins::PluginGroup>> global_rack,
  const QUuid                                                &plugin_id)
{
  const auto owner_in =
    [&plugin_id] (Track &track) -> std::optional<PluginOwner> {
    for (auto * group : track.plugin_groups ())
      {
        if (group_holds (*group, plugin_id))
          {
            return PluginOwner{ .group = *group, .track = std::ref (track) };
          }
      }
    return std::nullopt;
  };
  if (auto owner = visit_tracks (singleton_tracks, tracks, owner_in))
    {
      return owner;
    }
  if (global_rack.has_value () && group_holds (global_rack->get (), plugin_id))
    {
      return PluginOwner{ .group = global_rack->get (), .track = std::nullopt };
    }
  return std::nullopt;
}

PluginOwnerMap
find_all_plugin_owners (
  const TrackCollection                                      &tracks,
  const SingletonTracks                                      &singleton_tracks,
  std::optional<std::reference_wrapper<plugins::PluginGroup>> global_rack)
{
  PluginOwnerMap owners;
  const auto     add_group =
    [&owners] (
      plugins::PluginGroup                        &group,
      std::optional<std::reference_wrapper<Track>> track) {
      for (const auto &plugin_ref : group.get_plugins (false))
        {
          owners.try_emplace (
            type_safe::get (plugin_ref.id ()),
            PluginOwner{ .group = group, .track = track });
        }
    };
  const auto add_track = [&add_group] (Track &track) {
    for (auto * group : track.plugin_groups ())
      {
        add_group (*group, std::ref (track));
      }
  };

  const std::array<Track *, 3> singleton_candidates{
    singleton_tracks.masterTrack (), singleton_tracks.chordTrack (),
    singleton_tracks.markerTrack ()
  };
  for (auto * track : singleton_candidates)
    {
      if (track != nullptr)
        {
          add_track (*track);
        }
    }
  for (const auto &track_ref : tracks.tracks ())
    {
      add_track (*track_ref.get ());
    }
  if (global_rack.has_value ())
    {
      add_group (global_rack->get (), std::nullopt);
    }
  return owners;
}

std::optional<std::reference_wrapper<Track>>
find_track_holding (
  const plugins::PluginGroup &group,
  const TrackCollection      &tracks,
  const SingletonTracks      &singleton_tracks)
{
  const auto holding =
    [&group] (Track &track) -> std::optional<std::reference_wrapper<Track>> {
    return std::ranges::contains (track.plugin_groups (), &group)
             ? std::optional (std::ref (track))
             : std::nullopt;
  };
  return visit_tracks (singleton_tracks, tracks, holding);
}

} // namespace zrythm::structure::tracks
