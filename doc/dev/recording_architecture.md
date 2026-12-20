<!---
SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
SPDX-License-Identifier: FSFAP
-->

# Recording Architecture

## Overview

Zrythm records audio and MIDI from hardware inputs into clips on armed tracks. The pipeline has two sides. The audio thread (RT) copies each block of input data into a lock-free queue, and it does not allocate or lock. The main thread drains the queues every 100 ms and creates the clips and their objects through undo commands.

The capture classes live in the namespace `zrythm::dsp`;
`RecordingMaterializer` and `RecordingMode` live in `zrythm::bootstrap`.

## Component Map

```mermaid
graph LR
    HWA["Hardware audio"] --> AIP["AudioInputProcessor"]
    HWM["Hardware MIDI"] --> MIP["MidiInputProcessor"]
    AIP -->|"audio ports"| TP["TrackProcessor"]
    MIP -->|"MIDI port"| TP
    TP -->|"RecordingCallbackRT"| CB["Recording callback<br/>(ProjectSession)"]
    CB -->|"session_for_track()"| COORD["RecordingCoordinator"]
    COORD --> SES["RecordingSession<br/>(SPSC queue)"]
    COORD -->|"audioDataReady<br/>midiDataReady"| MAT["RecordingMaterializer"]
    MAT -->|"ArrangerObjectCreators"| CLIP["AudioClip, MidiClip,<br/>ChordClip and their objects"]
    COORD -->|"recordingSessionEnded"| MAT
```

| Component | Location | Thread | Responsibility |
|-----------|----------|--------|----------------|
| `AudioInputProcessor`, `MidiInputProcessor` | `src/dsp/` | RT | Bridge the hardware inputs into the DSP graph as ports |
| `TrackProcessor` | `src/structure/tracks/` | RT | Split the block at the punch points and call the recording callback |
| `RecordingCoordinator` | `src/dsp/` | Non-RT timer, RT lookup | Own the sessions, publish the snapshot the RT thread reads, drain the queues |
| `RecordingSession` (`AudioRecordingSession`, `MidiRecordingSession`) | `src/dsp/` | RT write, non-RT drain | Lock-free single-producer single-consumer queue per track |
| `RecordingAudioPacket`, `RecordingMidiPacket` | `src/dsp/` | RT write, non-RT read | One block of recorded data with its timeline position |
| `RecordingMaterializer` | `src/bootstrap/` | Non-RT | Turn packets into clips and clip objects |
| `RecordingMode` | `src/bootstrap/` | | Where the next clip of a take goes after an interruption |
| `ProjectSession` | `src/frontends/gui/backend/` | Non-RT | Wire the parts together: the recording callback, arm and disarm, the clip creators |

## Data Flow

```mermaid
sequenceDiagram
    participant TP as TrackProcessor
    participant CB as Recording callback
    participant RC as RecordingCoordinator
    participant SES as RecordingSession
    participant RM as RecordingMaterializer

    Note over TP,SES: Each processing block
    TP->>TP: Split at the punch points
    TP->>CB: Position, transport and input data of each range
    CB->>RC: session_for_track(track)
    RC-->>CB: session (atomic snapshot read)
    CB->>SES: write(position, transport_recording, data)

    Note over RC,RM: Every 100 ms
    RC->>SES: drain_pending()
    SES-->>RC: packets
    RC->>RM: audioDataReady(track, packets) or midiDataReady(track, packets)
    RM->>RM: Create or extend the clip and its objects

    Note over RC,RM: Transport pauses
    RC->>RC: finalizeAllSessions()
    RC->>RM: recordingSessionEnded
    RM->>RM: undo_stack.endMacro()
```

### Step by step

1. **Input capture.** `AudioInputProcessor` copies the channels of the hardware input into its output ports. `MidiInputProcessor` drains the events of its `MidiDeviceBuffer` into its MIDI output port. `ProjectGraphBuilder` connects these ports to the tracks whose input selection names them (see [Input routing](#input-routing)).

2. **Recording conditions.** At the end of each block, `TrackProcessor` records when the transport rolls, the recording preroll has elapsed, the track has the `Recording` capability and the track is armed for recording. The session captures whether or not recording is on. Each packet carries the record state in `transport_recording`, and the materializer uses only the packets with it on.

3. **Punch splitting.** `handle_recording()` splits the block at the punch in and punch out positions. With punch recording on, it passes only the ranges inside the punch window to the callback.

4. **Recording callback.** `Project` holds one `RecordingCallbackRT` for all tracks. `ProjectSession` installs it. The callback looks up the session of the track with `RecordingCoordinator::session_for_track()` and calls `write()` on it. The headless host installs a callback that does nothing.

5. **Session write (RT).** `write()` copies the data into a pre-allocated slot and pushes the slot index on the queue. A full queue drops the packet and counts it in `dropped_packets()`.

6. **Drain.** While sessions exist, a 100 ms `QTimer` runs `process_pending()`. It calls `drain_pending()` on each session and emits `audioDataReady` or `midiDataReady` for each track with data.

7. **Materialize.** An audio packet creates an `AudioClip` through the `audio_clip` creator, or appends its frames to the `FileAudioSource` of the clip being recorded. A MIDI packet creates a `MidiClip` through the `midi_clip` creator, or a `ChordClip` on a chord track through the `chord_clip` creator. Note-on and note-off pairs become `MidiNote` objects. Control change, pitch bend, channel and poly aftertouch and program change become `MidiControlEvent` objects. On a chord track, a note-on adds a `ChordObject` for the chord assigned to that note.

8. **Finalization.** When the transport pauses, `ProjectSession` calls `finalizeAllSessions()`. The coordinator drains the sessions, emits the last packets and emits `recordingSessionEnded`. The materializer completes the notes that received no note-off, flushes the pending tail of each audio clip and ends the undo macro. The sessions return to the `Armed` state and take data again when the transport rolls. Disarming the last track also ends the take.

## Input routing

Each track's input is stored in `ProjectUiState`. Device names and channel indices belong to one machine, so they would be meaningless in a project copied to another machine. An audio track has an `AudioInputSelection` with a device name, the first channel and whether the input is stereo. A MIDI track has a `MidiInputSelection` with a device identifier. `ProjectGraphBuilder` resolves the selections to port connections when it builds the graph. A selection whose device is not present produces no connection and no error.

## Punch Recording and Preroll

`TrackProcessor::handle_recording()` splits each block at the punch in and punch out positions. Only the ranges inside the punch window reach the recording callback. The transport's `has_recording_preroll_frames_remaining()` gate holds recording back until the preroll has elapsed, for example a one-bar count-in.

The graph splits each block at the loop boundaries, so one block never crosses a loop point. A loop jump shows up as a position gap between two consecutive packets.

## Recording Modes

A take is interrupted when the recorded position jumps, by a loop jump, by leaving and re-entering the punch window, or by a pause followed by a roll. The packet position then differs from the end of the previous packet. The materializer finishes the current clip and starts a new one. `RecordingMode` decides where the new clip goes:

- `Takes`: the new clip goes into the next lane.
- `TakesMuted`: as `Takes`, and the previous clip of the take is muted.
- `OverwriteEvents` and `MergeEvents`: not implemented. The materializer logs a warning and continues like `Takes`.

A clip always goes on the last lane of the track. The requested lane index applies only when it lies past the end of the lane list, so successive takes append lanes.

The mode comes from the `recordingMode` application setting. `ProjectSession` maps the setting value to `RecordingMode` and hands the lookup to the materializer as a function. `RecordSplitButton.qml` offers the two takes modes on the record button and reads the enum as `TransportController.RecordingMode`.

## Monitoring

`TrackProcessor` has a monitor parameter with the modes `Off`, `On` and `Auto`. With `On`, and with `Auto` on an armed track, the processor mixes the stereo input into the stereo output of the track. With the mono option on, the left input feeds both output channels. Track types without a monitor parameter always pass their input to the output.

## Thread Safety

### RT / Non-RT Boundary

| Mechanism | Purpose | Location |
|-----------|---------|----------|
| `std::atomic<RtSnapshot *>` | Lock-free session lookup from the RT thread | `RecordingCoordinator` |
| `farbot::fifo` (SPSC) | Lock-free transfer of the slot indices | `RecordingSession` |
| Two-phase deferred deletion | Safe lifetime of the snapshots | `RecordingCoordinator` |
| `std::atomic<State>` | Rejects writes after `finalize()` | `RecordingSession` |

### Thread Contracts

`RecordingSession`: `write()` runs on the audio thread only. `drain_pending()` runs on the timer thread only. `finalize()` runs on any thread. `reset()` runs on any thread and must not overlap `write()` or `drain_pending()`.

`RecordingCoordinator`: `arm_track()`, `disarm_track()` and `finalizeAllSessions()` run on the non-RT thread. `session_for_track()` is safe to call from several RT threads at once. `process_pending()` may be called by hand only while no RT processing runs, for example with the engine stopped.

### Snapshot Pattern

The coordinator keeps a heap-allocated map from track to session behind an atomic pointer. RT threads read it with an atomic load, and several DSP graph nodes can read at the same time. The non-RT thread publishes a new map with an atomic exchange after each arm or disarm.

Old snapshots are deleted in two steps:

1. `publish_snapshot()` moves the previous snapshot to `pending_snapshot_deletion_`.
2. The next `process_pending()` or `finalizeAllSessions()` moves it to `old_snapshots_`, which destroys the snapshot it held before.

A retired snapshot therefore lives for at least two drain intervals (200 ms), longer than any audio callback.

### Session State Machine

```mermaid
stateDiagram-v2
    [*] --> Armed: arm_track()
    Armed --> Capturing: first write()
    Capturing --> Finalizing: finalize()
    Finalizing --> Armed: reset() (transport rolls again)
    Armed --> [*]: disarm_track()
    Finalizing --> [*]: disarm_track()
```

`finalize()` only sets the flag, so it is safe during a write. The write in progress completes, and later writes return without copying. `disarm_track()` finalizes the session first. The coordinator drains the remaining packets of the session on its next pass, then deletes the session.

### Session Queues

Each session has pre-allocated packet slots, sized for the block length of the engine, and room for 1024 pending packets. `prepare_for_processing()` grows the slots when the block length increases. The audio thread writes a slot and pushes its index on the queue. The timer thread pops the indices and copies the slots into packets.

## Undo Integration

One undo macro, named `Record`, wraps a whole take across all tracks. It starts when the materializer creates the first clip of the take and ends when `recordingSessionEnded` arrives. `ProjectSession` creates every clip, note and control event through an operation and every chord object through `ArrangerObjectCreator`. Each goes in with an add command, so one undo step removes the take.

Before the macro opens, the materializer commits the open group of the undo history with `TransactionTracker::commit_all()`, whichever caller began it. A plain macro inside an open group keeps that group from ending.

```
first clip of the take     commit_all() (a gesture or a transaction that is open)
                             beginMacro("Record")
                             AddArrangerObjectCommand (track A, clip 1)
                             AddArrangerObjectCommand (track A, clip 2, after a loop jump)
                             AddArrangerObjectCommand (track B, clip 1)
recordingSessionEnded      endMacro()
```

The `recordingSessionEnded` signal of the coordinator ends the macro, so a take that spans several tracks ends once.

## Key Source Files

| File | Description |
|------|-------------|
| `src/dsp/audio_input_processor.h` | Hardware audio bridge into the DSP graph |
| `src/dsp/midi_input_processor.h` | Hardware MIDI bridge into the DSP graph |
| `src/structure/tracks/track_processor.h` | Recording conditions, punch splitting and the callback call |
| `src/structure/project/project.h` | `install_recording_callback()` |
| `src/structure/project/project_graph_builder.cpp` | Connects the input processors to the tracks |
| `src/structure/project/project_ui_state.h` | Stores the input selections of the tracks |
| `src/dsp/recording_session.h` | The session template and its queue |
| `src/dsp/recording_audio_packet.h` | One block of recorded audio |
| `src/dsp/recording_midi_packet.h` | One block of recorded MIDI events |
| `src/dsp/recording_coordinator.h` | Sessions, RT snapshot and drain timer |
| `src/bootstrap/recording_materializer.h` | Packets to clips and clip objects |
| `src/bootstrap/recording_mode.h` | The recording modes |
| `src/operations/arranger_object_operations.h` | The operations that add the recorded clips, notes and control events |
| `src/frontends/gui/backend/arranger_object_creator.h` | The chord objects of a recorded take |
| `src/frontends/gui/backend/project_session.cpp` | Composition root: wires the components together |
| `src/frontends/gui/qml/components/RecordSplitButton.qml` | Recording mode selection on the record button |

## Tests

| Test | Covers |
|------|--------|
| `tests/unit/dsp/recording_coordinator_test.cpp` | Arm and disarm, session lookup, finalization |
| `tests/unit/dsp/recording_session_test.cpp` | Queue writes, drains, overflow and state transitions |
| `tests/unit/bootstrap/recording_materializer_test.cpp` | Clip creation, discontinuities, recording modes, notes and chord objects |
| `tests/integration/recording_pipeline_test.cpp` | Audio, MIDI and mixed recording through a running engine, with the undo stack |
