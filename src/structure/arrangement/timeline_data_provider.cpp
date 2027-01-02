// SPDX-FileCopyrightText: © 2025-2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <cmath>
#include <exception>
#include <expected>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "dsp/curve.h"
#include "dsp/midi_event.h"
#include "dsp/rendered_clip.h"
#include "dsp/rendered_clip_reader.h"
#include "dsp/tempo_map.h"
#include "dsp/tick_types.h"
#include "dsp/timeline_data_cache.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/audio_render_worker.h"
#include "structure/arrangement/automation_clip.h"
#include "structure/arrangement/clip.h"
#include "structure/arrangement/clip_renderer.h"
#include "structure/arrangement/timeline_data_provider.h"
#include "utils/exceptions.h"
#include "utils/expandable_tick_range.h"
#include "utils/logger.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QScopeGuard>

namespace zrythm::structure::arrangement
{

// ========== MidiTimelineDataProvider Implementation ==========

namespace
{

/** Renders @p clip and adds it to @p cache. */
template <typename ClipT>
void
add_midi_clip_to_cache (
  dsp::MidiTimelineDataCache &cache,
  const ClipT                &clip,
  const dsp::TempoMap        &tempo_map)
{
  try
    {
      const auto rendered =
        ClipRenderer::render_midi (clip, ClipRenderMode::Timeline);
      if (!rendered.has_value ())
        {
          z_warning (
            "Cannot cache the MIDI clip {}: {}", clip.get_uuid (),
            to_string (rendered.error ()));
          return;
        }

      const auto start_tick = clip.position ()->asTick ();
      const auto [start_sample, end_sample] =
        TimelineDataProvider::get_cache_interval (clip, tempo_map);

      // The note-offs of the notes that sound at the end of the clip.
      const auto clip_end =
        dsp::TimelineTick{ units::ticks (clip.timelineLengthTicks ()) };
      auto end_events =
        dsp::get_note_offs_at (**rendered, clip_end)
        | std::views::transform (
          [end_sample] (const dsp::TickBasedMidiEvent &event) {
            const auto data = event.data ();
            return dsp::midi_event::make_note_off_with_default_velocity (
              static_cast<midi_byte_t> (data[0] & 0x0F), data[1], end_sample);
          })
        | std::ranges::to<std::vector> ();

      cache.add_midi_clip (
        { start_sample, end_sample }, start_tick, *rendered,
        std::move (end_events));
    }
  catch (const std::exception &error)
    {
      z_warning (
        "Cannot cache the MIDI clip {}: {}", clip.get_uuid (), error.what ());
    }
}

} // namespace

void
MidiTimelineDataProvider::set_midi_clips (
  std::span<const dsp::MidiTimelineDataCache::MidiClipEntry> clips)
{
  decltype (active_midi_clips_)::ScopedAccess<farbot::ThreadType::nonRealtime>
    rt_clips{ active_midi_clips_ };
  rt_clips->assign (clips.begin (), clips.end ());
}

void
MidiTimelineDataProvider::clear_all_caches ()
{
  midi_cache_->clear ();
  decltype (active_midi_clips_)::ScopedAccess<farbot::ThreadType::nonRealtime>
    rt_clips{ active_midi_clips_ };
  rt_clips->clear ();
}

void
MidiTimelineDataProvider::remove_sequences_matching_interval_from_all_caches (
  IntervalType interval)
{
  midi_cache_->remove_sequences_matching_interval (interval);
}

void
MidiTimelineDataProvider::cache_midi_clip (
  const arrangement::MidiClip &clip,
  const dsp::TempoMap         &tempo_map)
{
  add_midi_clip_to_cache (*midi_cache_, clip, tempo_map);
}

void
MidiTimelineDataProvider::cache_midi_clip (
  const arrangement::ChordClip &clip,
  const dsp::TempoMap          &tempo_map)
{
  add_midi_clip_to_cache (*midi_cache_, clip, tempo_map);
}

void
MidiTimelineDataProvider::process_midi_events (
  const dsp::graph::ProcessBlockInfo &time_nfo,
  const dsp::TempoMap                &tempo_map,
  dsp::ITransport::PlayState          transport_state,
  dsp::MidiEventBuffer               &output_buffer) noexcept
{
  const bool transport_rolling =
    transport_state == dsp::ITransport::PlayState::Rolling;
  const auto current_transport_position = time_nfo.transport_position_;

  // Check for transport position jump (seek, loop, etc.)
  const bool transport_position_jumped =
    (next_expected_transport_position_ != units::samples (0))
    && (current_transport_position != next_expected_transport_position_);

  // Check for transport state change (rolling -> stopped)
  const bool transport_stopped_rolling =
    last_seen_transport_state_ == dsp::ITransport::PlayState::Rolling
    && !transport_rolling;

  // Release the notes at a stop or a jump once a note-on was added since
  // the notes were released last.
  if (
    midi_notes_may_be_on_
    && (transport_stopped_rolling || (transport_rolling && transport_position_jumped)))
    {
      for (const auto channel : std::views::iota (0, 16))
        {
          const auto ev = dsp::midi_event::make_all_notes_off (
            static_cast<midi_byte_t> (channel), time_nfo.buffer_offset_);
          output_buffer.push_back (ev.time_, ev.data ());
        }
      midi_notes_may_be_on_ = false;
    }

  // Only process MIDI events if transport is rolling
  if (transport_rolling)
    {
      const auto block = dsp::ReadBlock::from (time_nfo);
      decltype (active_midi_clips_)::ScopedAccess<farbot::ThreadType::realtime>
        midi_clips{ active_midi_clips_ };
      for (const auto &entry : *midi_clips)
        {
          if (entry.end_sample <= block.start || entry.start_sample >= block.end)
            continue;
          const auto from = max (block.start, entry.start_sample);
          const auto to = min (block.end, entry.end_sample);
          if (to <= from)
            continue;
          const auto emitted_note_on = dsp::read_midi_range (
            *entry.clip, entry.start_tick, tempo_map,
            dsp::ReadRange{ .from = from, .to = to, .end = entry.end_sample },
            block, output_buffer);
          midi_notes_may_be_on_ = midi_notes_may_be_on_ || emitted_note_on;
          // The note-offs of the notes that sound at the end of the clip
          // play in the last block that holds the clip. When the end of the
          // clip is the first sample of the next block, they play at the
          // last sample of this block.
          if (entry.end_sample > block.start && entry.end_sample <= block.end)
            {
              const auto timestamp = block.get_timestamp_at (entry.end_sample);
              for (const auto &event : entry.end_events)
                output_buffer.push_back (timestamp, event.data ());
            }
        }
    }

  // Update tracking for next time
  next_expected_transport_position_ =
    current_transport_position + time_nfo.nframes_;
  last_seen_transport_state_ = transport_state;
}

// ========== AudioTimelineDataProvider Implementation ==========

namespace
{

/** Returns whether finishing @p prepared stretches audio. */
bool
is_stretched (const PreparedAudioRender &prepared)
{
  return std::ranges::any_of (
    prepared.sources, &PreparedAudioRender::Source::needs_stretch);
}

/**
 * @brief Returns whether @p inputs describe a render of a clip that plays
 * its source once, as ClipRenderer::plays_the_source_once() describes it.
 */
bool
renders_the_source_once (const AudioRenderInputs &inputs)
{
  return !inputs.looping && inputs.clip_start == dsp::ContentTick{}
         && inputs.transform_entries.empty () && inputs.sources.size () == 1
         && inputs.sources.front ().position == dsp::ContentTick{}
         && !inputs.sources.front ().needs_stretch
         && inputs.loop_end - inputs.clip_start >= inputs.render_end;
}

/**
 * @brief Returns whether @p now and @p earlier differ only in the length
 * of the render and in the frames of the source that the render read.
 *
 * Both must describe a clip that plays its source once (see
 * renders_the_source_once()).
 */
bool
differs_only_by_growth (
  const AudioRenderInputs &earlier,
  const AudioRenderInputs &now)
{
  return earlier.algorithm == now.algorithm && earlier.window == now.window
         && earlier.sample_rate == now.sample_rate && earlier.gain == now.gain
         && earlier.sources.size () == now.sources.size ()
         && std::ranges::equal (
           earlier.sources, now.sources,
           [] (
             const AudioRenderInputs::Source &before,
             const AudioRenderInputs::Source &after) {
             return before.source_id == after.source_id
                    && before.position == after.position
                    && before.needs_stretch == after.needs_stretch;
           });
}

} // namespace

void
AudioTimelineDataProvider::set_audio_clips (
  std::span<const dsp::AudioTimelineDataCache::AudioClipEntry> clips)
{
  decltype (active_audio_clips_)::ScopedAccess<farbot::ThreadType::nonRealtime>
    rt_clips{ active_audio_clips_ };
  rt_clips->assign (clips.begin (), clips.end ());
}

void
AudioTimelineDataProvider::clear_all_caches ()
{
  audio_cache_->clear ();
  for (const auto &record : records_)
    {
      std::erase_if (record->displayed, [] (const Record::DisplayedClip &shown) {
        return shown.clip == nullptr || shown.display == nullptr;
      });
      record->entries.clear ();
      record->waiting.clear ();
    }
  // Each record without a waveform display ends. Erasing it destroys its
  // ticket, which withdraws its job.
  std::erase_if (records_, [] (const auto &record) {
    return record->displayed.empty ();
  });
  decltype (active_audio_clips_)::ScopedAccess<farbot::ThreadType::nonRealtime>
    rt_clips{ active_audio_clips_ };
  rt_clips->clear ();
}

void
AudioTimelineDataProvider::cache_audio_clips (
  const dsp::TempoMap               &tempo_map,
  std::span<const AudioClip * const> audio_clips,
  utils::ExpandableTickRange         affected_range)
{
  // A render that ends inside this request changes the cache only. This
  // request publishes the cache when it ends.
  caching_ = true;
  const auto stop_caching = qScopeGuard ([this] { caching_ = false; });

  // The records forget the failed renders of earlier requests, so a
  // record is rendered again when this request plans its inputs.
  for (const auto &record : records_)
    {
      record->failure.reset ();
    }

  const auto sample_interval = get_sample_interval (tempo_map, affected_range);
  const auto lies_in_range = [&] (const AudioClip &clip) {
    return affected_range.is_full_content ()
           || dsp::TimelineDataCache::intervals_overlap (
             get_cache_interval (clip, tempo_map), sample_interval);
  };

  // The clips of the range that play, the inputs of their renders, and
  // the render each of them plays now.
  struct PlannedClip
  {
    const AudioClip *                             clip;
    AudioRenderInputs                             inputs;
    std::shared_ptr<const dsp::RenderedAudioClip> earlier_render;
  };
  std::vector<PlannedClip> planned_clips;
  for (const auto * clip : audio_clips)
    {
      if (clip->mute ()->muted () || !lies_in_range (*clip))
        continue;
      auto inputs =
        ClipRenderer::plan_audio_render (*clip, ClipRenderMode::Timeline);
      if (!inputs.has_value ())
        {
          z_warning (
            "Cannot render the audio clip {}: {}", clip->get_uuid (),
            to_string (inputs.error ()));
          continue;
        }
      planned_clips.push_back (
        { .clip = clip,
          .inputs = std::move (*inputs),
          .earlier_render = find_render_of_clip (*clip) });
    }

  // The entries of the range leave the cache and the records.
  remove_entries_overlapping (sample_interval);

  for (const auto &planned : planned_clips)
    {
      const auto &clip = *planned.clip;
      auto        record = find_record (planned.inputs);
      if (record == nullptr)
        {
          record =
            records_.emplace_back (std::make_shared<Record> (planned.inputs));
        }

      if (record->failure.has_value ())
        {
          // The clip shares a render that failed in this request, so it
          // is not rendered again in this request.
          z_warning (
            "Cannot render the audio clip {}: {}", clip.get_uuid (),
            *record->failure);
        }
      else if (
        record->rendered == nullptr && !record->job_out
        && record->waiting.empty ())
        {
          start_render (record, clip);
        }

      if (record->rendered != nullptr)
        {
          add_entry_of_clip (*record, clip, record->rendered);
          continue;
        }

      // A clip whose render is being made waits for it and plays its
      // earlier render until then. A clip whose render failed keeps the
      // render it plays.
      if (record->job_out)
        {
          record->waiting.push_back (planned.clip);
        }
      if (planned.earlier_render != nullptr)
        {
          add_entry_of_clip (*record, clip, planned.earlier_render);
        }
    }

  // The request ends the records that have nothing left to do.
  end_records_without_work ();

  publish_audio_cache ();
}

void
AudioTimelineDataProvider::start_render (
  const std::shared_ptr<Record> &record,
  const AudioClip               &clip)
{
  // Logs @p reason for the clip and holds it as the failure of the
  // record.
  const auto fail = [&] (const utils::Utf8String &reason) {
    z_warning ("Cannot render the audio clip {}: {}", clip.get_uuid (), reason);
    record->failure = reason;
  };
  // Reads the sources of the clip. The result holds the reason when the
  // sources cannot be read.
  auto prepared =
    [&] () -> std::expected<PreparedAudioRender, utils::Utf8String> {
    try
      {
        auto result = ClipRenderer::prepare_audio_render (clip, record->inputs);
        if (!result.has_value ())
          {
            return std::unexpected (
              utils::Utf8String::from_utf8_encoded_string (
                to_string (result.error ())));
          }
        return std::move (*result);
      }
    catch (const std::exception &error)
      {
        return std::unexpected (
          utils::Utf8String::from_utf8_encoded_string (
            utils::format_exception (error)));
      }
  }();
  if (!prepared.has_value ())
    {
      fail (prepared.error ());
      return;
    }

  if (!is_stretched (*prepared))
    {
      try
        {
          record->rendered =
            ClipRenderer::finish_audio_render (std::move (*prepared));
          notify_displays (*record);
        }
      catch (const std::exception &error)
        {
          fail (
            utils::Utf8String::from_utf8_encoded_string (
              utils::format_exception (error)));
        }
      return;
    }

  // The record has a job out from here on. A worker that ends the job
  // inside submit() makes call_when_render_ended() run before submit()
  // returns.
  record->job_out = true;
  // The submission failed without ending the job, so the record holds
  // no job then.
  const auto fail_submission = [&] (const utils::Utf8String &reason) {
    if (record->job_out)
      {
        record->job_out = false;
        record->ticket.reset ();
        fail (reason);
      }
  };
  try
    {
      record->ticket = worker_->submit (
        this,
        [prepared_render = std::move (*prepared)] () mutable {
          return ClipRenderer::finish_audio_render (std::move (prepared_render));
        },
        [this, weak_record = std::weak_ptr (record),
         starter = clip.get_uuid ()] (AudioRenderResult result) {
          call_when_render_ended (weak_record, starter, std::move (result));
        });
    }
  catch (const std::exception &error)
    {
      fail_submission (
        utils::Utf8String::from_utf8_encoded_string (
          utils::format_exception (error)));
    }
  catch (...)
    {
      fail_submission (
        utils::Utf8String::from_utf8_encoded_string (
          "the submission failed with an exception that carries no message"));
    }
}

std::shared_ptr<const dsp::RenderedAudioClip>
AudioTimelineDataProvider::request_render_of_clip (
  const AudioClip &clip,
  const QObject   &display)
{
  auto inputs = ClipRenderer::plan_audio_render (clip, ClipRenderMode::Timeline);
  if (!inputs.has_value ())
    {
      z_warning (
        "Cannot render the audio clip {}: {}", clip.get_uuid (),
        to_string (inputs.error ()));
      return nullptr;
    }
  return show_render_of_clip (clip, std::move (*inputs), std::nullopt, display);
}

std::shared_ptr<const dsp::RenderedAudioClip>
AudioTimelineDataProvider::request_render_of_clip_from_source_frame (
  const AudioClip &clip,
  units::sample_t  first_new_frame,
  const QObject   &display)
{
  assert (first_new_frame >= units::samples (0));
  auto inputs = ClipRenderer::plan_audio_render (clip, ClipRenderMode::Timeline);
  if (!inputs.has_value ())
    {
      z_warning (
        "Cannot render the audio clip {}: {}", clip.get_uuid (),
        to_string (inputs.error ()));
      return nullptr;
    }
  return show_render_of_clip (
    clip, std::move (*inputs), first_new_frame, display);
}

std::shared_ptr<const dsp::RenderedAudioClip>
AudioTimelineDataProvider::show_render_of_clip (
  const AudioClip               &clip,
  AudioRenderInputs              inputs,
  std::optional<units::sample_t> first_new_frame,
  const QObject                 &display)
{
  // A record holds the render of the inputs already, or makes it.
  if (const auto record = find_record (inputs); record != nullptr)
    {
      set_display_of_clip (*record, clip, display);
      // Each display request is a new attempt after a failed render.
      record->failure.reset ();
      if (record->rendered == nullptr && !record->job_out)
        {
          start_render (record, clip);
        }
      end_records_without_work ();
      return record->rendered;
    }

  // A render of an earlier set of inputs is extended when the clip plays
  // its source once and the inputs differ only by growth. Extending the
  // length of the clip keeps the whole earlier render, so the frames of
  // the source must not change then.
  const auto earlier = find_record_displaying (clip, display);
  const bool source_unchanged =
    first_new_frame.has_value ()
    || (earlier != nullptr
        && earlier->inputs.sources.front ().frames
             == inputs.sources.front ().frames
        && earlier->inputs.sources.front ().content_version
             == inputs.sources.front ().content_version);
  if (
    earlier != nullptr && earlier->rendered != nullptr
    && renders_the_source_once (earlier->inputs)
    && renders_the_source_once (inputs)
    && differs_only_by_growth (earlier->inputs, inputs) && source_unchanged)
    {
      auto extended =
        first_new_frame.has_value ()
          ? ClipRenderer::render_audio_from_source_frame (
              clip, *earlier->rendered, *first_new_frame)
          : ClipRenderer::extend_audio_render (clip, *earlier->rendered);
      if (!extended.has_value ())
        {
          z_warning (
            "Cannot render the audio clip {}: {}", clip.get_uuid (),
            to_string (extended.error ()));
          return nullptr;
        }
      earlier->inputs = std::move (inputs);
      earlier->rendered = std::move (*extended);
      const bool changed = update_entry_renders (*earlier);
      if (changed && !caching_)
        {
          publish_audio_cache ();
        }
      notify_displays (*earlier);
      return earlier->rendered;
    }

  auto record = std::make_shared<Record> (std::move (inputs));
  records_.push_back (record);
  set_display_of_clip (*record, clip, display);
  start_render (record, clip);
  end_records_without_work ();
  return record->rendered;
}

std::shared_ptr<const dsp::RenderedAudioClip>
AudioTimelineDataProvider::render_of_clip (
  const AudioClip &clip,
  const QObject   &display) const
{
  const auto record = find_record_displaying (clip, display);
  return record != nullptr ? record->rendered : nullptr;
}

void
AudioTimelineDataProvider::end_display_of_clip (
  const AudioClip &clip,
  const QObject   &display)
{
  for (const auto &record : records_)
    {
      std::erase_if (
        record->displayed,
        [&clip, &display] (const Record::DisplayedClip &shown) {
          return shown.clip == nullptr || shown.display == nullptr
                 || (shown.clip.data () == &clip && shown.display.data () == &display);
        });
    }
  end_records_without_work ();
}

void
AudioTimelineDataProvider::call_when_render_ended (
  const std::weak_ptr<Record> &pending_record,
  const ArrangerObject::Uuid  &starter,
  AudioRenderResult            result)
{
  const auto record = pending_record.lock ();
  // The record is gone, so no clip waits for this render.
  if (record == nullptr)
    {
      return;
    }
  record->job_out = false;

  // Whether the cache holds a new or changed entry after this call.
  bool changed = false;
  if (!result.has_value ())
    {
      record->failure = result.error ();
      // The clip that started the render waits for it only when the job
      // ended after submit() returned.
      z_warning (
        "Cannot render the audio clip {}: {}", starter, result.error ());
      for (const auto &clip : record->waiting)
        {
          if (clip != nullptr && clip->get_uuid () != starter)
            {
              z_warning (
                "Cannot render the audio clip {}: {}", clip->get_uuid (),
                result.error ());
            }
        }
    }
  else
    {
      record->rendered = std::move (*result);
      changed = update_entry_renders (*record);
      // A clip that had no earlier render gets its entry now.
      for (const auto &clip : record->waiting)
        {
          if (clip == nullptr || clip->mute ()->muted ())
            continue;
          const auto has_entry = std::ranges::any_of (
            record->entries, [&] (const Record::OwnedEntry &owned) {
              return owned.clip.data () == clip.data ();
            });
          if (!has_entry)
            {
              const auto added =
                add_entry_of_clip (*record, *clip, record->rendered);
              changed = added || changed;
            }
        }
    }
  // The clips of the record no longer wait for the render.
  record->waiting.clear ();

  // A cache request in progress publishes the cache when it ends. It
  // adds the entries of its clips to the records, so the records that
  // have nothing left to do end when it ends.
  if (!caching_)
    {
      end_records_without_work ();
      if (changed)
        {
          publish_audio_cache ();
        }
    }
  notify_displays (*record);
}

std::shared_ptr<AudioTimelineDataProvider::Record>
AudioTimelineDataProvider::find_record (const AudioRenderInputs &inputs) const
{
  const auto it = std::ranges::find (records_, inputs, &Record::inputs);
  return it != records_.end () ? *it : nullptr;
}

std::shared_ptr<AudioTimelineDataProvider::Record>
AudioTimelineDataProvider::find_record_displaying (
  const AudioClip &clip,
  const QObject   &display) const
{
  for (const auto &record : records_)
    {
      const auto found = std::ranges::find_if (
        record->displayed,
        [&clip, &display] (const Record::DisplayedClip &shown) {
          return shown.clip.data () == &clip && shown.display.data () == &display;
        });
      if (found != record->displayed.end ())
        {
          return record;
        }
    }
  return nullptr;
}

void
AudioTimelineDataProvider::set_display_of_clip (
  Record          &target,
  const AudioClip &clip,
  const QObject   &display)
{
  for (const auto &record : records_)
    {
      std::erase_if (
        record->displayed,
        [&clip, &display] (const Record::DisplayedClip &shown) {
          return shown.clip == nullptr || shown.display == nullptr
                 || (shown.clip.data () == &clip && shown.display.data () == &display);
        });
    }
  target.displayed.push_back (
    Record::DisplayedClip{ .clip = &clip, .display = &display });
}

void
AudioTimelineDataProvider::notify_displays (const Record &record)
{
  const auto                     displayed = record.displayed;
  std::vector<const AudioClip *> clips;
  for (const auto &shown : displayed)
    {
      if (shown.clip == nullptr || shown.display == nullptr)
        continue;
      const auto * clip = shown.clip.data ();
      if (std::ranges::find (clips, clip) == clips.end ())
        {
          clips.push_back (clip);
        }
    }
  for (const auto * clip : clips)
    {
      Q_EMIT renderOfClipEnded (clip);
    }
}

bool
AudioTimelineDataProvider::update_entry_renders (Record &record)
{
  for (auto &owned : record.entries)
    {
      audio_cache_->replace_audio_clip (owned.entry, record.rendered);
      owned.entry.clip = record.rendered;
    }
  return !record.entries.empty ();
}

void
AudioTimelineDataProvider::publish_audio_cache ()
{
  audio_cache_->finalize_changes ();
  set_audio_clips (audio_cache_->audio_clips ());
}

std::shared_ptr<const dsp::RenderedAudioClip>
AudioTimelineDataProvider::find_render_of_clip (const AudioClip &clip) const
{
  for (const auto &record : records_)
    {
      const auto found = std::ranges::find_if (
        record->entries, [&] (const Record::OwnedEntry &owned) {
          return owned.clip.data () == &clip;
        });
      if (found != record->entries.end ())
        {
          return found->entry.clip;
        }
    }
  return nullptr;
}

bool
AudioTimelineDataProvider::add_entry_of_clip (
  Record                                              &record,
  const AudioClip                                     &clip,
  const std::shared_ptr<const dsp::RenderedAudioClip> &render)
{
  const auto [start_sample, end_sample] =
    get_cache_interval (clip, clip.get_tempo_map ());
  if (start_sample >= end_sample)
    {
      z_warning (
        "Cannot render the audio clip {}: it has no length on the timeline",
        clip.get_uuid ());
      return false;
    }
  auto fades = get_clip_fades (clip, start_sample);
  fades.at_start.append_range (fades.at_end);
  record.entries.push_back (
    Record::OwnedEntry{
      .entry = audio_cache_->add_audio_clip (
        { start_sample, end_sample }, render, std::move (fades.at_start)),
      .clip = &clip });
  return true;
}

void
AudioTimelineDataProvider::remove_entries_overlapping (IntervalType interval)
{
  audio_cache_->remove_sequences_matching_interval (interval);
  const auto overlaps = [&] (IntervalType entry_interval) {
    return dsp::TimelineDataCache::intervals_overlap (entry_interval, interval);
  };
  for (const auto &record : records_)
    {
      std::erase_if (record->entries, [&] (const Record::OwnedEntry &owned) {
        return overlaps ({ owned.entry.start_sample, owned.entry.end_sample });
      });
      // The clips of the range stop waiting: the request plans them
      // again.
      std::erase_if (record->waiting, [&] (const auto &clip) {
        return clip == nullptr
               || overlaps (get_cache_interval (*clip, clip->get_tempo_map ()));
      });
    }
}

void
AudioTimelineDataProvider::remove_sequences_matching_interval_from_all_caches (
  IntervalType interval)
{
  remove_entries_overlapping (interval);
  // A record that lost all of its entries and all of its clips ends.
  end_records_without_work ();
}

void
AudioTimelineDataProvider::end_records_without_work ()
{
  for (const auto &record : records_)
    {
      std::erase_if (record->displayed, [] (const Record::DisplayedClip &shown) {
        return shown.clip == nullptr || shown.display == nullptr;
      });
    }
  // A record without an entry, without a waiting clip and without a
  // waveform display has nothing left to do. Erasing it destroys its
  // ticket, which withdraws its job.
  std::erase_if (records_, [] (const auto &record) {
    return record->entries.empty () && record->waiting.empty ()
           && record->displayed.empty ();
  });
}

std::span<const dsp::AudioTimelineDataCache::AudioClipEntry>
AudioTimelineDataProvider::audio_clips () const
{
  return audio_cache_->audio_clips ();
}

void
AudioTimelineDataProvider::process_audio_events (
  const dsp::graph::ProcessBlockInfo &time_nfo,
  dsp::ITransport::PlayState          transport_state,
  std::span<float>                    output_left,
  std::span<float>                    output_right) noexcept
{
  const auto current_transport_position = time_nfo.transport_position_;

  // Only process audio events if transport is rolling
  if (transport_state != dsp::ITransport::PlayState::Rolling)
    {
      // Update tracking for next time
      next_expected_transport_position_ =
        current_transport_position + time_nfo.nframes_;
      return;
    }

  const auto block = dsp::ReadBlock::from (time_nfo);
  decltype (active_audio_clips_)::ScopedAccess<farbot::ThreadType::realtime>
    audio_clips{ active_audio_clips_ };

  for (const auto &entry : *audio_clips)
    {
      if (entry.end_sample <= block.start || entry.start_sample >= block.end)
        continue;
      const auto from = max (block.start, entry.start_sample);
      const auto to = min (block.end, entry.end_sample);
      if (to <= from)
        continue;
      dsp::read_audio_range (
        *entry.clip, entry.start_sample,
        dsp::ReadRange{ .from = from, .to = to, .end = entry.end_sample },
        block, entry.fades,
        dsp::StereoOutput{ .left = output_left, .right = output_right });
    }

  // Update tracking for next time
  next_expected_transport_position_ =
    current_transport_position + time_nfo.nframes_;
}

// ========== AutomationTimelineDataProvider Implementation ==========

void
AutomationTimelineDataProvider::set_automation_sequences (
  std::span<const dsp::AutomationTimelineDataCache::AutomationCacheEntry>
    sequences)
{
  decltype (active_automation_sequences_)::ScopedAccess<
    farbot::ThreadType::nonRealtime>
    rt_sequences{ active_automation_sequences_ };
  rt_sequences->assign (sequences.begin (), sequences.end ());
}

void
AutomationTimelineDataProvider::clear_all_caches ()
{
  automation_cache_->clear ();
  decltype (active_automation_sequences_)::ScopedAccess<
    farbot::ThreadType::nonRealtime>
    rt_sequences{ active_automation_sequences_ };
  rt_sequences->clear ();
}

void
AutomationTimelineDataProvider::
  remove_sequences_matching_interval_from_all_caches (IntervalType interval)
{
  automation_cache_->remove_sequences_matching_interval (interval);
}

std::span<const dsp::AutomationTimelineDataCache::AutomationCacheEntry>
AutomationTimelineDataProvider::automation_sequences () const
{
  return automation_cache_->automation_sequences ();
}

namespace
{
// Maximum relative error tolerated in the sample→tick ratio mapping within
// a single subdivided tempo-ramp segment. When the error exceeds this,
// the segment is split in half recursively.
constexpr double kSubdivisionThreshold = 0.001;

// Bounds the number of segments generated by recursive subdivision of a
// linear tempo-ramp region. Each level halves the span, so a depth of 8
// yields at most 2^8 = 256 split points per ramp region — generous for
// even the longest ramps while protecting against pathological tempos.
constexpr int kMaxSubdivisionDepth = 8;
/** Evaluates a single cached automation segment at the given ratio [0, 1].
 * Shared between the in-segment path and the latched last-known-value path. */
float
eval_segment (
  const dsp::AutomationTimelineDataCache::CachedAutomationSegment &seg,
  double ratio) noexcept
{
  return dsp::evaluate_curve (
    seg.point_a_value, seg.point_b_value, seg.curve_algo, seg.curve_curviness,
    ratio);
}
} // namespace

std::optional<float>
AutomationTimelineDataProvider::evaluate_at_sample (
  const std::vector<dsp::AutomationTimelineDataCache::AutomationCacheEntry>
                 &sequences,
  units::sample_t sample_position) noexcept [[clang::nonblocking]]
{
  using Seg = dsp::AutomationTimelineDataCache::CachedAutomationSegment;

  std::optional<float> last_known_value;

  for (const auto &entry : sequences)
    {
      if (
        sample_position >= entry.start_sample
        && sample_position < entry.end_sample)
        {
          if (entry.segments.empty ())
            return std::nullopt;

          // Binary search: find the last segment whose start_sample <= query.
          auto it = std::ranges::upper_bound (
            entry.segments, sample_position, {}, &Seg::start_sample);
          if (it != entry.segments.begin ())
            --it;

          if (
            it != entry.segments.end () && sample_position >= it->start_sample
            && sample_position < it->end_sample)
            {
              const auto &seg = *it;
              const auto  seg_samples = static_cast<double> (
                (seg.end_sample - seg.start_sample).in (units::samples));
              if (seg_samples <= 0.0)
                return seg.point_a_value;

              const double sub_ratio = std::clamp (
                static_cast<double> (
                  (sample_position - seg.start_sample).in (units::samples))
                  / seg_samples,
                0.0, 1.0);
              const double full_ratio =
                seg.ratio_start + (seg.ratio_end - seg.ratio_start) * sub_ratio;

              return eval_segment (seg, full_ratio);
            }
        }

      // Track last known value for latched hold behavior.
      if (entry.end_sample <= sample_position && !entry.segments.empty ())
        {
          const auto &last_seg = entry.segments.back ();
          last_known_value = eval_segment (last_seg, last_seg.ratio_end);
        }
    }

  return last_known_value;
}

std::optional<float>
AutomationTimelineDataProvider::get_automation_value_rt (
  units::sample_t sample_position) noexcept
{
  decltype (active_automation_sequences_)::ScopedAccess<
    farbot::ThreadType::realtime>
    sequences{ active_automation_sequences_ };
  return evaluate_at_sample (*sequences, sample_position);
}

void
AutomationTimelineDataProvider::process_automation_events (
  const dsp::graph::ProcessBlockInfo &time_nfo,
  dsp::ITransport::PlayState          transport_state,
  std::span<float>                    output_values) noexcept
{
  if (transport_state != dsp::ITransport::PlayState::Rolling)
    return;

  const auto start_frame = time_nfo.transport_position_;
  const auto nframes = time_nfo.nframes_;

  // Acquire realtime access once for the entire block.
  decltype (active_automation_sequences_)::ScopedAccess<
    farbot::ThreadType::realtime>
              sequences{ active_automation_sequences_ };
  const auto &seq_ref = *sequences;

  for (const auto i : std::views::iota (0zu, nframes.in (units::samples)))
    {
      const auto sample_position = start_frame + units::samples (i);
      const auto automation_value =
        evaluate_at_sample (seq_ref, sample_position);
      output_values[i] = automation_value.value_or (-1.f);
    }
}

TimelineDataProvider::~TimelineDataProvider () = default;

// ========== Constructor Definitions ==========

MidiTimelineDataProvider::MidiTimelineDataProvider (QObject * parent)
    : TimelineDataProvider (parent),
      midi_cache_ (utils::make_qobject_unique<dsp::MidiTimelineDataCache> (this))
{
}

AudioTimelineDataProvider::AudioTimelineDataProvider (
  std::shared_ptr<AudioRenderWorker> worker,
  QObject *                          parent)
    : TimelineDataProvider (parent),
      audio_cache_ (
        utils::make_qobject_unique<dsp::AudioTimelineDataCache> (this)),
      worker_ (std::move (worker))
{
  assert (worker_ != nullptr);
}

AutomationTimelineDataProvider::AutomationTimelineDataProvider (QObject * parent)
    : TimelineDataProvider (parent),
      automation_cache_ (
        utils::make_qobject_unique<dsp::AutomationTimelineDataCache> (this))
{
}

// ========== AutomationTimelineDataProvider Private Methods ==========

namespace
{

using Seg = dsp::AutomationTimelineDataCache::CachedAutomationSegment;

/** Recursively subdivides a linear-ramp region [ta, tb] until the linear
 * sample-space approximation error at the midpoint falls below the
 * threshold. This ensures the RT reader's linear interpolation within each
 * segment is accurate even when the tempo ramps continuously. */
void
subdivide_ramp (
  std::vector<dsp::TimelineTick> &splits,
  const dsp::TempoMap            &tempo_map,
  dsp::TimelineTick               ta,
  dsp::TimelineTick               tb,
  double                          threshold = kSubdivisionThreshold,
  int                             depth = 0)
{
  if ((tb - ta).asDouble () < 1.0)
    return;

  if (depth >= kMaxSubdivisionDepth)
    return;

  const auto tick_mid =
    dsp::TimelineTick{ units::ticks ((ta.asDouble () + tb.asDouble ()) / 2.0) };

  const auto sample_at = [&] (dsp::TimelineTick tick) -> double {
    return static_cast<double> (
      tempo_map.tick_to_samples_rounded (tick).in (units::samples));
  };

  const double sa = sample_at (ta);
  const double sb = sample_at (tb);
  const double sm = sample_at (tick_mid);
  const double sample_range = sb - sa;
  if (sample_range <= 0.0)
    return;

  // The RT reader linearly maps sample position → tick ratio within each
  // segment. If the actual sample position at the tick-space midpoint
  // deviates significantly from the sample-space midpoint, the linear
  // approximation is inaccurate and we need to subdivide.
  const double linear_mid = (sa + sb) / 2.0;
  const double error = std::abs (sm - linear_mid) / sample_range;

  if (error > threshold)
    {
      splits.push_back (tick_mid);
      subdivide_ramp (splits, tempo_map, ta, tick_mid, threshold, depth + 1);
      subdivide_ramp (splits, tempo_map, tick_mid, tb, threshold, depth + 1);
    }
}

/** Builds constant-tempo segments for a pair of control points, splitting at
 * tempo change boundaries so the RT reader never needs the tempo map.
 * Ratios and endpoint values are computed against the original AP-pair domain
 * (@p domain_start / @p domain_end), not the potentially-truncated segment
 * span, so that non-linear curves are not reshaped when a boundary splits an
 * AP pair. */
void
build_segments_for_pair (
  std::vector<Seg>            &segments,
  const dsp::TempoMap         &tempo_map,
  dsp::TimelineTick            tl_a,
  dsp::TimelineTick            tl_b,
  dsp::TimelineTick            domain_start,
  dsp::TimelineTick            domain_end,
  float                        domain_value_a,
  float                        domain_value_b,
  dsp::CurveOptions::Algorithm algo,
  float                        curviness)
{
  if (tl_b <= tl_a)
    return;

  const double domain_span = (domain_end - domain_start).asDouble ();
  if (domain_span <= 0.0)
    return;

  // Collect split points: start, tempo events within range, end.
  // For Linear curve events, additionally subdivide the ramp region so
  // each sub-segment is small enough for accurate linear interpolation.
  std::vector<dsp::TimelineTick> splits;
  splits.push_back (tl_a);

  const auto tempo_events = tempo_map.tempo_events ();
  for (size_t i = 0; i < tempo_events.size (); ++i)
    {
      const auto &te = tempo_events[i];
      const auto  te_tick = dsp::TimelineTick{ te.tick };

      if (te_tick > tl_a && te_tick < tl_b)
        splits.push_back (te_tick);

      // Subdivide linear ramp regions that overlap [tl_a, tl_b].
      if (
        te.curve == dsp::TempoMap::CurveType::Linear
        && i + 1 < tempo_events.size ())
        {
          const auto next_tick = dsp::TimelineTick{ tempo_events[i + 1].tick };
          const auto ramp_start = std::max (te_tick, tl_a);
          const auto ramp_end = std::min (next_tick, tl_b);
          if (ramp_end > ramp_start)
            subdivide_ramp (splits, tempo_map, ramp_start, ramp_end);
        }
    }

  splits.push_back (tl_b);
  std::ranges::sort (splits);

  for (size_t i = 0; i + 1 < splits.size (); ++i)
    {
      const auto &ta = splits[i];
      const auto &tb = splits[i + 1];

      const auto sa = tempo_map.tick_to_samples_rounded (ta);
      const auto sb = tempo_map.tick_to_samples_rounded (tb);
      if (sb <= sa)
        continue;

      Seg seg;
      seg.start_sample = sa;
      seg.end_sample = sb;
      seg.ratio_start =
        static_cast<float> ((ta - domain_start).asDouble () / domain_span);
      seg.ratio_end =
        static_cast<float> ((tb - domain_start).asDouble () / domain_span);
      seg.point_a_value = domain_value_a;
      seg.point_b_value = domain_value_b;
      seg.curve_algo = algo;
      seg.curve_curviness = curviness;
      segments.push_back (std::move (seg));
    }
}

} // anonymous namespace

void
AutomationTimelineDataProvider::cache_automation_clip (
  const arrangement::AutomationClip &clip,
  const dsp::TempoMap               &tempo_map)
{
  const auto [start_sample, end_sample] = get_cache_interval (clip, tempo_map);

  dsp::AutomationTimelineDataCache::AutomationCacheEntry entry;

  std::vector<arrangement::ClipRenderer::RenderedAutomationPoint> rendered_points;
  arrangement::ClipRenderer::serialize_to_points (clip, rendered_points);

  if (!rendered_points.empty ())
    {
      const auto clip_pos = clip.position ()->asTick ();

      // Build constant-tempo segments between adjacent control points.
      for (size_t i = 0; i + 1 < rendered_points.size (); ++i)
        {
          const auto &a = rendered_points[i];
          const auto &b = rendered_points[i + 1];
          build_segments_for_pair (
            entry.segments, tempo_map, clip_pos + a.position,
            clip_pos + b.position, clip_pos + a.curve_origin_start,
            clip_pos + a.curve_origin_end, a.curve_origin_value_a,
            a.curve_origin_value_b, a.curve_algo, a.curve_curviness);
        }

      // Flat hold after the last point to clip end.
      const auto &last = rendered_points.back ();
      const auto  last_sample =
        tempo_map.tick_to_samples_rounded (clip_pos + last.position);
      if (end_sample > last_sample)
        {
          Seg seg;
          seg.start_sample = last_sample;
          seg.end_sample = end_sample;
          seg.ratio_start = 1.0f;
          seg.ratio_end = 1.0f;
          seg.point_a_value = last.value;
          seg.point_b_value = last.value;
          seg.curve_algo = dsp::CurveOptions::Algorithm::Exponent;
          seg.curve_curviness = 0.0f;
          entry.segments.push_back (std::move (seg));
        }
    }

  automation_cache_->add_automation_sequence (
    std::make_pair (start_sample, end_sample), std::move (entry));
}

} // namespace zrythm::structure::arrangement
