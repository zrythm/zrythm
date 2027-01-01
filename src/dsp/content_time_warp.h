// SPDX-FileCopyrightText: © 2026-2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <span>
#include <vector>

#include "dsp/position.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/tick_types.h"
#include "utils/units.h"

#include <QObject>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::dsp
{

/**
 * @brief Maintains the mapping between the playback ticks of a clip and
 * project timeline ticks.
 *
 * Playback ticks count from the clip start marker of the clip, and the
 * length of a clip is a number of them. The content ticks of the children
 * of a clip and of its loop markers count from the data origin of the clip
 * instead. The parameters named "content" of this class hold playback
 * ticks.
 *
 * Warp points store timeline DELTA ticks (offset from clip start), not
 * absolute positions. contentToTimeline() adds clip_position.ticks()
 * to produce absolute timeline positions.
 *
 * Empty warp point list means identity delta (content ticks map 1:1 to
 * timeline delta ticks). This is the default for MIDI clips and audio
 * clips in musical mode ON.
 *
 * contentToTimeline() and contentToTimelineSamples() return ABSOLUTE timeline
 * positions (measured from the timeline origin at 0, not relative to the
 * clip start). contentToTimelineTicksRelative() returns the warp delta only
 * (timeline ticks relative to the clip start).
 *
 * Main-thread only — not real-time safe.
 *
 * @see Clip for an overview of the coordinate spaces of a clip.
 */
class ContentTimeWarp : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  /** How the warp maps the content of a clip to the timeline. */
  enum class Mode
  {
    /** The content follows the project tempo map. */
    Project,
    /** The content plays at its source BPM regardless of the project tempo
     * map. */
    Source,
    /** The content maps through user warp markers. */
    Warped,
  };

  struct WarpPoint
  {
    ContentTick  content_ticks;
    TimelineTick timeline_delta_ticks;
  };

  ContentTimeWarp (
    const TempoMapWrapper   &tempo_map_wrapper,
    const TimelinePosition * clip_position,
    const ContentPosition *  clip_length,
    QObject *                parent = nullptr);
  ~ContentTimeWarp () override = default;

  std::span<const WarpPoint> warpPoints () const { return warp_points_; }

  /** Returns the mode of the warp. */
  [[nodiscard]] Mode mode () const noexcept { return mode_; }

  /**
   * @brief Returns the warp points of the clip up to @p length_ticks of
   * playback.
   *
   * The result is empty when the clip has no position, and in project and
   * source modes when the clip has no source BPM.
   *
   * In project and source modes, the points are the clip start, one at each
   * tempo event inside the range, dense points across linear tempo ramps,
   * and the last one at @p length_ticks. In warped mode, the points are the
   * user markers up to @p length_ticks, the clip start and the last one at
   * @p length_ticks. In warped mode, the clip start is left out when a
   * marker lies at or before it, and the last point is left out when the
   * point before it lies within half a tick of @p length_ticks.
   *
   * With the clip length as @p length_ticks, the result equals warpPoints()
   * when the clip has a length.
   *
   * @note Main-thread only.
   */
  [[nodiscard]] std::vector<WarpPoint>
  warp_points_up_to (ContentTick length_ticks) const;

  /**
   * @brief Convert playback ticks to ABSOLUTE timeline ticks.
   *
   * Returns the position measured from the timeline origin (tick 0), NOT
   * relative to the clip's start. Computed as:
   *   clip_position.ticks() + warp_lookup(content_ticks)
   *
   * Null-safe in Project/Warped modes: if clip_position is null, treats the
   * clip start as tick 0. Source mode requires clip_position to be non-null
   * (see @ref source_content_to_timeline).
   *
   * @note Main-thread only. Traverses @ref warp_points_, which is mutated by
   * @c rebuild() on the main thread — not real-time safe, no synchronization.
   */
  TimelineTick contentToTimeline (ContentTick content) const;

  /**
   * @brief Convert playback ticks to timeline ticks RELATIVE to the clip's
   * start position.
   *
   * Returns only the warp delta (the stretched/compressed offset from the
   * clip start), without adding the clip's absolute position.
   * Used for positioning items inside a clip view.
   */
  Q_INVOKABLE double contentToTimelineTicksRelative (double contentTicks) const;

  /// Strong-typed overload for C++ callers (see the double version above).
  TimelineTick contentToTimelineTicksRelative (ContentTick content) const;

  /**
   * @brief Convert timeline ticks RELATIVE to the clip's start position back
   * to playback ticks.
   *
   * The inverse of @ref contentToTimelineTicksRelative. Given a position
   * expressed as a timeline offset from the clip start (the warp delta),
   * returns the corresponding playback tick of the clip.
   *
   * @note Main-thread only (delegates to @ref timelineToContent).
   */
  Q_INVOKABLE double
  timelineTicksRelativeToContent (double timelineTicksRelative) const;

  /// Strong-typed overload for C++ callers (see the double version above).
  ContentTick
  timelineTicksRelativeToContent (TimelineTick timeline_delta) const;

  /**
   * @brief Convert playback ticks to ABSOLUTE timeline samples.
   *
   * Returns the sample position measured from the timeline origin (sample 0),
   * NOT relative to the clip's start.
   *
   * @note Main-thread only (see @ref contentToTimeline).
   */
  units::sample_t contentToTimelineSamples (ContentTick content) const;

  /**
   * @brief Convert ABSOLUTE timeline ticks to playback ticks.
   *
   * The inverse of @ref contentToTimeline. Given a position on the timeline,
   * returns the corresponding playback tick of the clip.
   *
   * @note Main-thread only (see @ref contentToTimeline).
   */
  ContentTick timelineToContent (TimelineTick timeline) const;

  /// Configures Project mode (identity warp — clip follows project tempo).
  /// When @p source_bpm > 0, identity warp points are generated so that
  /// @ref to_time_warp_map can derive the sample-space stretch mapping.
  /// When @p source_bpm == 0 (e.g. unknown BPM or MIDI clips), the warp
  /// point list stays empty — positioning works but no rendering is possible.
  void configure_as_project (units::bpm_t source_bpm = units::bpm (0.0));
  void configure_as_source (units::bpm_t source_bpm);
  void configure_as_warped (
    units::bpm_t               source_bpm,
    std::span<const WarpPoint> user_markers);

  /**
   * @brief Copies the configuration (mode, source BPM and user markers) from
   * @p other.
   *
   * The warp points are rebuilt from the copied configuration against this
   * warp's own clip position/length and tempo map.
   */
  void copy_configuration_from (const ContentTimeWarp &other);

  /**
   * @brief Returns true if the warp mapping is 1:1 (no timestretch needed).
   *
   * Empty warp points (Project mode) or all-delta-equals-content points
   * mean the clip plays at native speed.
   */
  bool is_identity () const;

Q_SIGNALS:
  void mapChanged ();

private:
  void rebuild ();
  void connect_for_mode ();
  void disconnect_all ();

  // Source-mode exact conversions (bypass warp points for exact results
  // even beyond the current clip length). Both are pure functions of the
  // tempo map, clip_position_, and source BPM.
  //
  // @pre clip_position_ != nullptr — Source mode requires a known clip
  //      start position (asserted).
  TimelineTick source_content_to_timeline (ContentTick content) const;
  ContentTick  source_timeline_to_content (TimelineTick timeline) const;

  const TempoMapWrapper   &tempo_map_wrapper_;
  const TimelinePosition * clip_position_;
  const ContentPosition *  clip_length_;
  units::bpm_t             source_bpm_ = units::bpm (0.0);
  Mode                     mode_ = Mode::Project;
  std::vector<WarpPoint>   user_markers_;
  std::vector<WarpPoint>   warp_points_;

  QMetaObject::Connection tempo_conn_;
  QMetaObject::Connection pos_conn_;
  QMetaObject::Connection len_conn_;
};

/**
 * @brief Piecewise-linear lookup on a span of warp points.
 *
 * Empty span returns content_ticks unchanged (identity).
 * Extrapolation before the first / beyond the last warp point uses the
 * nearest segment's slope.
 */
TimelineTick
warp_lookup (
  std::span<const ContentTimeWarp::WarpPoint> warp_points,
  ContentTick                                 content_ticks);

/**
 * @brief Reverse piecewise-linear lookup: timeline delta → content ticks.
 *
 * The inverse of @ref warp_lookup. Same extrapolation rules.
 */
ContentTick
reverse_warp_lookup (
  std::span<const ContentTimeWarp::WarpPoint> warp_points,
  TimelineTick                                timeline_delta_ticks);

} // namespace zrythm::dsp
