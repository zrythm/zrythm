<!---
SPDX-FileCopyrightText: © 2025-2027 Alexandros Theodotou <alex@zrythm.org>
SPDX-License-Identifier: FSFAP
-->

# Playback Cache Architecture

## Overview

This document describes the architecture for caching track events for real-time playback. The system provides thread-safe caching of MIDI, audio, and automation events to prevent threading issues between UI operations and real-time audio processing.

## Problem Statement

The architecture solves the problem described in [GitLab issue #5140](https://gitlab.zrythm.org/zrythm/zrythm/-/work_items/5140) where reading live data from the UI while audio threads are processing causes threading conflicts. Previously, the engine had to be stopped on each edit, causing poor user experience.

## Architectural Goals

- **Thread Safety**: Allow UI modifications while audio processing continues uninterrupted
- **Performance**: Minimize overhead for real-time audio processing
- **Flexibility**: Support multiple event types (MIDI, audio, automation)
- **Efficiency**: Only update changed portions of the timeline
- **Debouncing**: Avoid excessive cache regeneration during rapid UI changes

## Key Components

### 1. PlaybackCacheScheduler

Located in [`src/utils/playback_cache_scheduler.h`](src/utils/playback_cache_scheduler.h)

**Purpose**: Collects and debounces cache requests, then triggers cache generation.

**Key Features:**
- Debounces multiple rapid requests into single operations
- Expands affected ranges to ensure complete coverage
- Configurable delay for optimal performance

```mermaid
classDiagram
    class PlaybackCacheScheduler {
        +queueCacheRequestForRange(start, end)
        +queueFullCacheRequest()
        +queueCacheRequest(range)
        +setDelay(ms)
        #cacheRequested(range) signal
        -QTimer timer
        -std::chrono::milliseconds delay
        -bool pending_call
        -std::optional~ExpandableTickRange~ affected_range
    }
```

### 2. ExpandableTickRange

Located in [`src/utils/expandable_tick_range.h`](src/utils/expandable_tick_range.h)

**Purpose**: Represents a range of ticks that can be expanded to include additional ranges.

**Key Features:**
- Can represent full content or specific ranges
- Supports range expansion operations
- Handles conversion between ticks and samples

### 3. TimelineDataCache

Located in [`src/dsp/timeline_data_cache.h`](src/dsp/timeline_data_cache.h)

**Purpose**: Cache holder that manages event sequences for playback. A `QObject` that emits `cachedRangesChanged` when cache content changes, enabling debug visualization of cache coverage.

**Key Features:**
- Stores rendered MIDI clips, rendered audio clips, and automation segments by interval for efficient updates
- Validates intervals and end note-off times
- Shares rendered clips by pointer, so audio buffers are never copied during playback
- Removes data that overlaps with specified intervals
- Gives each audio entry an id when `add_audio_clip()` adds it. `replace_audio_clip()` makes the entry of that id play another render in place, with the interval and the fades of the entry
- Uses Non-Virtual Interface (NVI) pattern for `clear()` and `finalize_changes()` — these are non-virtual public methods that call private virtual `_impl()` methods, then emit `cachedRangesChanged` with the current sample ranges

```mermaid
classDiagram
    class TimelineDataCache {
        +clear()
        +remove_sequences_matching_interval(interval)
        +finalize_changes()
        +has_content() const
        +cachedRangesChanged(ranges) signal
        -clear_impl() virtual
        -finalize_changes_impl() virtual
        -compute_cached_sample_ranges() virtual
    }
```

The MIDI cache stores clip entries with the clip interval in samples, the timeline tick of the clip start, a shared pointer to the `RenderedMidiClip`, and the note-offs that release the notes sounding at the interval end. The audio cache stores clip entries with the interval, a shared pointer to the `RenderedAudioClip`, and the `AudioFade` list applied when the clip is read. The automation cache stores constant-tempo segments.

### 4. Rendered Clips and Clip Reader

Located in [`src/dsp/rendered_clip.h`](src/dsp/rendered_clip.h), [`src/dsp/rendered_clip_reader.h`](src/dsp/rendered_clip_reader.h) and [`src/dsp/rendered_clip_reader.cpp`](src/dsp/rendered_clip_reader.cpp)

**Purpose**: One shared representation of a clip's playback data and one shared reader for the timeline and the clip launcher. The waveform display shows the rendered audio clip that the audio provider of its track holds, with the fades of the clip's fade range applied to its peaks.

**Key Features:**
- `ClipRenderer::render_midi()` renders a MIDI or chord clip to a `RenderedMidiClip` in the layout of `ClipRenderMode`, with event times and pass lengths in ticks.
- `ClipRenderer::render_audio()` renders an audio clip to a `RenderedAudioClip` in the layout of `ClipRenderMode`, in samples at the project sample rate with the clip gain applied. Its samples contain no fades. It runs in three steps: `plan_audio_render()` returns the `AudioRenderInputs` of the clip without reading audio, `prepare_audio_render()` reads the audio of the sources and returns a `PreparedAudioRender`, and `finish_audio_render()` stretches and mixes a prepared render without reading anything else, so it runs on any thread.
- `AudioRenderInputs` holds what decides the render of an audio clip: the layout of the render, the gain, the stretch algorithm and window, the transform entries, the sample rate, and the plan of each source with the content version of its audio. Two clips with equal inputs have equal renders, so a cache can tell a clip that needs a new render from one that keeps its render.
- `ClipRenderMode::Timeline` places every loop pass of the clip span where the tempo map puts it. The render holds an intro pass and one loop pass when every pass of the span has the same length. It holds one pass over the whole span when the span holds only the first pass or when a tempo change or ramp makes the passes differ. The timeline and the waveform display use this mode.
- `ClipRenderMode::Launcher` always holds an intro pass and one loop pass, which repeat. The clip is rendered when it launches, and its stretch uses the short analysis window. An audio clip that follows the live tempo map (below) plays the launch render while the tempo map matches it and switches to a stretched stream when the tempo map changes. The repeat of every other clip stays at its rendered length.
- `ClipRenderer::plays_the_source_once()` tells whether a clip plays its audio source once, without transform entries, a loop pass over its span or a stretch. Its timeline render then holds the source from its first frame, with the clip gain applied, cut at the end of the clip and silent past the end of the source. `extend_audio_render()` and `render_audio_from_source_frame()` return the timeline render of such a clip from an earlier render of it and read only what is new: the part a clip grew by, or the frames a recording appended to its source. The audio provider extends the render of a waveform display with both, once per event loop pass, and the cache entries of the clip take the extended render.
- Rendered clips are immutable and shared through `std::shared_ptr<const ...>`.
- `read_midi_range()` and `read_audio_range()` add the part of a rendered clip that lies in a processing block to the block's MIDI events or stereo output. `read_midi_range()` returns whether it added a note-on. The providers release notes with all-notes-off only after a block added one.
- A read range carries the timeline sample where the clip ends. The timeline sets it, so the last pass is cut there; the clip launcher leaves it unset and the clip repeats its loop pass without end.
- Fades live at read time as `AudioFade` ramps with a curve and a direction. Before a ramp the gain is the ramp's start value, from the ramp end on it is its end value, and overlapping fades multiply. `get_fade_gain()` returns the gain of a fade at a sample, and `is_gain_one()` tells whether the fades leave a range at gain 1.
- `get_note_offs_at()` returns the note-offs of the notes that sound at a clip offset.

#### Launched audio clips that follow the tempo map

- A launched audio clip follows the live tempo map through a real-time stretch player when its render holds a loop pass, its content warp is in Project mode, its sources have a positive common source BPM and its stretch algorithm is not Repitch. `ClipRenderer::make_stretch_source()` builds the input of the player: the playback stream from the clip start marker, holding the first pass and one loop pass with the clip gain applied, the native loop layout, the source BPM and the render warp map.
- While the launch render matches the live tempo map, each block reads the render and the stretch engine stays idle. At the start of each block the player compares the stream frame of the live position with the source frame of the rendered frame that the block reads, mapped through the render warp map. A difference of 2 samples or less keeps the render playing, and the output is bit-exact with the render.
- From the first block where the positions differ, the player starts the stretch engine. The render keeps playing while the engine produces its lookahead; the player feeds input and discards engine output until the produced output covers the elapsed timeline frames. From the end of the range where the engine catches up, the output crossfades over 10 milliseconds to the stretched stream. The render fades out, the stretched stream fades in, and the stretched stream is aligned to the live tempo grid frame by frame.
- The stretch engine runs the R3 engine with the short analysis window on the audio thread. It is created off the audio thread when the clip launches, with the provider maximum block length. The audio thread only calls `set_time_ratio()`, `reset()`, `process()`, `retrieve()`, `available()` and `max_frames_per_process()`. Each block feeds the input frames that the live tempo map spans and sets the time ratio to the range frames divided by those input frames, clamped to the range of the engine. Input past that is fed only while the engine bridges or is short of output, within 3 times the block length per player and 8 times the block length across the provider per block. When those budgets do not let the engine produce all frames of a range, the player plays silence for the missing frames and discards the same number of engine output frames later, so that the output returns to the live grid.
- The player keeps an unwrapped stream position, so the clip plays its loop region at positions before its launch anchor and wraps from the loop pass back to the loop start at the loop point.
- A timeline jump resets the player. The launch render plays until it differs from the live tempo map again, and a new bridge starts. A clip switch starts the new clip with a new player while the previous clip fades out.
- The fades of the clip fade range and the launch and stop fades apply to the render and the stretched stream alike. Source-mode clips, Warped clips, clips without a known source BPM, clips whose sources have different source BPMs and Repitch clips keep repeating the rendered loop pass.

`read_midi_range()` and `read_audio_range()` are real-time safe: they are `noexcept`, annotated `[[clang::nonblocking]]`, and do not allocate. `get_note_offs_at()` runs when a cache is built and allocates.

```mermaid
classDiagram
    class ClipRenderer {
        +render_midi(clip, mode) expected~shared_ptr~const RenderedMidiClip~~
        +render_audio(clip, mode) expected~shared_ptr~const RenderedAudioClip~~
        +plan_audio_render(clip, mode) expected~AudioRenderInputs~
        +prepare_audio_render(clip, inputs) expected~PreparedAudioRender~
        +finish_audio_render(prepared) shared_ptr~const RenderedAudioClip~
        +make_stretch_source(clip, inputs, prepared) optional~StretchSource~
        +serialize_to_points(clip, points)
    }
    class RenderedMidiClip {
        +intro_events
        +loop_events
        +intro_length
        +loop_length
        +pass_at(clip_offset)
    }
    class RenderedAudioClip {
        +samples
        +intro_length
        +loop_length
        +repeats()
        +pass_at(clip_offset)
    }
    class ClipReader {
        +read_midi_range(clip, start_tick, tempo_map, range, block, out)
        +read_audio_range(clip, start_sample, range, block, fades, out)
        +get_note_offs_at(clip, clip_offset)
    }
    ClipRenderer --> RenderedMidiClip : produces
    ClipRenderer --> RenderedAudioClip : produces
    ClipReader --> RenderedMidiClip : reads
    ClipReader --> RenderedAudioClip : reads
```

### 5. TimelineDataProvider

Located in [`src/structure/arrangement/timeline_data_provider.h`](src/structure/arrangement/timeline_data_provider.h)

**Purpose**: Bridge between the playback cache system and track processors (or automation tracks), providing events for real-time playback. Each provider is a `QObject` that owns a heap-allocated `TimelineDataCache` via `QObjectUniquePtr`.

**Key Features:**
- Renders MIDI, chord and audio clips with `ClipRenderer` and stores the rendered clips in the cache
- Caches an audio clip with the render of its `AudioRenderInputs`. The audio provider keeps one record per set of inputs: the render made from it, the cache entries that belong to it, the clips that wait for it, and the clips whose waveform displays the render.
- Renders a clip that needs no stretch on the calling thread. Hands a clip that must be stretched to an `AudioRenderWorker` as a `PreparedAudioRender`. The clip plays its earlier render until the new render arrives, and it is silent until then when it has no earlier render.
- Serves the waveform displays of an audio clip with the render of its current inputs through `request_render_of_clip()` and `request_render_of_clip_from_source_frame()`. Each display is identified by the item that shows the clip, so two views of one clip keep their own render. `render_of_clip()` returns the render that a display holds, without starting a render, and `end_display_of_clip()` ends the display. `renderOfClipEnded()` announces the end of a render job and a render that became available without a job. A display keeps its record alive while it has no cache entry, and the cache entry of the clip shares the render of the display. A failed render is attempted again by the next request.
- Drops a render that arrives after its record is gone. A record ends when no cache entry, no waiting clip and no waveform display needs it, and the ticket of its job ends with it. Clearing all caches ends every record without a waveform display.
- Computes the audio fades of each clip and the end note-offs of MIDI clips at cache time
- Reads cached clips block by block through the clip reader
- Generates sample-accurate automation data from automation regions
- Manages thread-safe access to cached events using `farbot::RealtimeObject`
- Processes events for specific time ranges during audio processing
- Handles range-based cache updates for efficiency
- Provides consistent interface for event processing
- Exposes cache via `get_base_cache()` for cache activity tracking

```mermaid
classDiagram
    class TimelineDataProvider {
        +generate_midi_events(tempo_map, midi_regions, affected_range)
        +generate_audio_events(tempo_map, audio_regions, affected_range)
        +process_midi_events(time_info, tempo_map, output_buffer)
        +process_audio_events(time_info, output_left, output_right)
        +get_base_cache() const
        -set_midi_clips(clips)
        -set_audio_clips(clips)
        -farbot::RealtimeObject active_midi_clips_
        -farbot::RealtimeObject active_audio_clips_
        -QObjectUniquePtr~MidiTimelineDataCache~ midi_cache_
        -QObjectUniquePtr~AudioTimelineDataCache~ audio_cache_
    }
```

#### Audio renders that stretch

Located in [`src/structure/arrangement/audio_render_worker.h`](src/structure/arrangement/audio_render_worker.h), [`src/structure/arrangement/audio_render_worker.cpp`](src/structure/arrangement/audio_render_worker.cpp)

**Purpose**: Finish prepared audio renders away from the thread that submits them, so that a tempo change that re-stretches clips leaves the UI thread free.

**Key Features:**
- `AudioRenderWorker::submit(receiver, job, done)` runs `job` and passes its `AudioRenderResult` to `done` in the thread of `receiver`.
- The returned `Ticket` stands for the job. Destroying the ticket withdraws the job: a job that has not started is skipped, and the result of a job that started is dropped.
- An exception of the job becomes a failed result.
- `ThreadedAudioRenderWorker` runs jobs on its own `QThreadPool`, with `min(4, cores - 1)` threads and at least one. The `Project` owns one and hands it to every track through the track dependencies.
- `make_inline_audio_render_worker()` returns a worker that finishes each job inside `submit()`. It is the default of the track dependencies, of the track processors and of the audio provider.

```mermaid
classDiagram
    class AudioRenderWorker {
        <<interface>>
        +submit(receiver, job, done) Ticket
    }
    class Ticket {
        <<interface>>
        +~Ticket()
    }
    class ThreadedAudioRenderWorker {
        +compute_max_threads(cores)$ int
    }
    class InlineAudioRenderWorker {
    }
    AudioRenderWorker ..> Ticket : returns
    ThreadedAudioRenderWorker ..|> AudioRenderWorker
    InlineAudioRenderWorker ..|> AudioRenderWorker
    Project --> ThreadedAudioRenderWorker : owns
    AudioTimelineDataProvider --> AudioRenderWorker : submits prepared renders to
```

### 6. PlaybackCacheActivityTracker

Located in [`src/structure/tracks/playback_cache_activity_tracker.h`](src/structure/tracks/playback_cache_activity_tracker.h)

**Purpose**: Tracks cache regeneration activity for debug visualization in the QML timeline. Provides two kinds of observable state: pending/scheduled requests and completed cache coverage ranges.

**Key Features:**
- Tracks pending state driven by the scheduler's `isPendingChanged` signal
- Records completed regeneration entries with tick ranges and timestamps
- Observes `TimelineDataCache::cachedRangesChanged` to expose current cache coverage
- Converts sample-based cache ranges to tick ranges via an injected `SampleToTickConverter`
- Auto-expires old entries after 300ms via a periodic sweep timer
- Caps entries at 100 to prevent unbounded memory growth

```mermaid
classDiagram
    class PlaybackCacheActivityTracker {
        +isPending() const
        +entries() QVariantList
        +cachedRanges() QVariantList
        +onRegenerationComplete(affectedRange)
        -pending_ bool
        -entries_ vector~PlaybackCacheActivityEntry~
        -cached_ranges_ vector~CachedTickRange~
        -sweep_timer_ QTimer
    }
    class PlaybackCacheActivityEntry {
        +id qint64
        +startTick double
        +endTick double
        +isFullContent bool
        +createdAtMs milliseconds
    }
    class CachedTickRange {
        +startTick double
        +endTick double
    }
    PlaybackCacheActivityTracker --> PlaybackCacheActivityEntry : contains
    PlaybackCacheActivityTracker --> CachedTickRange : contains
```

### 7. Track, TrackProcessor, and AutomationTrack Integration

**Track** ([`src/structure/tracks/track.h`](src/structure/tracks/track.h)):
- Owns the `TimelineDataProvider` instance
- Hands the audio render worker of its track dependencies to the track processor
- Creates `PlaybackCacheScheduler` in `init_cache_scheduler()`, called from `make_track_processor()`
- Creates `PlaybackCacheActivityTracker` in `init_playback_cache_activity_tracker()`, observing cache range changes
- Connects to arrangement object changes

**TrackProcessor** ([`src/structure/tracks/track_processor.h`](src/structure/tracks/track_processor.h)):
- Uses `TimelineDataProvider` for MIDI and audio event access (owned via `QObjectUniquePtr`)
- Creates the audio timeline data provider with the audio render worker it receives
- Implements the playback interface using cached events
- Integrates with the track's event provider system
- Provides unified processing for both MIDI and audio events

**AutomationTrack** ([`src/structure/tracks/automation_track.h`](src/structure/tracks/automation_track.h)):
- Owns an `AutomationTimelineDataProvider` instance (via `QObjectUniquePtr`) for automation-specific caching
- Contains its own `PlaybackCacheScheduler` for debouncing automation cache requests
- Owns a `PlaybackCacheActivityTracker` observing cache range changes for debug visualization
- Connects to automation region changes via `ArrangerObjectOwner` signals
- Provides real-time automation value access through the parameter's automation provider
- Handles automation mode (Read/Record/Off) and recording mode (Touch/Latch) logic
- More self-contained than Track/TrackProcessor integration as it manages a single parameter's automation

```mermaid
classDiagram
    class AutomationTrack {
        +regeneratePlaybackCaches(range)
        +automationObjectsNeedRecache(range) signal
        +should_read_automation()
        +should_be_recording(record_aps)
        +get_normalized_value(position, search_only_enclosing)
        -QObjectUniquePtr~AutomationTimelineDataProvider~ automation_data_provider_
        -PlaybackCacheScheduler automation_cache_request_debouncer_
        -QObjectUniquePtr~PlaybackCacheActivityTracker~ playback_cache_activity_tracker_
        -ProcessorParameterUuidReference param_id_
        -AutomationMode automation_mode_
        -AutomationRecordMode record_mode_
    }

    class AutomationTimelineDataProvider {
        +generate_automation_events(tempo_map, regions, range)
        +process_automation_events(time_info, transport_state, output)
        +get_automation_value_rt(sample_position)
        +get_base_cache() const
        -QObjectUniquePtr~AutomationTimelineDataCache~ automation_cache_
        -RealtimeObject active_automation_sequences_
    }

    AutomationTrack --> AutomationTimelineDataProvider : owns
    AutomationTrack --> PlaybackCacheScheduler : owns
    AutomationTrack --> PlaybackCacheActivityTracker : owns
    AutomationTimelineDataProvider --> AutomationTimelineDataCache : owns
    AutomationTimelineDataCache --> PlaybackCacheActivityTracker : cachedRangesChanged
    ProcessorParameter --> AutomationTrack : provides automation values
```

## Signal Flow

The caching process follows this sequence for Tracks:

```mermaid
sequenceDiagram
    participant UI as UI/Arranger Object
    participant AOLM as ArrangerObjectListModel
    participant Scheduler as PlaybackCacheScheduler
    participant Track as Track
    participant Provider as TimelineDataProvider
    participant Worker as AudioRenderWorker
    participant Cache as TimelineDataCache
    participant Processor as TrackProcessor

    UI->>AOLM: Object changed (position, content, etc.)
    Note over AOLM: Track previous position<br/>Compare with current
    alt Object moved or resized
        AOLM->>AOLM: Create expanded range covering both positions
    else Other property change
        AOLM->>AOLM: Use current range only
    end
    AOLM->>Scheduler: contentChanged(expandedRange)
    Scheduler->>Scheduler: Debounce and expand range
    Scheduler->>Track: cacheRequested(finalRange)
    Track->>Provider: generate_midi_events(tempo_map, midi_regions, range)
    Provider->>Cache: remove_sequences_matching_interval(range)
    Provider->>Provider: Render MIDI clips in range with ClipRenderer
    Provider->>Cache: add_midi_clip(interval, start_tick, clip, end_events)
    Provider->>Cache: finalize_changes()
    Provider->>Provider: set_midi_clips(cached_clips)
    Track->>Provider: generate_audio_events(tempo_map, audio_regions, range)
    Provider->>Provider: Plan each clip in range (AudioRenderInputs)
    Provider->>Cache: remove_sequences_matching_interval(range)
    alt The provider holds the render of the inputs, or the clip needs no stretch
        Provider->>Provider: Reuse the render, or finish the prepared render now
        Provider->>Cache: add_audio_clip(interval, clip, fades)
    else The clip must be stretched
        Provider->>Worker: submit(receiver, finish prepared render, done)
        Provider->>Cache: add_audio_clip(interval, earlier render, fades), when the clip has an earlier render
    end
    Provider->>Cache: finalize_changes()
    Provider->>Provider: set_audio_clips(cached_clips)
    Provider->>Provider: Swap realtime cache (thread-safe)
    Worker-->>Provider: done(result), in the thread of the provider
    Note over Provider,Cache: A result that ends inside a cache request changes the cache only. The request publishes the cache when it ends.
    Provider->>Cache: replace_audio_clip(earlier entry, render) and add_audio_clip for the clips without an entry
    Provider->>Cache: finalize_changes()
    Provider->>Provider: set_audio_clips(cached_clips)
    Processor->>Provider: process_midi_events(time_info, tempo_map, output_buffer)
    Processor->>Provider: process_audio_events(time_info, output_left, output_right)
    Provider->>Provider: read_midi_range() / read_audio_range()
    Provider->>Processor: Return events for playback
```

The caching process for AutomationTracks follows a similar but more self-contained sequence:

```mermaid
sequenceDiagram
    participant UI as UI/Arranger Object
    participant AOLM as ArrangerObjectListModel
    participant Scheduler as PlaybackCacheScheduler
    participant AT as AutomationTrack
    participant Provider as AutomationTimelineDataProvider
    participant Cache as AutomationTimelineDataCache
    participant Param as ProcessorParameter

    UI->>AOLM: Automation object changed
    Note over AOLM: Track previous position<br/>Compare with current
    alt Object moved or resized
        AOLM->>AOLM: Create expanded range covering both positions
    else Other property change
        AOLM->>AOLM: Use current range only
    end
    AOLM->>Scheduler: contentChanged(expandedRange)
    Scheduler->>Scheduler: Debounce and expand range
    Scheduler->>AT: cacheRequested(finalRange)
    AT->>Provider: generate_automation_events(tempo_map, regions, range)
    Provider->>Cache: remove_sequences_matching_interval(range)
    Provider->>Provider: Process automation regions in range
    Provider->>Cache: add_automation_sequence(interval, values)
    Provider->>Cache: finalize_changes()
    Provider->>Provider: set_automation_sequences(cached_sequences())
    Provider->>Provider: Swap realtime cache (thread-safe)
    Param->>Provider: get_automation_value_rt(sample_position)
    Provider->>Param: Return automation value
```

## Real-time Safety

The architecture ensures real-time safety through:

1. **RealtimeObject**: Uses `farbot::RealtimeObject` for atomic cache swapping in `TimelineDataProvider`
2. **Debouncing**: Prevents cache thrashing during rapid UI changes
3. **Range-based Updates**: Only processes affected portions of the timeline
4. **Separation of Concerns**: UI thread manages cache generation, audio thread uses cached data
5. **Event Provider Pattern**: `TimelineDataProvider` abstracts the cache access pattern
6. **Immutable Rendered Clips**: Audio buffers are never copied or mutated during playback
7. **Unified Processing**: Both MIDI and audio use the same threading and caching patterns
8. **Transport State Handling**: Providers detect transport state transitions and send all-notes-off when the transport stops or the position jumps after a block added a note-on
9. **Buffer Management**: Providers add to buffers rather than clearing them (caller's responsibility)

## Event Types Support

### Currently Implemented
- **MIDI Events**: Fully implemented with region-based caching via `MidiTimelineDataProvider`
- **Audio Events**: Fully implemented with region-based caching via `AudioTimelineDataProvider`
- **Automation Events**: Fully implemented with region-based caching via `AutomationTimelineDataProvider` in AutomationTracks

### Future Extensibility

The architecture is designed to support additional event types:
- Unified cache system for different event types
- Configurable caching strategies per event type
- Event provider pattern for different event types
- Consistent threading patterns across all event types

## Performance Considerations

- **Debounce Timing**: 100ms default delay balances responsiveness and performance
- **Range Optimization**: Only processes changed regions, not entire timeline
- **Memory Efficiency**: Caches are stored in optimal formats for playback
- **CPU Usage**: Cache generation happens off the real-time thread. The renders of the audio clips that stretch audio finish on the threads of the audio render worker, so a tempo change that re-stretches clips leaves the UI thread free.
- **Event Provider Efficiency**: `TimelineDataProvider` optimizes event access patterns
- **Audio Buffer Management**: Efficient copying and management of audio sample data
- **Unified Processing**: Both MIDI and audio benefit from the same performance optimizations

## Error Handling

- **Validation**: Intervals and end note-offs are validated to fit within the cache interval
- **Note Completeness**: Note-offs at pass boundaries stay in the pass they start
- **Tempo Awareness**: Timeline clips follow the tempo map over their whole span.
- **Provider Safety**: `TimelineDataProvider` handles edge cases in event processing
- **Render Failures**: A clip whose loop markers are invalid is left out of the cache with a warning. An audio clip whose audio cannot be read, or whose render fails on the worker, keeps the render it plays with a warning, and the next cache request renders it again. An audio clip that must be stretched and has no earlier render is silent until a render succeeds.
- **Cross-Type Validation**: Consistent error handling across MIDI and audio event types
- **Transport State Safety**: Providers handle transport state transitions safely, sending all-notes-off on all 16 MIDI channels when the transport stops or the position jumps after a block added a note-on
- **Buffer Clearing**: Audio/MIDI buffers are properly cleared by the TrackProcessor at the start of every cycle to prevent stuck audio

## Usage Examples

### MIDI Cache Generation
```cpp
// In Track::regeneratePlaybackCaches
timeline_data_provider_->generate_midi_events(
    base_dependencies_.tempo_map_,
    lanes_view(),
    affectedRange
);
```

### Audio Cache Generation
```cpp
// In Track::regeneratePlaybackCaches
timeline_data_provider_->generate_audio_events(
    base_dependencies_.tempo_map_,
    audio_regions_view(),
    affectedRange
);
```

### Automation Cache Generation
```cpp
// In AutomationTrack::regeneratePlaybackCaches
auto children = get_children_view();
automation_data_provider_->generate_automation_events(
    tempo_map_.get_tempo_map(),
    children,
    affectedRange
);
```

### Real-time MIDI Cache Access
```cpp
// In TrackProcessor::fill_midi_events
timeline_data_provider_->process_midi_events(
    time_info,
    tempo_map,
    output_buffer
);
```

### Real-time Audio Cache Access
```cpp
// In TrackProcessor::fill_audio_events
timeline_data_provider_->process_audio_events(
    time_info,
    output_left,
    output_right
);
```

### Real-time Automation Cache Access
```cpp
// In AutomationTrack constructor - setting up automation provider
parameter()->set_automation_provider([this](auto sample_position) {
    return automation_mode_.load() == AutomationMode::Read
        ? automation_data_provider_->get_automation_value_rt(sample_position)
        : std::nullopt;
});
```

## Cache Invalidation for Object Movement

A key feature of the playback cache architecture is intelligent cache invalidation when objects are moved or resized. The `ArrangerObjectListModel` tracks previous positions of objects and ensures cache is invalidated at both previous and current positions.

### Implementation Details

1. **Previous Position Tracking**: The `ArrangerObjectListModel` maintains a cache of previous positions for all objects using their UUIDs as keys.

2. **Change Detection**: When an object's properties change, the model compares the previous and current positions to detect movement or resizing.

3. **Range Expansion**: If movement is detected, the cache invalidation range is expanded to cover both the previous and current positions, preventing stale cache at the old location.

4. **Lifecycle Management**: The previous position cache is properly maintained during object addition, removal, and property changes.

### Benefits

- **Complete Cache Invalidation**: Ensures no stale cached data remains at previous positions
- **Efficient Processing**: Only expands ranges when necessary (on actual movement)
- **Thread Safety**: Maintains existing thread-safety guarantees
- **Minimal Overhead**: Uses efficient data structures and only tracks necessary information

## Related Components

- **ArrangerObjectListModel**: Propagates change notifications with intelligent cache invalidation
- **TrackLaneList**: Contains MIDI regions and triggers cache updates
- **ClipRenderer**: Renders clips to immutable MIDI and audio playback data and automation control points
- **Rendered clip reader**: Reads ranges of rendered clips for the timeline and the clip launcher
- **TempoMap**: Provides timing conversion between ticks and samples
- **TimelineDataProvider**: Bridge between cache system and track processors
- **AudioRenderWorker**: Finishes prepared audio renders away from the thread that submits them
- **ClipPlaybackDataProvider**: Provides unified MIDI and audio processing for clip launcher
- **AudioClipWaveformCanvasItem**: Shows the rendered audio clip that the audio provider of its track holds

## Conclusion

This caching architecture provides thread-safe playback while the UI edits the project. Track edits regenerate only the affected ranges on the UI thread. An audio clip that must be stretched again is rendered on the audio render worker and plays its earlier render until the new render arrives. The audio thread reads immutable rendered clips through the clip reader, without locking, allocation, or copying audio buffers. The timeline reads the rendered clips that its cache holds, and the clip launcher reads the render it makes when a clip launches. The waveform display shows the rendered clip that the audio provider of its track holds, which the cache entry of the clip shares.
