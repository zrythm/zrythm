// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "structure/scenes/clip_launcher.h"
#include "structure/scenes/clip_playback_service.h"
#include "structure/tracks/clip_playback_data_provider.h"
#include "structure/tracks/track_processor.h"

namespace zrythm::structure::scenes
{

ClipPlaybackService::ClipPlaybackService (
  utils::IObjectRegistry        &registry,
  const tracks::TrackCollection &track_collection,
  QObject *                      parent)
    : QObject (parent), registry_ (registry), track_collection_ (track_collection)
{
}

void
ClipPlaybackService::launchClip (
  tracks::Track *                       track,
  ClipSlot *                            clipSlot,
  structure::tracks::ClipQuantizeOption quantize)
{
  if ((track == nullptr) || (clipSlot == nullptr))
    {
      z_warning ("Invalid track or clip slot provided to launchClip");
      return;
    }

  auto * clip = clipSlot->clip ();
  if (clip == nullptr)
    {
      z_warning ("No clip in clip slot");
      return;
    }

  // Schedule the launch with quantization
  scheduleClipLaunch (track, clipSlot, quantize);
}

void
ClipPlaybackService::stopClip (
  tracks::Track *                       track,
  ClipSlot *                            clipSlot,
  structure::tracks::ClipQuantizeOption quantize)
{
  if ((track == nullptr) || (clipSlot == nullptr))
    {
      z_warning ("Invalid track or clip slot provided to stopClip");
      return;
    }

  // Schedule the stop with quantization
  scheduleClipStop (track, clipSlot, quantize);
}

void
ClipPlaybackService::launchScene (
  Scene *                               scene,
  structure::tracks::ClipQuantizeOption quantize)
{
  if (scene == nullptr)
    {
      z_warning ("Invalid scene provided to launchScene");
      return;
    }

  // Get all clip slots in the scene
  auto * clipSlotList = scene->clipSlots ();
  if (clipSlotList == nullptr)
    {
      z_warning ("Scene has no clip slot list");
      return;
    }

  // Launch each clip that has a clip
  for (const auto &track : track_collection_.tracks ())
    {
      auto * clipSlot = clipSlotList->clipSlotForTrack (track.get ());
      if ((clipSlot != nullptr) && (clipSlot->clip () != nullptr))
        {
          launchClip (track.get (), clipSlot, quantize);
        }
    }

  Q_EMIT sceneLaunched (scene);
}

void
ClipPlaybackService::stopScene (
  Scene *                               scene,
  structure::tracks::ClipQuantizeOption quantize)
{
  if (scene == nullptr)
    {
      z_warning ("Invalid scene provided to stopScene");
      return;
    }

  // Get all clip slots in the scene
  auto * clipSlotList = scene->clipSlots ();
  if (clipSlotList == nullptr)
    {
      z_warning ("Scene has no clip slot list");
      return;
    }

  // Stop each playing clip in the scene
  for (const auto &track : track_collection_.tracks ())
    {
      auto * clipSlot = clipSlotList->clipSlotForTrack (track.get ());
      if ((clipSlot != nullptr) && isClipPlaying (clipSlot))
        {
          stopClip (track.get (), clipSlot, quantize);
        }
    }

  Q_EMIT sceneStopped (scene);
}

void
ClipPlaybackService::stopAllClips (
  structure::tracks::ClipQuantizeOption quantize)
{
  // Stop all currently playing clips
  for (const auto &[trackUuid, clipSlot] : playing_clips_)
    {
      auto * track = track_collection_.track_ref_at_id (trackUuid).get ();
      if (track != nullptr)
        {
          stopClip (track, clipSlot, quantize);
        }
    }
}

bool
ClipPlaybackService::isClipPlaying (ClipSlot * clipSlot) const
{
  if (clipSlot == nullptr)
    return false;

  return clipSlot->state () == ClipSlot::ClipState::Playing
         || clipSlot->state () == ClipSlot::ClipState::PlayQueued;
}

double
ClipPlaybackService::getClipPlaybackPosition (ClipSlot * clipSlot) const
{
  if (clipSlot == nullptr)
    return -1.0;

  // Find the track that has this clip slot
  for (const auto &[trackUuid, playingClipSlot] : playing_clips_)
    {
      if (playingClipSlot == clipSlot)
        {
          // Get the track
          auto * track = track_collection_.track_ref_at_id (trackUuid).get ();
          if (track == nullptr)
            return -1.0;

          // Get the track processor
          auto * processor = track->get_track_processor ();
          if (processor == nullptr)
            return -1.0;

          // The position is known once the clip plays
          const auto  launch_id = launch_ids_.find (trackUuid);
          const auto &provider = processor->clip_playback_data_provider ();
          if (
            launch_id == launch_ids_.end ()
            || provider.active_launch_id () != launch_id->second)
            return -1.0;

          return provider.playback_progress ();
        }
    }

  // If we get here, the clip is not playing
  return -1.0;
}

QList<ClipSlot *>
ClipPlaybackService::getPlayingClips () const
{
  QList<ClipSlot *> result;

  for (const auto &[trackUuid, clipSlot] : playing_clips_)
    {
      if (isClipPlaying (clipSlot))
        {
          result.append (clipSlot);
        }
    }

  return result;
}

void
ClipPlaybackService::setTrackToClipLauncherMode (tracks::Track * track)
{
  if (track == nullptr)
    return;

  auto * processor = track->get_track_processor ();
  if (processor == nullptr)
    return;

  // Set the track to clip launcher mode
  track->setClipLauncherMode (true);
}

void
ClipPlaybackService::setTrackToTimelineMode (tracks::Track * track)
{
  if (track == nullptr)
    return;

  auto * processor = track->get_track_processor ();
  if (processor == nullptr)
    return;

  // Cancel any pending clip operations for this track
  cancelPendingClipOperations (track);

  // Set the track to timeline mode
  track->setClipLauncherMode (false);
}

void
ClipPlaybackService::scheduleClipLaunch (
  tracks::Track *                       track,
  ClipSlot *                            clipSlot,
  structure::tracks::ClipQuantizeOption quantize)
{
  if ((track == nullptr) || (clipSlot == nullptr))
    return;

  auto * clip = clipSlot->clip ();
  if (clip == nullptr)
    return;

  // Queue the clip in the provider, which handles quantization. A clip
  // with invalid data is refused there.
  const auto launch_id = [&] {
    if (auto * midi_clip = dynamic_cast<arrangement::MidiClip *> (clip))
      return queueClipLaunch (track, *midi_clip, quantize);
    if (auto * audio_clip = dynamic_cast<arrangement::AudioClip *> (clip))
      return queueClipLaunch (track, *audio_clip, quantize);
    return std::uint64_t{ 0 };
  }();

  // A refused launch changes nothing. The slot keeps the state of the launch
  // that plays or waits on the track.
  if (launch_id == 0)
    return;

  updateClipSlotState (clipSlot, ClipSlot::ClipState::PlayQueued);
  setTrackToClipLauncherMode (track);

  // Track the playing clip
  playing_clips_[track->get_uuid ()] = clipSlot;
  launch_ids_[track->get_uuid ()] = launch_id;

  // Start monitoring for the actual playback state change
  startPlaybackStateMonitor (
    track, clipSlot, ClipSlot::ClipState::Playing, launch_id);

  // Emit signal
  Q_EMIT clipLaunched (track, clipSlot);
}

void
ClipPlaybackService::scheduleClipStop (
  tracks::Track *                       track,
  ClipSlot *                            clipSlot,
  structure::tracks::ClipQuantizeOption quantize)
{
  if ((track == nullptr) || (clipSlot == nullptr))
    return;

  // Update clip slot state to queued
  updateClipSlotState (clipSlot, ClipSlot::ClipState::StopQueued);

  auto * processor = track->get_track_processor ();
  if (processor == nullptr)
    return;

  auto &provider = processor->clip_playback_data_provider ();

  // The stop ends the clip that plays on the track, so the Stopped state
  // is reached once the provider no longer holds that clip. Without a clip
  // that plays, the stop only cancels the launches that wait for their
  // boundary, and the state is reached at the next check.
  const auto active_launch_id = provider.active_launch_id ();
  provider.queue_stop_playback (quantize);
  startPlaybackStateMonitor (
    track, clipSlot, ClipSlot::ClipState::Stopped, active_launch_id);

  // Emit signal
  Q_EMIT clipStopped (track, clipSlot);
}

void
ClipPlaybackService::updateClipSlotState (
  ClipSlot *          clipSlot,
  ClipSlot::ClipState newState)
{
  if (clipSlot == nullptr)
    return;

  clipSlot->setState (newState);
}

void
ClipPlaybackService::startPlaybackStateMonitor (
  tracks::Track *     track,
  ClipSlot *          clipSlot,
  ClipSlot::ClipState targetState,
  std::uint64_t       launchId)
{
  if ((track == nullptr) || (clipSlot == nullptr))
    return;

  // Create a timer to monitor the playback state
  auto timer = utils::make_qobject_unique<QTimer> (this);
  timer->setInterval (16); // Check every frame (approximately 60fps)

  // Connect the timer's timeout signal to our check method
  QObject::connect (
    timer.get (), &QTimer::timeout, this,
    [this, track, clipSlot, targetState, launchId] () {
      auto * processor = track->get_track_processor ();
      if (!processor)
        return;

      // A clip reaches the Playing state when the provider started it. A
      // clip reaches the Stopped state when the provider no longer holds it.
      const auto active_launch_id =
        processor->clip_playback_data_provider ().active_launch_id ();
      const bool reached =
        targetState == ClipSlot::ClipState::Playing
          ? active_launch_id == launchId
          : (launchId == 0 || active_launch_id != launchId);

      if (reached)
        {
          // Stop the timer
          auto it = playback_state_monitors_.find (track->get_uuid ());
          if (it != playback_state_monitors_.end ())
            {
              playback_state_monitors_.erase (it);
            }

          // Update the clip slot state
          updateClipSlotState (clipSlot, targetState);

          // If stopping, remove from playing clips tracking
          if (targetState == ClipSlot::ClipState::Stopped)
            {
              playing_clips_.erase (track->get_uuid ());
              launch_ids_.erase (track->get_uuid ());
            }
        }
    });

  // Start the timer
  timer->start ();

  // Store the timer for later access
  playback_state_monitors_[track->get_uuid ()] =
    std::make_tuple (std::move (timer), clipSlot, targetState);
}

void
ClipPlaybackService::checkPlaybackState ()
{
  // This method can be called periodically to check all timers
  // The actual checking is done by the individual timer callbacks
}

void
ClipPlaybackService::cancelPendingClipOperations (tracks::Track * track)
{
  if (track == nullptr)
    return;

  const auto trackUuid = track->get_uuid ();

  // Check if there's a pending operation for this track
  auto it = playback_state_monitors_.find (trackUuid);
  if (it != playback_state_monitors_.end ())
    {
      // Get the clip slot and target state
      auto   timer = std::move (std::get<0> (it->second));
      auto * clipSlot = std::get<1> (it->second);

      // Stop the timer
      if (timer)
        {
          timer->stop ();
        }

      // Remove the monitor
      playback_state_monitors_.erase (it);

      // Stop the clip of the track
      if (auto * processor = track->get_track_processor (); processor != nullptr)
        {
          processor->clip_playback_data_provider ().queue_stop_playback (
            structure::tracks::ClipQuantizeOption::Immediate);
        }

      // If the clip is in a queued state, set it back to stopped
      if (
        (clipSlot != nullptr)
        && (clipSlot->state () == ClipSlot::ClipState::PlayQueued || clipSlot->state () == ClipSlot::ClipState::StopQueued))
        {
          updateClipSlotState (clipSlot, ClipSlot::ClipState::Stopped);
        }

      // Remove from playing clips tracking if it was there
      playing_clips_.erase (trackUuid);
      launch_ids_.erase (trackUuid);
    }
}

} // namespace zrythm::structure::scenes
