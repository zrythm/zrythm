// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <stdexcept>
#include <utility>
#include <vector>

#include "dsp/timeline_data_cache.h"

namespace zrythm::dsp
{

// ========== MidiTimelineDataCache Implementation ==========

void
MidiTimelineDataCache::clear_impl ()
{
  midi_clips_.clear ();
}

void
MidiTimelineDataCache::remove_sequences_matching_interval (IntervalType interval)
{
  validate_interval (interval);

  // Strict overlap: adjacent intervals are not considered overlapping.
  std::erase_if (midi_clips_, [&] (const MidiClipEntry &entry) {
    return intervals_overlap (
      { entry.start_sample, entry.end_sample }, interval);
  });
}

void
MidiTimelineDataCache::add_midi_clip (
  IntervalType                            interval,
  TimelineTick                            start_tick,
  std::shared_ptr<const RenderedMidiClip> clip,
  std::vector<SampleBasedMidiEvent>       end_events)
{
  assert (clip != nullptr);

  const auto [start_sample, end_sample] = interval;

  validate_interval (interval);
  for (const auto &event : end_events)
    {
      if (event.time_ < start_sample || event.time_ > end_sample)
        {
          throw std::invalid_argument (
            "The end note-offs lie outside the specified interval");
        }
    }

  midi_clips_.push_back (
    MidiClipEntry{
      .start_sample = start_sample,
      .end_sample = end_sample,
      .start_tick = start_tick,
      .clip = std::move (clip),
      .end_events = std::move (end_events),
    });
}

void
MidiTimelineDataCache::finalize_changes_impl ()
{
  // Sort the clips by start position
  std::ranges::sort (midi_clips_, {}, &MidiClipEntry::start_sample);
}

bool
MidiTimelineDataCache::has_content () const
{
  return !midi_clips_.empty ();
}

std::vector<MidiTimelineDataCache::IntervalType>
MidiTimelineDataCache::compute_cached_sample_ranges () const
{
  return midi_clips_ | std::views::transform ([] (const MidiClipEntry &e) {
           return std::make_pair (e.start_sample, e.end_sample);
         })
         | std::ranges::to<std::vector<IntervalType>> ();
}

// ========== AudioTimelineDataCache Implementation ==========

void
AudioTimelineDataCache::clear_impl ()
{
  audio_clips_.clear ();
}

void
AudioTimelineDataCache::remove_sequences_matching_interval (
  IntervalType interval)
{
  validate_interval (interval);

  // Strict overlap: adjacent intervals are not considered overlapping.
  std::erase_if (audio_clips_, [&] (const AudioClipEntry &entry) {
    return intervals_overlap (
      { entry.start_sample, entry.end_sample }, interval);
  });
}

AudioTimelineDataCache::AudioClipEntry
AudioTimelineDataCache::add_audio_clip (
  IntervalType                             interval,
  std::shared_ptr<const RenderedAudioClip> clip,
  std::vector<AudioFade>                   fades)
{
  assert (clip != nullptr);

  const auto [start_sample, end_sample] = interval;

  validate_interval (interval);

  AudioClipEntry entry{
    .start_sample = start_sample,
    .end_sample = end_sample,
    .clip = std::move (clip),
    .fades = std::move (fades),
    .id = next_entry_id_++,
  };
  audio_clips_.push_back (entry);
  return entry;
}

void
AudioTimelineDataCache::replace_audio_clip (
  const AudioClipEntry                    &earlier,
  std::shared_ptr<const RenderedAudioClip> clip)
{
  assert (clip != nullptr);

  const auto it =
    std::ranges::find (audio_clips_, earlier.id, &AudioClipEntry::id);
  assert (it != audio_clips_.end ());
  if (it == audio_clips_.end ())
    return;

  it->clip = std::move (clip);
}

void
AudioTimelineDataCache::finalize_changes_impl ()
{
  // Sort audio clips by start position for efficient processing
  std::ranges::sort (audio_clips_, {}, [] (const AudioClipEntry &entry) {
    return entry.start_sample;
  });
}

bool
AudioTimelineDataCache::has_content () const
{
  return !audio_clips_.empty ();
}

std::vector<AudioTimelineDataCache::IntervalType>
AudioTimelineDataCache::compute_cached_sample_ranges () const
{
  return audio_clips_ | std::views::transform ([] (const AudioClipEntry &e) {
           return std::make_pair (e.start_sample, e.end_sample);
         })
         | std::ranges::to<std::vector<IntervalType>> ();
}

// ========== AutomationTimelineDataCache Implementation ==========

void
AutomationTimelineDataCache::clear_impl ()
{
  automation_sequences_.clear ();
}

void
AutomationTimelineDataCache::remove_sequences_matching_interval (
  IntervalType interval)
{
  validate_interval (interval);

  // Strict overlap: adjacent intervals are not considered overlapping.
  std::erase_if (automation_sequences_, [&] (const AutomationCacheEntry &entry) {
    return intervals_overlap (
      { entry.start_sample, entry.end_sample }, interval);
  });
}

void
AutomationTimelineDataCache::add_automation_sequence (
  IntervalType           interval,
  AutomationCacheEntry &&entry)
{
  const auto [start_sample, end_sample] = interval;

  validate_interval (interval);

  entry.start_sample = start_sample;
  entry.end_sample = end_sample;

  automation_sequences_.push_back (std::move (entry));
}

void
AutomationTimelineDataCache::finalize_changes_impl ()
{
  // Sort automation sequences by start position for efficient processing
  std::ranges::sort (
    automation_sequences_, {},
    [] (const AutomationCacheEntry &entry) { return entry.start_sample; });
}

bool
AutomationTimelineDataCache::has_content () const
{
  return !automation_sequences_.empty ();
}

std::vector<AutomationTimelineDataCache::IntervalType>
AutomationTimelineDataCache::compute_cached_sample_ranges () const
{
  return automation_sequences_
         | std::views::transform ([] (const AutomationCacheEntry &e) {
             return std::make_pair (e.start_sample, e.end_sample);
           })
         | std::ranges::to<std::vector<IntervalType>> ();
}

TimelineDataCache::~TimelineDataCache () = default;

} // namespace zrythm::dsp
