// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstdint>
#include <optional>
#include <unordered_map>

#include "structure/arrangement/arranger_object_all.h"
#include "structure/scenes/clip_slot.h"
#include "structure/scenes/scene.h"
#include "structure/tracks/clip_playback_data_provider.h"
#include "structure/tracks/track_collection.h"

#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::structure::scenes
{

/**
 * @brief Service for managing clip playback operations.
 *
 * This service handles launching and stopping clips with proper quantization,
 * managing track processor states, and coordinating between the UI and audio
 * engine.
 */
class ClipPlaybackService : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  explicit ClipPlaybackService (
    utils::IObjectRegistry        &registry,
    const tracks::TrackCollection &track_collection,
    QObject *                      parent = nullptr);

  // ========================================================================
  // Clip Operations
  // ========================================================================

  /**
   * @brief Launch a clip with quantization.
   *
   * @param track The track to play the clip on
   * @param clipSlot The clip slot containing the clip to launch
   * @param quantize Quantization option for timing
   */
  Q_INVOKABLE void launchClip (
    tracks::Track *                       track,
    ClipSlot *                            clipSlot,
    structure::tracks::ClipQuantizeOption quantize =
      structure::tracks::ClipQuantizeOption::NextBar);

  /**
   * @brief Stop a clip with quantization.
   *
   * @param track The track containing the playing clip
   * @param clipSlot The clip slot to stop
   * @param quantize Quantization option for timing
   */
  Q_INVOKABLE void stopClip (
    tracks::Track *                       track,
    ClipSlot *                            clipSlot,
    structure::tracks::ClipQuantizeOption quantize =
      structure::tracks::ClipQuantizeOption::NextBar);

  /**
   * @brief Launch all clips in a scene.
   *
   * @param scene The scene to launch
   * @param quantize Quantization option for timing
   */
  Q_INVOKABLE void launchScene (
    Scene *                               scene,
    structure::tracks::ClipQuantizeOption quantize =
      structure::tracks::ClipQuantizeOption::NextBar);

  /**
   * @brief Stop all clips in a scene.
   *
   * @param scene The scene to stop
   * @param quantize Quantization option for timing
   */
  Q_INVOKABLE void stopScene (
    Scene *                               scene,
    structure::tracks::ClipQuantizeOption quantize =
      structure::tracks::ClipQuantizeOption::NextBar);

  /**
   * @brief Stop all playing clips across all tracks.
   *
   * @param quantize Quantization option for timing
   */
  Q_INVOKABLE void stopAllClips (
    structure::tracks::ClipQuantizeOption quantize =
      structure::tracks::ClipQuantizeOption::NextBar);

  // ========================================================================
  // State Queries
  // ========================================================================

  /**
   * @brief Check if a clip is currently playing.
   *
   * @param clipSlot The clip slot to check
   * @return true if the clip is playing
   */
  Q_INVOKABLE bool isClipPlaying (ClipSlot * clipSlot) const;

  /**
   * @brief Get how far a playing clip is through its current pass.
   *
   * The pass is the loop pass once the clip loops.
   *
   * @param clipSlot The clip slot to get the position for
   * @return The progress from 0.0 at the start of the pass to 1.0 at its end,
   * or -1 if the clip is not playing
   */
  Q_INVOKABLE double getClipPlaybackPosition (ClipSlot * clipSlot) const;

  /**
   * @brief Get all currently playing clips.
   *
   * @return List of playing clip slots
   */
  Q_INVOKABLE QList<ClipSlot *> getPlayingClips () const;

  // ========================================================================
  // Track Playback Mode Management
  // ========================================================================

  /**
   * @brief Set a track to use clip launcher mode.
   *
   * @param track The track to configure
   */
  void setTrackToClipLauncherMode (tracks::Track * track);

  /**
   * @brief Set a track to use timeline mode.
   *
   * @param track The track to configure
   */
  Q_INVOKABLE void setTrackToTimelineMode (tracks::Track * track);

  /**
   * @brief Stops the clip of @p track at once and ends the wait for a state
   * of its slot.
   *
   * The provider of the track receives a stop request that takes effect at
   * once. A slot of the track that waits to play or to stop shows Stopped.
   *
   * @param track The track whose clip is stopped.
   */
  void cancelPendingClipOperations (tracks::Track * track);

Q_SIGNALS:
  /**
   * @brief Emitted when a clip is launched.
   */
  void clipLaunched (tracks::Track * track, ClipSlot * clipSlot);

  /**
   * @brief Emitted when a clip is stopped.
   */
  void clipStopped (tracks::Track * track, ClipSlot * clipSlot);

  /**
   * @brief Emitted when a scene is launched.
   */
  void sceneLaunched (Scene * scene);

  /**
   * @brief Emitted when a scene is stopped.
   */
  void sceneStopped (Scene * scene);

private:
  // ========================================================================
  // Internal Implementation
  // ========================================================================

  /**
   * @brief Schedule a clip launch at the appropriate quantized position.
   */
  void scheduleClipLaunch (
    tracks::Track *                       track,
    ClipSlot *                            clipSlot,
    structure::tracks::ClipQuantizeOption quantize);

  /**
   * @brief Schedule a clip stop at the appropriate quantized position.
   */
  void scheduleClipStop (
    tracks::Track *                       track,
    ClipSlot *                            clipSlot,
    structure::tracks::ClipQuantizeOption quantize);

  /**
   * @brief Queue the launch of @p clip on @p track.
   *
   * @return The launch id, or 0 when the clip was refused.
   */
  template <arrangement::ClipObject ClipT>
  std::uint64_t queueClipLaunch (
    tracks::Track *                       track,
    const ClipT                          &clip,
    structure::tracks::ClipQuantizeOption quantize)
  {
    if (track == nullptr)
      return 0;

    auto * processor = track->get_track_processor ();
    if (processor == nullptr)
      return 0;

    const tracks::ClipPlaybackDataProvider::LaunchOptions launch_options{
      .quantize = quantize, .aligned_timeline_start = std::nullopt
    };
    if constexpr (std::is_same_v<ClipT, arrangement::MidiClip>)
      {
        return processor->clip_playback_data_provider ().launch_midi_clip (
          clip, launch_options);
      }
    else if constexpr (std::is_same_v<ClipT, arrangement::AudioClip>)
      {
        return processor->clip_playback_data_provider ().launch_audio_clip (
          clip, launch_options);
      }
    else
      {
        return 0;
      }
  }

  /**
   * @brief Update clip slot state and emit appropriate signals.
   */
  void updateClipSlotState (ClipSlot * clipSlot, ClipSlot::ClipState newState);

  /**
   * @brief Starts a timer that sets @p clipSlot to @p targetState once the
   * clip playback provider of @p track reached that state.
   *
   * A clip reaches the Playing state when the provider of @p track started
   * it. A clip reaches the Stopped state when the provider no longer holds
   * it, and at the first check of the timer when @p launchId is 0.
   *
   * @param launchId For Playing, the launch id of the clip of @p clipSlot.
   * For Stopped, the launch id of the clip that plays on @p track, or 0
   * when no clip plays there.
   */
  void startPlaybackStateMonitor (
    tracks::Track *     track,
    ClipSlot *          clipSlot,
    ClipSlot::ClipState targetState,
    std::uint64_t       launchId);

  /**
   * @brief Check if the track processor has reached the target state.
   */
  void checkPlaybackState ();

private:
  utils::IObjectRegistry        &registry_;
  const tracks::TrackCollection &track_collection_;

  /**
   * @brief Track of currently playing clips by track UUID.
   */
  std::unordered_map<tracks::Track::Uuid, ClipSlot *> playing_clips_;

  /**
   * @brief Launch id of the queued or playing clip of each track.
   */
  std::unordered_map<tracks::Track::Uuid, std::uint64_t> launch_ids_;

  /**
   * @brief Timers for monitoring playback state changes.
   */
  std::unordered_map<
    tracks::Track::Uuid,
    std::tuple<utils::QObjectUniquePtr<QTimer>, ClipSlot *, ClipSlot::ClipState>>
    playback_state_monitors_;
};

}
