// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#include "dsp/graph_node.h"
#include "dsp/itransport.h"
#include "dsp/midi_event_buffer.h"
#include "dsp/rendered_clip.h"
#include "dsp/timeline_data_cache.h"
#include "structure/arrangement/audio_render_worker.h"
#include "structure/arrangement/clip_renderer.h"
#include "utils/expandable_tick_range.h"
#include "utils/qt.h"
#include "utils/utf8_string.h"

#include <QPointer>

#include <farbot/RealtimeObject.hpp>

namespace zrythm::structure::arrangement
{

/**
 * @brief Base class for timeline data providers.
 *
 * Provides common functionality for all timeline data provider types.
 * This is an abstract base class that defines the interface that
 * all derived provider classes must implement.
 */
class TimelineDataProvider : public QObject
{
  Q_OBJECT

public:
  using IntervalType = std::pair<units::sample_t, units::sample_t>;

  explicit TimelineDataProvider (QObject * parent = nullptr) : QObject (parent)
  {
  }

  ~TimelineDataProvider () override;

  /**
   * @brief Returns the interval of the cache entry of @p clip, from the
   * start of the clip to its end, in samples.
   */
  template <ClipObject ClipType>
  static IntervalType
  get_cache_interval (const ClipType &clip, const dsp::TempoMap &tempo_map)
  {
    return {
      tempo_map.tick_to_samples_rounded (clip.position ()->asTick ()),
      clip.get_end_position_samples (true)
    };
  }

  /**
   * @brief Renders @p clips into the cache of @p self for @p affected_range.
   *
   * To be called as needed from the UI thread when a new cache is requested.
   * The cache entries that overlap the range are removed first, and each clip
   * whose entry overlaps the range is rendered again. A clip that only
   * touches the range keeps its entry.
   *
   * @tparam ClipType MidiClip, ChordClip or AutomationClip. An
   * AudioClip is not accepted.
   * @param self The derived class instance (explicit this parameter)
   * @param tempo_map The tempo map for timing conversion.
   * @param clips The clips to process.
   * @param affected_range The range of ticks to process.
   */
  template <ClipObject ClipType>
  void generate_events (
    this auto                            &self,
    const dsp::TempoMap                  &tempo_map,
    utils::RangeOf<const ClipType *> auto clips,
    utils::ExpandableTickRange            affected_range)
  {
    static_assert (
      !std::is_same_v<ClipType, AudioClip>,
      "AudioTimelineDataProvider caches an AudioClip");

    const auto sample_interval = get_sample_interval (tempo_map, affected_range);

    // Remove existing caches at given interval (or all caches if no interval
    // given)

    if (affected_range.is_full_content ())
      {
        self.get_base_cache ()->clear ();
      }
    else
      {
        self.get_base_cache ()->remove_sequences_matching_interval (
          sample_interval);
      }

    const auto clips_inside_interval_filter_func =
      [&affected_range, sample_interval, &tempo_map] (const auto &clip) {
        if (affected_range.is_full_content ())
          return true;

        return dsp::TimelineDataCache::intervals_overlap (
          get_cache_interval (*clip, tempo_map), sample_interval);
      };

    const auto cache_clip = [&] (const auto * r) {
      // Skip muted clips
      if (r->mute ()->muted ())
        return;

      if constexpr (
        std::is_same_v<ClipType, arrangement::MidiClip>
        || std::is_same_v<ClipType, arrangement::ChordClip>)
        {
          self.cache_midi_clip (*r, tempo_map);
        }
      else if constexpr (std::is_same_v<ClipType, arrangement::AutomationClip>)
        {
          self.cache_automation_clip (*r, tempo_map);
        }
    };

    // Go through each clip and add a cache
    std::ranges::for_each (
      std::views::filter (clips, clips_inside_interval_filter_func), cache_clip);

    // Finalize
    self.get_base_cache ()->finalize_changes ();
  }

  virtual void clear_all_caches () = 0;
  virtual void
  remove_sequences_matching_interval_from_all_caches (IntervalType interval) = 0;

  virtual const dsp::TimelineDataCache * get_base_cache () const = 0;

protected:
  virtual dsp::TimelineDataCache * get_base_cache () = 0;

  /**
   * @brief Returns the range of @p affected_range in samples.
   *
   * A range that covers the whole content starts at the first sample and
   * ends at the last sample position that a timeline range can name.
   */
  [[nodiscard]] static IntervalType get_sample_interval (
    const dsp::TempoMap              &tempo_map,
    const utils::ExpandableTickRange &affected_range)
  {
    if (!affected_range.is_full_content ())
      {
        const auto tick_range = affected_range.range ().value ();
        return std::make_pair (
          tempo_map.tick_to_samples_rounded (
            dsp::TimelineTick{ units::ticks (tick_range.first) }),
          tempo_map.tick_to_samples_rounded (
            dsp::TimelineTick{ units::ticks (tick_range.second) }));
      }
    return std::make_pair (
      units::samples (static_cast<int64_t> (0)),
      units::samples ((std::numeric_limits<int64_t>::max) ()));
  }

  /** Last transport state we've seen */
  dsp::ITransport::PlayState last_seen_transport_state_{
    dsp::ITransport::PlayState::Paused
  };

  /** Next expected transport position (for detecting jumps) */
  units::sample_t next_expected_transport_position_;
};

/**
 * @brief MIDI-specific timeline data provider.
 *
 * Caches rendered MIDI clips with thread-safe access and range-based
 * updates.
 */
class MidiTimelineDataProvider : public TimelineDataProvider
{
  friend class TimelineDataProvider;

public:
  explicit MidiTimelineDataProvider (QObject * parent = nullptr);

  const dsp::TimelineDataCache * get_base_cache () const override
  {
    return midi_cache_.get ();
  }

  /**
   * @brief Adds the MIDI events of the cycle to @p output_buffer.
   *
   * The notes are released with all-notes-off when the transport stops
   * rolling and when the timeline position does not continue from the
   * previous cycle. A release happens only after a cycle added a note-on.
   */
  void process_midi_events (
    const dsp::graph::ProcessBlockInfo &time_nfo,
    const dsp::TempoMap                &tempo_map,
    dsp::ITransport::PlayState          transport_state,
    dsp::MidiEventBuffer &output_buffer) noexcept [[clang::nonblocking]];

  void clear_all_caches () override;
  void remove_sequences_matching_interval_from_all_caches (
    IntervalType interval) override;

  /**
   * @brief Caches the MIDI clips whose samples overlap @p affected_range.
   *
   * To be called as needed from the UI thread when a new cache is requested.
   *
   * @param tempo_map The tempo map for timing conversion.
   * @param midi_clips The MIDI clips to process.
   * @param affected_range The range of ticks to process.
   */
  void generate_midi_events (
    const dsp::TempoMap                               &tempo_map,
    utils::RangeOf<const arrangement::MidiClip *> auto midi_clips,
    utils::ExpandableTickRange                         affected_range)
  {
    generate_events<arrangement::MidiClip> (
      tempo_map, midi_clips, affected_range);
    set_midi_clips (midi_cache_->midi_clips ());
  }

  /**
   * @brief Caches the chord clips whose samples overlap @p affected_range.
   *
   * To be called as needed from the UI thread when a new cache is requested.
   *
   * @param tempo_map The tempo map for timing conversion.
   * @param chord_clips The Chord clips to process.
   * @param affected_range The range of ticks to process.
   */
  void generate_midi_events (
    const dsp::TempoMap                                &tempo_map,
    utils::RangeOf<const arrangement::ChordClip *> auto chord_clips,
    utils::ExpandableTickRange                          affected_range)
  {
    generate_events<arrangement::ChordClip> (
      tempo_map, chord_clips, affected_range);
    set_midi_clips (midi_cache_->midi_clips ());
  }

protected:
  dsp::TimelineDataCache * get_base_cache () override
  {
    return midi_cache_.get ();
  }

private:
  /** Caches a MIDI clip to the MIDI cache. */
  void cache_midi_clip (
    const arrangement::MidiClip &clip,
    const dsp::TempoMap         &tempo_map);

  /** Caches a chord clip to the MIDI cache. */
  void cache_midi_clip (
    const arrangement::ChordClip &clip,
    const dsp::TempoMap          &tempo_map);

  /**
   * @brief Set the MIDI clip entries for realtime access.
   *
   * @param clips The MIDI clip entries.
   */
  void set_midi_clips (
    std::span<const dsp::MidiTimelineDataCache::MidiClipEntry> clips);

  utils::QObjectUniquePtr<dsp::MidiTimelineDataCache> midi_cache_;

  /** Whether a cycle added a note-on since the notes were released last. */
  bool midi_notes_may_be_on_{};

  farbot::RealtimeObject<
    std::vector<dsp::MidiTimelineDataCache::MidiClipEntry>,
    farbot::RealtimeObjectOptions::nonRealtimeMutatable>
    active_midi_clips_;
};

/**
 * @brief Audio-specific timeline data provider.
 *
 * Handles caching of audio clips with thread-safe access and
 * range-based updates.
 */
class AudioTimelineDataProvider : public TimelineDataProvider
{
  Q_OBJECT

public:
  /**
   * @brief Creates the provider.
   *
   * @param worker Finishes the renders that stretch audio. The default
   * worker finishes each render inside the call that starts it.
   * @param parent The parent object.
   * @pre @p worker is not null.
   */
  explicit AudioTimelineDataProvider (
    std::shared_ptr<AudioRenderWorker> worker =
      make_inline_audio_render_worker (),
    QObject * parent = nullptr);

  const dsp::TimelineDataCache * get_base_cache () const override
  {
    return audio_cache_.get ();
  }

  /**
   * Process audio events for the given time range.
   */
  void process_audio_events (
    const dsp::graph::ProcessBlockInfo &time_nfo,
    dsp::ITransport::PlayState          transport_state,
    std::span<float>                    output_left,
    std::span<float> output_right) noexcept [[clang::nonblocking]];

  /**
   * @brief Removes every entry from the cache.
   *
   * Each record without a waveform display ends, and the ticket of its
   * job ends with it. A record with a waveform display keeps its render.
   */
  void clear_all_caches () override;
  void remove_sequences_matching_interval_from_all_caches (
    IntervalType interval) override;

  std::span<const dsp::AudioTimelineDataCache::AudioClipEntry>
  audio_clips () const;

  /**
   * @brief Makes the waveform display of @p clip show the render of the
   * current inputs of @p clip.
   *
   * @p display identifies the display, so several displays that show
   * @p clip keep their own render.
   *
   * Plans the inputs of @p clip. When a record holds the render of the
   * inputs, the display shows it. When the display held a render of
   * inputs that differ from the current inputs only by growth and the
   * clip plays its source once, that render is extended instead. A clip
   * whose render needs no stretch is rendered at once when no record
   * holds it. A clip whose render must be stretched is rendered by the
   * worker. A render that failed is attempted again.
   *
   * The display keeps the record of its render alive while the record
   * has no cache entry and no clip waits for it.
   *
   * @return The render of the inputs of @p clip, or null while the worker
   * renders it or after the render failed. When the render of @p clip
   * cannot be planned, the display keeps what it showed and a warning is
   * logged.
   * @see end_display_of_clip()
   */
  [[nodiscard]] std::shared_ptr<const dsp::RenderedAudioClip>
  request_render_of_clip (const AudioClip &clip, const QObject &display);

  /**
   * @brief Makes the waveform display of @p clip show the render of its
   * current inputs after frames were appended to its audio source.
   *
   * Behaves as request_render_of_clip(), except that an extended render
   * keeps its samples before @p first_new_frame and reads the source of
   * @p clip from @p first_new_frame on.
   *
   * @param first_new_frame The number of frames of the audio source of
   * @p clip before the append.
   * @param display Identifies the display of @p clip.
   * @pre @p first_new_frame is not negative.
   * @pre Since the render that the display of @p clip showed was made,
   * the frames of the audio source of @p clip before @p first_new_frame
   * did not change.
   */
  [[nodiscard]] std::shared_ptr<const dsp::RenderedAudioClip>
  request_render_of_clip_from_source_frame (
    const AudioClip &clip,
    units::sample_t  first_new_frame,
    const QObject   &display);

  /**
   * @brief Returns the render that the waveform display of @p clip shows
   * now, without changing anything.
   *
   * @param display Identifies the display of @p clip.
   * @return The render, or null when no display shows @p clip, while the
   * worker renders it, or after the render failed.
   */
  [[nodiscard]] std::shared_ptr<const dsp::RenderedAudioClip>
  render_of_clip (const AudioClip &clip, const QObject &display) const;

  /**
   * @brief Ends the waveform display of @p clip.
   *
   * @param display Identifies the display of @p clip.
   * The clip no longer keeps the record of its render alive.
   */
  void end_display_of_clip (const AudioClip &clip, const QObject &display);

  /**
   * @brief Caches the audio clips whose samples overlap @p affected_range.
   *
   * To be called as needed from the UI thread when a new cache is requested.
   *
   * A clip is cached with the render of its current inputs when the
   * provider holds that render. Otherwise its sources are read on the
   * calling thread. A clip whose render needs no stretch is finished
   * there, in this call. A clip whose render must be stretched is
   * finished by the worker. It plays its earlier render until the new
   * render arrives, and it is silent until then when it has no earlier
   * render. Clips with equal inputs share one render. A clip whose
   * render cannot be planned goes silent, and a warning is logged.
   *
   * @param tempo_map The tempo map for timing conversion.
   * @param audio_clips The audio clips to process.
   * @param affected_range The range of ticks to process.
   */
  void generate_audio_events (
    const dsp::TempoMap                                &tempo_map,
    utils::RangeOf<const arrangement::AudioClip *> auto audio_clips,
    utils::ExpandableTickRange                          affected_range)
  {
    cache_audio_clips (
      tempo_map,
      audio_clips | std::ranges::to<std::vector<const AudioClip *>> (),
      affected_range);
  }

Q_SIGNALS:
  /**
   * @brief Emitted when the job that renders the inputs of @p clip ends
   * and when a new render of @p clip becomes available to a display
   * without a job.
   *
   * Emitted after the record of the render is updated. A job that ends
   * with a failure is announced too. A render that fails without a job is
   * not announced. @p clip is valid during the call.
   */
  void renderOfClipEnded (const AudioClip * clip);

protected:
  dsp::TimelineDataCache * get_base_cache () override
  {
    return audio_cache_.get ();
  }

private:
  /**
   * @brief One set of render inputs with the render made from them, the
   * cache entries that belong to it, the clips that wait for the render,
   * and the waveforms that display the render.
   */
  struct Record
  {
    AudioRenderInputs inputs;
    /** The render of @ref inputs. It is null while the worker finishes
     * the render and after the render failed. */
    std::shared_ptr<const dsp::RenderedAudioClip> rendered;
    /** The ticket of the job that renders @ref inputs, from the return
     * of AudioRenderWorker::submit() until the record ends. */
    std::unique_ptr<AudioRenderWorker::Ticket> ticket;
    /** True from the call of AudioRenderWorker::submit() for @ref inputs
     * until call_when_render_ended() receives the result of the job or
     * the submission fails. */
    bool job_out{};
    /** A copy of an entry of the cache that belongs to this record. When
     * the entry gets a new render, the copy gets it too. */
    struct OwnedEntry
    {
      dsp::AudioTimelineDataCache::AudioClipEntry entry;
      /** The clip the entry was made for. */
      QPointer<const AudioClip> clip;
    };
    /** The entries of the cache that belong to this record. While @ref
     * rendered is null, they play the earlier render of their clip. */
    std::vector<OwnedEntry> entries;
    /** The clips that wait for the render of @ref inputs while the job
     * that renders them is out. */
    std::vector<QPointer<const AudioClip>> waiting;
    /** A waveform that shows the render of its clip. */
    struct DisplayedClip
    {
      /** The clip the waveform shows. */
      QPointer<const AudioClip> clip;
      /** The object that identifies the waveform display. */
      QPointer<const QObject> display;
    };
    /** The waveforms that show the render of @ref inputs. A record with a
     * display is kept while it has no entry and no waiting clip. */
    std::vector<DisplayedClip> displayed;
    /** The reason why the render failed. Each cache request and each
     * display request starts without it, so the record is rendered again
     * then. */
    std::optional<utils::Utf8String> failure;

    explicit Record (const AudioRenderInputs &render_inputs)
        : inputs (render_inputs)
    {
    }
  };

  /** Caches @p audio_clips over @p affected_range, as
   * generate_audio_events() describes. A render that ends meanwhile
   * changes the cache only: the request publishes the cache when it
   * ends. */
  void cache_audio_clips (
    const dsp::TempoMap               &tempo_map,
    std::span<const AudioClip * const> audio_clips,
    utils::ExpandableTickRange         affected_range);

  /**
   * @brief Renders the inputs of @p record from @p clip.
   *
   * A render that needs no stretch is finished at once and becomes the
   * render of @p record. A render that must be stretched is finished by
   * the worker, and call_when_render_ended() receives its result. A
   * failed render is logged for @p clip and held in @ref Record::failure.
   * A submission that throws counts as a failed render.
   *
   * @pre @p record holds no render, no job is out for it, and no clip
   * waits for it.
   */
  void
  start_render (const std::shared_ptr<Record> &record, const AudioClip &clip);

  /**
   * @brief Makes @p display show the render of @p inputs for @p clip, as
   * request_render_of_clip() and request_render_of_clip_from_source_frame()
   * describe.
   *
   * @param first_new_frame The number of frames of the audio source of
   * @p clip before the append, or null when no frames were appended.
   */
  [[nodiscard]] std::shared_ptr<const dsp::RenderedAudioClip>
  show_render_of_clip (
    const AudioClip               &clip,
    AudioRenderInputs              inputs,
    std::optional<units::sample_t> first_new_frame,
    const QObject                 &display);

  /**
   * @brief Receives @p result, the outcome of the job that renders the
   * inputs of the record that @p pending_record refers to.
   *
   * @p starter identifies the clip whose cache request started the job.
   *
   * The result of a record that is gone is dropped. A render becomes the
   * render of its record: the entries of the record play it from then on,
   * and each clip that waits for it gets an entry. Each clip whose
   * waveform displays the render is notified. After a failed result the
   * reason is held in @ref Record::failure, the failure is logged once for
   * the clip of @p starter and once for each other clip that waits for the
   * render, and the clips keep the renders they play.
   *
   * When a cache request is in progress, the request publishes the cache
   * and ends the records without work when it ends. Otherwise this call
   * publishes the cache when it changed and ends the records without
   * work.
   */
  void call_when_render_ended (
    const std::weak_ptr<Record> &pending_record,
    const ArrangerObject::Uuid  &starter,
    AudioRenderResult            result);

  /** Returns the record with @p inputs, or null when there is none. */
  [[nodiscard]] std::shared_ptr<Record>
  find_record (const AudioRenderInputs &inputs) const;

  /** Returns the record whose display @p display shows @p clip, or null
   * when @p display does not show @p clip. */
  [[nodiscard]] std::shared_ptr<Record>
  find_record_displaying (const AudioClip &clip, const QObject &display) const;

  /**
   * @brief Moves the display @p display of @p clip to @p target.
   *
   * The display is removed from its earlier record and added to @p target.
   */
  void set_display_of_clip (
    Record          &target,
    const AudioClip &clip,
    const QObject   &display);

  /**
   * @brief Emits @ref renderOfClipEnded for each clip that a live
   * display shows the render of @p record for.
   */
  void notify_displays (const Record &record);

  /**
   * @brief Gives each entry of @p record the render of @p record.
   *
   * @return Whether @p record holds an entry.
   */
  bool update_entry_renders (Record &record);

  /** Publishes the audio cache and the clips that play it. */
  void publish_audio_cache ();

  /**
   * @brief Returns the render that the cache entry of @p clip plays, or
   * null when no record holds an entry of @p clip.
   */
  [[nodiscard]] std::shared_ptr<const dsp::RenderedAudioClip>
  find_render_of_clip (const AudioClip &clip) const;

  /**
   * @brief Adds the entry of @p clip with @p render to the cache and to
   * @p record.
   *
   * The entry covers @p clip on the timeline and holds the fades of @p
   * clip. A clip without length on the timeline gets no entry.
   *
   * @return Whether @p clip got an entry.
   */
  bool add_entry_of_clip (
    Record                                              &record,
    const AudioClip                                     &clip,
    const std::shared_ptr<const dsp::RenderedAudioClip> &render);

  /**
   * @brief Removes everything that overlaps @p interval from the cache,
   * from the entries of the records, and from the clips that wait for a
   * render.
   */
  void remove_entries_overlapping (IntervalType interval);

  /**
   * @brief Ends each record that holds no entry, waits for no clip and
   * has no display of a live clip.
   *
   * The ticket of the job of a record ends with the record.
   */
  void end_records_without_work ();

  /**
   * @brief Set the audio clips for realtime access.
   *
   * @param clips The audio clip entries.
   */
  void set_audio_clips (
    std::span<const dsp::AudioTimelineDataCache::AudioClipEntry> clips);

  utils::QObjectUniquePtr<dsp::AudioTimelineDataCache> audio_cache_;

  farbot::RealtimeObject<
    std::vector<dsp::AudioTimelineDataCache::AudioClipEntry>,
    farbot::RealtimeObjectOptions::nonRealtimeMutatable>
    active_audio_clips_;

  /** Finishes the renders that stretch audio. */
  std::shared_ptr<AudioRenderWorker> worker_;

  /** Holds one record for each set of render inputs that a cache entry, a
   * waiting clip or a waveform display needs. */
  std::vector<std::shared_ptr<Record>> records_;

  /** Whether a cache request is being built. */
  bool caching_{};
};

/**
 * @brief Automation-specific timeline data provider.
 *
 * Caches rendered automation clips with thread-safe access and range-based
 * updates.
 */
class AutomationTimelineDataProvider : public TimelineDataProvider
{
  friend class TimelineDataProvider;

public:
  explicit AutomationTimelineDataProvider (QObject * parent = nullptr);

  const dsp::TimelineDataCache * get_base_cache () const override
  {
    return automation_cache_.get ();
  }

  /**
   * Process automation events for the given time range.
   */
  void process_automation_events (
    const dsp::graph::ProcessBlockInfo &time_nfo,
    dsp::ITransport::PlayState          transport_state,
    std::span<float> output_values) noexcept [[clang::nonblocking]];

  /**
   * Get the automation value for a specific sample position.
   *
   * @param sample_position The sample position to get the value for
   * @return The automation value at the given position, if any
   */
  std::optional<float>
  get_automation_value_rt (units::sample_t sample_position) noexcept
    [[clang::nonblocking]];

  void clear_all_caches () override;
  void remove_sequences_matching_interval_from_all_caches (
    IntervalType interval) override;

  std::span<const dsp::AutomationTimelineDataCache::AutomationCacheEntry>
  automation_sequences () const;

  /**
   * @brief Caches the automation clips whose samples overlap
   * @p affected_range.
   *
   * To be called as needed from the UI thread when a new cache is requested.
   *
   * @param tempo_map The tempo map for timing conversion.
   * @param automation_clips The automation clips to process.
   * @param affected_range The range of ticks to process.
   */
  void generate_automation_events (
    const dsp::TempoMap                                     &tempo_map,
    utils::RangeOf<const arrangement::AutomationClip *> auto automation_clips,
    utils::ExpandableTickRange                               affected_range)
  {
    generate_events<arrangement::AutomationClip> (
      tempo_map, automation_clips, affected_range);
    set_automation_sequences (automation_cache_->automation_sequences ());
  }

protected:
  dsp::TimelineDataCache * get_base_cache () override
  {
    return automation_cache_.get ();
  }

private:
  /**
   * @brief Core automation evaluation logic, separated from access
   * management so @ref process_automation_events can hoist the
   * @c ScopedAccess out of the per-sample loop.
   */
  static std::optional<float> evaluate_at_sample (
    const std::vector<dsp::AutomationTimelineDataCache::AutomationCacheEntry>
                   &sequences,
    units::sample_t sample_position) noexcept [[clang::nonblocking]];

  /**
   * Caches an AutomationClip to the automation cache.
   */
  void cache_automation_clip (
    const arrangement::AutomationClip &clip,
    const dsp::TempoMap               &tempo_map);

  /**
   * @brief Set the automation sequences for realtime access.
   *
   * @param sequences The automation cache entries.
   */
  void set_automation_sequences (
    std::span<const dsp::AutomationTimelineDataCache::AutomationCacheEntry>
      sequences);

  utils::QObjectUniquePtr<dsp::AutomationTimelineDataCache> automation_cache_;

  farbot::RealtimeObject<
    std::vector<dsp::AutomationTimelineDataCache::AutomationCacheEntry>,
    farbot::RealtimeObjectOptions::nonRealtimeMutatable>
    active_automation_sequences_;
};

} // namespace zrythm::structure::arrangement
