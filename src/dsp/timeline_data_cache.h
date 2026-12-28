// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "dsp/curve.h"
#include "dsp/midi_event.h"
#include "dsp/rendered_clip.h"
#include "dsp/rendered_clip_reader.h"
#include "dsp/tick_types.h"
#include "utils/units.h"

#include <QObject>

#include <juce_audio_basics/juce_audio_basics.h>

namespace zrythm::dsp
{

/**
 * @brief Base class for timeline data caches.
 *
 * Provides common functionality for all timeline data cache types.
 * This is an abstract base class that defines the interface that
 * all derived cache classes must implement.
 */
class TimelineDataCache : public QObject
{
  Q_OBJECT

public:
  using IntervalType = std::pair<units::sample_t, units::sample_t>;

  /**
   * @brief Returns whether two intervals overlap. Intervals that only touch
   * each other do not overlap.
   */
  [[nodiscard]] static bool
  intervals_overlap (IntervalType a, IntervalType b) noexcept
  {
    return a.second > b.first && a.first < b.second;
  }

  explicit TimelineDataCache (QObject * parent = nullptr) : QObject (parent) { }

  ~TimelineDataCache () override;

  /**
   * @brief Clears all cached data and emits cachedRangesChanged.
   */
  void clear ()
  {
    clear_impl ();
    Q_EMIT cachedRangesChanged (compute_cached_sample_ranges ());
  }

  /**
   * @brief Removes cached data for intervals that truly overlap with the given
   * interval.
   *
   * Adjacent intervals (where one's end equals another's start) are NOT
   * considered overlapping, since cache entries use exclusive-end semantics
   * (end = one past the last sample).
   *
   * @param interval The time interval to remove (in samples).
   *
   * Call finalize_changes() after one or more calls to this method.
   */
  virtual void remove_sequences_matching_interval (IntervalType interval) = 0;

  /**
   * @brief Finalizes changes, prepares cached data for access, and emits
   * cachedRangesChanged.
   *
   * This should be called after all modifications are complete to prepare the
   * cached data for real-time access.
   */
  void finalize_changes ()
  {
    finalize_changes_impl ();
    Q_EMIT cachedRangesChanged (compute_cached_sample_ranges ());
  }

  /**
   * @brief Checks if the cache has any content.
   *
   * @return True if the cache contains any data, false otherwise.
   */
  virtual bool has_content () const = 0;

  /**
   * @brief Emitted when the cache content changes (after finalize_changes or
   * clear).
   *
   * Carries the current list of sample intervals that are cached.
   * Used for debug visualization of cache coverage.
   */
  Q_SIGNAL void cachedRangesChanged (std::vector<IntervalType> ranges) const;

protected:
  /**
   * @brief Validates that the given interval has a positive width (start <
   * end).
   *
   * @throws std::invalid_argument if start >= end.
   */
  static void validate_interval (IntervalType interval)
  {
    if (interval.first >= interval.second)
      {
        throw std::invalid_argument (
          "Interval start must be strictly less than end");
      }
  }

private:
  virtual void clear_impl () = 0;
  virtual void finalize_changes_impl () = 0;

  /**
   * @brief Computes the sample ranges currently cached.
   */
  virtual std::vector<IntervalType> compute_cached_sample_ranges () const = 0;
};

/**
 * @brief MIDI-specific timeline data cache.
 *
 * Holds the rendered MIDI clips of the timeline. The realtime thread reads
 * the clips through the tempo map of each processing cycle.
 */
class MidiTimelineDataCache : public TimelineDataCache
{
public:
  explicit MidiTimelineDataCache (QObject * parent = nullptr)
      : TimelineDataCache (parent)
  {
  }

  /** A rendered MIDI clip on the timeline. */
  struct MidiClipEntry
  {
    /** Start of the clip on the timeline, in samples. */
    units::sample_t start_sample{};
    /** End of the clip on the timeline, in samples. */
    units::sample_t end_sample{};
    /** Timeline tick of the start of the clip. */
    TimelineTick start_tick;
    /** Events of the clip. */
    std::shared_ptr<const RenderedMidiClip> clip;
    /** Note-offs of the notes that sound at @ref end_sample. */
    std::vector<SampleBasedMidiEvent> end_events;
  };

  /**
   * @brief Adds the rendered clip @p clip for the given interval.
   *
   * @param interval The time interval (in samples).
   * @param start_tick Timeline tick of the start of the clip.
   * @param clip The rendered clip.
   * @param end_events Note-offs of the notes that sound at the end of the
   * interval, at the time of the end of the interval.
   * @pre @p clip holds a rendered clip.
   */
  void add_midi_clip (
    IntervalType                            interval,
    TimelineTick                            start_tick,
    std::shared_ptr<const RenderedMidiClip> clip,
    std::vector<SampleBasedMidiEvent>       end_events);

  /**
   * @brief Gets the cached MIDI clips.
   *
   * @return Span of the clip entries, sorted by start position after
   * finalize_changes().
   */
  std::span<const MidiClipEntry> midi_clips () const { return midi_clips_; }

  void remove_sequences_matching_interval (IntervalType interval) override;
  bool has_content () const override;

private:
  void                      clear_impl () override;
  void                      finalize_changes_impl () override;
  std::vector<IntervalType> compute_cached_sample_ranges () const override;

  /** Clip entries for playback. */
  std::vector<MidiClipEntry> midi_clips_;
};

/**
 * @brief Audio-specific timeline data cache.
 *
 * Holds the rendered audio clips of the timeline and the fades that apply
 * when a clip is read.
 */
class AudioTimelineDataCache : public TimelineDataCache
{
public:
  explicit AudioTimelineDataCache (QObject * parent = nullptr)
      : TimelineDataCache (parent)
  {
  }

  /** A rendered audio clip on the timeline. */
  struct AudioClipEntry
  {
    /** Start of the clip on the timeline, in samples. */
    units::sample_t start_sample{};
    /** End of the clip on the timeline, in samples. */
    units::sample_t end_sample{};
    /** Rendered audio of the clip. */
    std::shared_ptr<const RenderedAudioClip> clip;
    /** Fades applied when the clip is read. */
    std::vector<AudioFade> fades;
    /** Identifies the entry in its cache. add_audio_clip() sets it. */
    std::uint64_t id{};
  };

  /**
   * @brief Adds the rendered clip @p clip for the given interval.
   *
   * @param interval The time interval (in samples).
   * @param clip The rendered clip.
   * @param fades Fades applied when the clip is read.
   * @pre @p clip holds a rendered clip.
   * @return The entry that was added.
   */
  AudioClipEntry add_audio_clip (
    IntervalType                             interval,
    std::shared_ptr<const RenderedAudioClip> clip,
    std::vector<AudioFade>                   fades);

  /**
   * @brief Makes the entry that @p earlier identifies play @p clip
   * instead.
   *
   * The entry keeps its interval and its fades.
   *
   * @param earlier An entry that add_audio_clip() returned.
   * @param clip The rendered clip that the entry plays from now on.
   * @pre The cache holds the entry that @p earlier identifies.
   * @pre @p clip holds a rendered clip.
   *
   * Call finalize_changes() after one or more calls to this method.
   */
  void replace_audio_clip (
    const AudioClipEntry                    &earlier,
    std::shared_ptr<const RenderedAudioClip> clip);

  /**
   * @brief Gets the cached audio clips.
   *
   * @return Span of the clip entries, sorted by start position after
   * finalize_changes().
   */
  std::span<const AudioClipEntry> audio_clips () const { return audio_clips_; }

  void remove_sequences_matching_interval (IntervalType interval) override;
  bool has_content () const override;

private:
  void                      clear_impl () override;
  void                      finalize_changes_impl () override;
  std::vector<IntervalType> compute_cached_sample_ranges () const override;

  /** Clip entries for playback. */
  std::vector<AudioClipEntry> audio_clips_;

  /** The id of the next entry that is added. clear() keeps it, so an
   * entry of a cleared cache is never taken for a later one. */
  std::uint64_t next_entry_id_{ 1 };
};

/**
 * @brief Automation-specific timeline data cache.
 *
 * Handles caching of automation sequences with thread-safe access and
 * range-based updates.
 */
class AutomationTimelineDataCache : public TimelineDataCache
{
public:
  explicit AutomationTimelineDataCache (QObject * parent = nullptr)
      : TimelineDataCache (parent)
  {
  }

  /**
   * @brief A constant-tempo sub-segment of an automation curve.
   *
   * Because the tempo is constant within each segment, the sample-space ratio
   * equals the tick-space ratio, so the audio thread can evaluate the curve
   * without accessing the tempo map.
   */
  struct CachedAutomationSegment
  {
    /** Absolute sample positions (for binary search). */
    units::sample_t start_sample;
    units::sample_t end_sample;

    /**
     * @brief Position within the full automation point pair (0 = first
     * point, 1 = second point).
     *
     * For sub-segments split by tempo changes, these span a sub-range of
     * [0, 1]. For flat hold segments, both are 1.0.
     */
    float ratio_start{};
    float ratio_end{};

    /** Values of the two automation points bracketing this segment. */
    float point_a_value{};
    float point_b_value{};

    /** Curve parameters from the automation point that drives this segment. */
    dsp::CurveOptions::Algorithm curve_algo{};
    float                        curve_curviness{};
  };

  /**
   * @brief Automation cache entry for caching.
   *
   * Contains all the information needed to process automation data during
   * playback without accessing the automation objects directly in the
   * real-time thread.
   */
  struct AutomationCacheEntry
  {
    /** Sorted constant-tempo segments covering the clip's span. */
    std::vector<CachedAutomationSegment> segments;

    /** Start position in samples. */
    units::sample_t start_sample;

    /** End position in samples. */
    units::sample_t end_sample;
  };

  /**
   * @brief Adds an automation cache entry for the given interval.
   *
   * @param interval The time interval (in samples).
   * @param entry The automation cache entry (segments + interval).
   */
  void
  add_automation_sequence (IntervalType interval, AutomationCacheEntry &&entry);

  /**
   * @brief Gets the cached automation sequences.
   *
   * @return Reference to the vector of automation cache entries.
   */
  std::span<const AutomationCacheEntry> automation_sequences () const
  {
    return automation_sequences_;
  }

  void remove_sequences_matching_interval (IntervalType interval) override;
  bool has_content () const override;

private:
  void                      clear_impl () override;
  void                      finalize_changes_impl () override;
  std::vector<IntervalType> compute_cached_sample_ranges () const override;
  /**
   * @brief Automation sequences for playback.
   *
   * These are stored in a vector and sorted by start position during
   * finalization for efficient processing.
   */
  std::vector<AutomationCacheEntry> automation_sequences_;
};

} // namespace zrythm::dsp

Q_DECLARE_METATYPE (std::vector<zrythm::dsp::TimelineDataCache::IntervalType>)
