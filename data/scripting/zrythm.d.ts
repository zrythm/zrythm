// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

// TypeScript declarations of the script surface of Zrythm: the global
// object `zrythm` with one method per operation, and `zrythm.call`.
// zrythm-operation-dump writes this file from the operation registry.

/** Asynchronous work an operation started. The call returned when the work started, and the work ends later. */
interface ZrythmJob {
  /** The id of the job, a UUID. */
  id: string;
  /** The id of the operation that started the job, "group.function". */
  kind: string;
  /** "running", "succeeded", "failed" or "canceled". */
  state: "running" | "succeeded" | "failed" | "canceled";
  /** Why the job failed. Present when the state is "failed". */
  error?: string;
}

/** The report of an operation call. */
interface ZrythmOperationReport {
  /** "applied", "refused" or "error". */
  status: "applied" | "refused" | "error";
  /** Why the operation refused or failed. Absent when it was applied. */
  message?: string;
  /** Why the operation refused. Present when the status is "refused". */
  refusal_kind?: string;
  /** The result of a query, or extra data of the operation. */
  result?: unknown;
  /** The texts of the commands the operation pushed. */
  command_texts: string[];
  /** The objects the operation changed or moved in the history. */
  affected_objects: { uuid: string; kind: string }[];
  /** The project revision before and after the call. */
  revision_before: number;
  revision_after: number;
  /** The job the report refers to: the asynchronous work the call
   * started, or the job a query was asked about. */
  job?: ZrythmJob;
}

/** The arguments of `track.set_name`. */
interface ZrythmTrackSetNameArgs {
  /** UUID of the track to rename */
  track: string;
  /** New track name (1 to 128 bytes) */
  new_name: string;
}

/** The arguments of `track.set_color`. */
interface ZrythmTrackSetColorArgs {
  /** UUID of the track */
  track: string;
  /** New color as a hex string, e.g. "#ff5588" */
  color: string;
}

/** The arguments of `track.unset_color`. */
interface ZrythmTrackUnsetColorArgs {
  /** UUID of the track */
  track: string;
}

/** The arguments of `track.set_comment`. */
interface ZrythmTrackSetCommentArgs {
  /** UUID of the track */
  track: string;
  /** New comment (0 to 4096 bytes); an empty string clears it */
  comment: string;
}

/** The arguments of `track.set_timebase`. */
interface ZrythmTrackSetTimebaseArgs {
  /** UUID of the track */
  track: string;
  /** New timebase override */
  timebase: "Musical" | "Absolute";
}

/** The arguments of `track.route`. */
interface ZrythmTrackRouteArgs {
  /** UUID of the track to route */
  track: string;
  /** UUID of the routing target */
  target: string;
}

/** The arguments of `track.unroute`. */
interface ZrythmTrackUnrouteArgs {
  /** UUID of the track to unroute */
  track: string;
}

/** The arguments of `track.move`. */
interface ZrythmTrackMoveArgs {
  /** UUIDs of the tracks to move (1 to 1000) */
  tracks: string[];
  /** Position of the first moved track in the current track list, counting from 0 */
  target_position: number;
  /** UUID of the folder track the moved tracks become children of; absent keeps the enclosing folder of the target position */
  target_folder?: string;
}

/** The arguments of `track.remove`. */
interface ZrythmTrackRemoveArgs {
  /** UUIDs of the tracks to remove (1 to 1000) */
  tracks: string[];
}

/** The arguments of `track.remove_lane`. */
interface ZrythmTrackRemoveLaneArgs {
  /** UUID of the track lane */
  lane: string;
}

/** The arguments of `track.copy`. */
interface ZrythmTrackCopyArgs {
  /** UUIDs of the tracks to copy (1 to 1000) */
  tracks: string[];
}

/** The arguments of `track.cut`. */
interface ZrythmTrackCutArgs {
  /** UUIDs of the tracks to cut (1 to 1000) */
  tracks: string[];
}

/** The arguments of `track.paste`. */
interface ZrythmTrackPasteArgs {
  /** Position of the first pasted track in the current track list, counting from 0; absent appends the tracks to the end */
  target_position?: number;
}

/** The arguments of `track.duplicate`. */
interface ZrythmTrackDuplicateArgs {
  /** UUIDs of the tracks to duplicate (1 to 1000) */
  tracks: string[];
}

/** The arguments of `track.add_send`. */
interface ZrythmTrackAddSendArgs {
  /** UUID of the track */
  track: string;
  /** Whether the send taps before the fader */
  is_prefader: boolean;
}

/** The arguments of `track.remove_send`. */
interface ZrythmTrackRemoveSendArgs {
  /** UUID of the track that owns the send */
  track: string;
  /** UUID of the send */
  send: string;
}

/** The arguments of `track.set_send_prefader`. */
interface ZrythmTrackSetSendPrefaderArgs {
  /** UUID of the send */
  send: string;
  /** Whether the send taps before the fader */
  is_prefader: boolean;
}

/** The arguments of `track.set_send_target_track`. */
interface ZrythmTrackSetSendTargetTrackArgs {
  /** UUID of the track that owns the send */
  track: string;
  /** UUID of the send */
  send: string;
  /** UUID of the destination track */
  target_track: string;
}

/** The arguments of `track.set_send_target_port`. */
interface ZrythmTrackSetSendTargetPortArgs {
  /** UUID of the track that owns the send */
  track: string;
  /** UUID of the send */
  send: string;
  /** UUID of the destination sidechain port */
  target_port: string;
}

/** The arguments of `track.clear_send_target`. */
interface ZrythmTrackClearSendTargetArgs {
  /** UUID of the track that owns the send */
  track: string;
  /** UUID of the send */
  send: string;
}

/** The arguments of `track.add`. */
interface ZrythmTrackAddArgs {
  /** Type of track to add */
  type: "Instrument" | "Audio" | "Master" | "Chord" | "Marker" | "AudioBus" | "AudioGroup" | "Midi" | "MidiBus" | "MidiGroup" | "Folder";
}

/** The arguments of `track.list`. */
interface ZrythmTrackListArgs {
  /** Maximum number of tracks to return */
  limit?: number;
  /** Opaque pagination cursor from a previous response's next_cursor */
  cursor?: string;
}

/** The arguments of `track.get`. */
interface ZrythmTrackGetArgs {
  /** UUID of the track */
  track: string;
}

/** The arguments of `marker.add`. */
interface ZrythmMarkerAddArgs {
  /** UUID of the marker track */
  track: string;
  /** Name of the marker (1 to 128 bytes) */
  name: string;
  /** Position on the timeline in ticks; 960 ticks per quarter note */
  ticks: number;
}

/** The arguments of `tempo.add`. */
interface ZrythmTempoAddArgs {
  /** Position on the timeline in ticks; 960 ticks per quarter note */
  ticks: number;
  /** Tempo of the event in beats per minute (1 to 1000) */
  bpm: number;
  /** Curve from this event to the next one */
  curve_type: "Constant" | "Linear";
}

/** The arguments of `tempo.add_time_signature`. */
interface ZrythmTempoAddTimeSignatureArgs {
  /** Position on the timeline in ticks; 960 ticks per quarter note */
  ticks: number;
  /** Number of beats per bar (1 to 255) */
  numerator: number;
  /** Note value of one beat: a power of two from 1 to 128 */
  denominator: number;
}

/** The arguments of `tempo.set_base_bpm`. */
interface ZrythmTempoSetBaseBpmArgs {
  /** Tempo from tick 0 up to the first tempo event, in beats per minute (1 to 1000) */
  bpm: number;
}

/** The arguments of `tempo.set_base_time_signature`. */
interface ZrythmTempoSetBaseTimeSignatureArgs {
  /** Number of beats per bar from tick 0 up to the first time signature event (1 to 255); keeps the current value when absent */
  numerator?: number;
  /** Note value of one beat from tick 0 up to the first time signature event: a power of two from 1 to 128; keeps the current value when absent */
  denominator?: number;
}

/** The arguments of `tempo.set_tempo`. */
interface ZrythmTempoSetTempoArgs {
  /** UUID of the tempo event */
  tempo_event: string;
  /** Tempo of the event in beats per minute (1 to 1000) */
  bpm: number;
}

/** The arguments of `tempo.set_curve`. */
interface ZrythmTempoSetCurveArgs {
  /** UUID of the tempo event */
  tempo_event: string;
  /** Curve from the event to the next one */
  curve: "Constant" | "Linear";
}

/** The arguments of `tempo.set_time_signature`. */
interface ZrythmTempoSetTimeSignatureArgs {
  /** UUID of the time signature event */
  time_signature_event: string;
  /** Number of beats per bar (1 to 255); keeps the current value when absent */
  numerator?: number;
  /** Note value of one beat: a power of two from 1 to 128; keeps the current value when absent */
  denominator?: number;
}

/** The arguments of `clip.add_midi`. */
interface ZrythmClipAddMidiArgs {
  /** UUID of the track, the lane or the clip slot that receives the clip */
  owner: string;
  /** Start of the clip on the timeline in ticks; 960 ticks per quarter note. 0 when absent; a clip slot takes none */
  ticks?: number;
  /** Length of the clip in ticks; 960 ticks per quarter note. When absent, the clip ends at its last note when notes are given, and otherwise gets the length of the last object created on the timeline (an application setting) */
  length_ticks?: number;
  /** Notes of the clip, each with its start and its length in ticks from the start of the clip */
  notes?: { length_ticks: number; midi_channel: number; pitch: number; start_ticks: number; velocity: number }[];
  /** Name of the clip (0 to 1024 bytes); the track names the clip when it is absent or empty */
  name?: string;
}

/** The arguments of `clip.add_audio`. */
interface ZrythmClipAddAudioArgs {
  /** UUID of the track, the lane or the clip slot that receives the clip */
  owner: string;
  /** Start of the clip on the timeline in ticks; 960 ticks per quarter note. 0 when absent; a clip slot takes none */
  ticks?: number;
  /** Path of the audio file the clip plays; the clip has no audio when absent */
  path?: string;
}

/** The arguments of `clip.add_chord`. */
interface ZrythmClipAddChordArgs {
  /** UUID of the chord track */
  track: string;
  /** Position of the clip on the timeline in ticks; 960 ticks per quarter note */
  ticks: number;
  /** Length of the clip in ticks; 960 ticks per quarter note. The length of the last object created on the timeline (an application setting) when absent */
  length_ticks?: number;
  /** Chord objects of the clip, each with its position in ticks from the start of the clip */
  chords?: ({ bass_note?: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B"; chord_accent: "None" | "Seventh" | "MajorSeventh" | "FlatNinth" | "Ninth" | "SharpNinth" | "Eleventh" | "FlatFifthSharpEleventh" | "SharpFifthFlatThirteenth" | "SixthThirteenth"; chord_type: "None" | "Major" | "Minor" | "Diminished" | "SuspendedFourth" | "SuspendedSecond" | "Augmented" | "Custom"; inversion: number; root_note: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B"; ticks: number })[];
}

/** The arguments of `clip.add_automation`. */
interface ZrythmClipAddAutomationArgs {
  /** UUID of the track that owns the automation track */
  track: string;
  /** UUID of the automation track */
  automation_track: string;
  /** Position of the clip on the timeline in ticks; 960 ticks per quarter note */
  ticks: number;
  /** Length of the clip in ticks; 960 ticks per quarter note. The length of the last object created on the timeline (an application setting) when absent */
  length_ticks?: number;
  /** Automation points of the clip, each with its position in ticks from the start of the clip and its value */
  points?: { ticks: number; value: number }[];
}

/** The arguments of `clip.resize_loop`. */
interface ZrythmClipResizeLoopArgs {
  /** UUIDs of the clips to resize (1 to 100000) */
  clips: string[];
  /** The edge that moves: Start or End */
  edge: "Start" | "End";
  /** Number of ticks to make each clip longer by; a negative number makes it shorter; 960 ticks per quarter note */
  ticks: number;
}

/** The arguments of `clip.resize_fade`. */
interface ZrythmClipResizeFadeArgs {
  /** UUIDs of the audio clips whose fades change (1 to 100000) */
  clips: string[];
  /** The fade that changes: Start for the fade-in, End for the fade-out */
  edge: "Start" | "End";
  /** Number of ticks to make the fade longer by; a negative number makes it shorter; 960 ticks per quarter note */
  ticks: number;
}

/** The arguments of `clip.set_fade_curve`. */
interface ZrythmClipSetFadeCurveArgs {
  /** UUIDs of the audio clips whose fade curve changes (1 to 100000) */
  clips: string[];
  /** The fade whose curve changes: Start for the fade-in, End for the fade-out */
  edge: "Start" | "End";
  /** Curve algorithm; keeps the current value when absent */
  curve_algorithm?: "Exponent" | "SuperEllipse" | "Vital" | "Pulse" | "Logarithmic";
  /** Curviness of the curve, from -1 to 1; keeps the current value when absent */
  curviness?: number;
}

/** The arguments of `clip.set_color`. */
interface ZrythmClipSetColorArgs {
  /** UUIDs of the clips (1 to 100000) */
  clips: string[];
  /** New color as a hex string, e.g. "#ff5588" */
  color: string;
}

/** The arguments of `clip.unset_color`. */
interface ZrythmClipUnsetColorArgs {
  /** UUIDs of the clips (1 to 100000) */
  clips: string[];
}

/** The arguments of `clip.set_timebase`. */
interface ZrythmClipSetTimebaseArgs {
  /** UUIDs of the clips (1 to 100000) */
  clips: string[];
  /** New timebase override */
  timebase: "Musical" | "Absolute";
}

/** The arguments of `clip.clear_timebase`. */
interface ZrythmClipClearTimebaseArgs {
  /** UUIDs of the clips (1 to 100000) */
  clips: string[];
}

/** The arguments of `clip.set_timestretch_mode`. */
interface ZrythmClipSetTimestretchModeArgs {
  /** UUIDs of the audio clips (1 to 100000) */
  clips: string[];
  /** New timestretch mode (Repitch is not supported yet) */
  mode: "Beats" | "Monophonic" | "Polyphonic" | "Repitch";
}

/** The arguments of `clip.set_loop_points`. */
interface ZrythmClipSetLoopPointsArgs {
  /** UUID of the clip */
  clip: string;
  /** Start of playback in content ticks; keeps the current value when absent; 960 ticks per quarter note */
  clip_start_ticks?: number;
  /** Start of the loop in content ticks; keeps the current value when absent; 960 ticks per quarter note */
  loop_start_ticks?: number;
  /** End of the loop in content ticks; keeps the current value when absent; 960 ticks per quarter note */
  loop_end_ticks?: number;
}

/** The arguments of `clip.reset_loop_points`. */
interface ZrythmClipResetLoopPointsArgs {
  /** UUID of the clip */
  clip: string;
}

/** Fade the audio in from silence along a curve */
interface ZrythmClipAddAudioTransformArgsTransformFadeIn {
  /** Curve algorithm */
  curve_algorithm?: "Exponent" | "SuperEllipse" | "Vital" | "Pulse" | "Logarithmic";
  /** Curve bend */
  curviness?: number;
  kind: "fade_in";
}

/** Fade the audio out to silence along a curve */
interface ZrythmClipAddAudioTransformArgsTransformFadeOut {
  /** Curve algorithm */
  curve_algorithm?: "Exponent" | "SuperEllipse" | "Vital" | "Pulse" | "Logarithmic";
  /** Curve bend */
  curviness?: number;
  kind: "fade_out";
}

/** Affected range in ticks from the start of the clip; covers the clip's full audio source when absent */
interface ZrythmClipAddAudioTransformArgsRange {
  /** End of the range in ticks from the start of the clip (exclusive); must be greater than start_ticks */
  end_ticks: number;
  /** Start of the range in ticks from the start of the clip; 960 ticks per quarter note */
  start_ticks: number;
}

/** The arguments of `clip.add_audio_transform`. */
interface ZrythmClipAddAudioTransformArgs {
  /** UUID of the audio clip */
  clip: string;
  /** Audio transform to append, with its kind and options */
  transform: { kind: "invert_polarity" } | { kind: "reverse" } | { kind: "normalize_peak" } | { kind: "normalize_rms" } | ZrythmClipAddAudioTransformArgsTransformFadeIn | ZrythmClipAddAudioTransformArgsTransformFadeOut;
  /** Affected range in ticks from the start of the clip; covers the clip's full audio source when absent */
  range?: ZrythmClipAddAudioTransformArgsRange;
}

/** The arguments of `clip.move_audio_transform`. */
interface ZrythmClipMoveAudioTransformArgs {
  /** UUID of the audio clip */
  clip: string;
  /** Zero-based current index of the transform entry */
  from_index: number;
  /** Zero-based target index for the transform entry */
  to_index: number;
}

/** The arguments of `clip.remove_audio_transform`. */
interface ZrythmClipRemoveAudioTransformArgs {
  /** UUID of the audio clip */
  clip: string;
  /** Zero-based index of the transform entry to remove */
  index: number;
}

/** The arguments of `clip.set_audio_transform_enabled`. */
interface ZrythmClipSetAudioTransformEnabledArgs {
  /** UUID of the audio clip */
  clip: string;
  /** Zero-based index of the transform entry */
  index: number;
  /** Whether the transform entry is applied when the clip is rendered */
  enabled: boolean;
}

/** The arguments of `clip.bake_audio`. */
interface ZrythmClipBakeAudioArgs {
  /** UUID of the audio clip */
  clip: string;
}

/** The arguments of `clip.split_contents`. */
interface ZrythmClipSplitContentsArgs {
  /** UUID of the MIDI clip or chord clip */
  clip: string;
  /** Content position to split at, in content ticks of the clip; 960 ticks per quarter note */
  ticks: number;
}

/** The arguments of `clip.paste_contents`. */
interface ZrythmClipPasteContentsArgs {
  /** UUID of the MIDI, automation or chord clip */
  clip: string;
  /** Content position where the copied group's earliest object lands, in ticks from the start of the clip; 960 ticks per quarter note */
  ticks: number;
}

/** The arguments of `scale.add`. */
interface ZrythmScaleAddArgs {
  /** UUID of the chord track */
  track: string;
  /** Position of the scale object on the timeline in ticks; 960 ticks per quarter note */
  ticks: number;
  /** Root note of the scale */
  root_note: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B";
  /** Type of the scale */
  scale_type: "Chromatic" | "Major" | "Minor" | "Ionian" | "Dorian" | "Phrygian" | "Lydian" | "Mixolydian" | "Aeolian" | "Locrian" | "MelodicMinor" | "HarmonicMinor" | "WholeTone" | "MajorPentatonic" | "MinorPentatonic" | "OctatonicHalfWhole" | "OctatonicWholeHalf" | "Acoustic" | "HarmonicMajor" | "PhrygianDominant" | "MajorLocrian" | "Algerian" | "Augmented" | "DoubleHarmonic" | "Chinese" | "Diminished" | "DominantDiminished" | "Egyptian" | "EightToneSpanish" | "Enigmatic" | "Geez" | "Hindu" | "Hirajoshi" | "HungarianGypsy" | "Insen" | "NeapolitanMajor" | "NeapolitanMinor" | "Oriental" | "RomanianMinor" | "Altered" | "Maqam" | "Yo" | "BebopLocrian" | "BebopDominant" | "BebopMajor" | "SuperLocrian" | "EnigmaticMinor" | "Composite" | "Bhairav" | "HungarianMinor" | "Persian" | "Iwato" | "Kumoi" | "Pelog" | "Prometheus" | "PrometheusNeapolitan" | "PrometheusLiszt" | "Balinese" | "Ragatodi" | "Japanese1" | "Japanese2" | "Blues" | "Flamenco" | "Gypsy" | "HalfDiminished" | "In" | "Istrian" | "LydianAugmented" | "Tritone" | "UkranianDorian";
}

/** The arguments of `scale.set`. */
interface ZrythmScaleSetArgs {
  /** UUID of the scale object */
  scale_object: string;
  /** Root note of the scale; keeps the current value when absent */
  root_note?: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B";
  /** Type of the scale; keeps the current value when absent */
  scale_type?: "Chromatic" | "Major" | "Minor" | "Ionian" | "Dorian" | "Phrygian" | "Lydian" | "Mixolydian" | "Aeolian" | "Locrian" | "MelodicMinor" | "HarmonicMinor" | "WholeTone" | "MajorPentatonic" | "MinorPentatonic" | "OctatonicHalfWhole" | "OctatonicWholeHalf" | "Acoustic" | "HarmonicMajor" | "PhrygianDominant" | "MajorLocrian" | "Algerian" | "Augmented" | "DoubleHarmonic" | "Chinese" | "Diminished" | "DominantDiminished" | "Egyptian" | "EightToneSpanish" | "Enigmatic" | "Geez" | "Hindu" | "Hirajoshi" | "HungarianGypsy" | "Insen" | "NeapolitanMajor" | "NeapolitanMinor" | "Oriental" | "RomanianMinor" | "Altered" | "Maqam" | "Yo" | "BebopLocrian" | "BebopDominant" | "BebopMajor" | "SuperLocrian" | "EnigmaticMinor" | "Composite" | "Bhairav" | "HungarianMinor" | "Persian" | "Iwato" | "Kumoi" | "Pelog" | "Prometheus" | "PrometheusNeapolitan" | "PrometheusLiszt" | "Balinese" | "Ragatodi" | "Japanese1" | "Japanese2" | "Blues" | "Flamenco" | "Gypsy" | "HalfDiminished" | "In" | "Istrian" | "LydianAugmented" | "Tritone" | "UkranianDorian";
}

/** The arguments of `note.add`. */
interface ZrythmNoteAddArgs {
  /** UUID of the MIDI clip */
  clip: string;
  /** Start of the note, in ticks from the start of the clip; 960 ticks per quarter note */
  ticks: number;
  /** Pitch of the note (0 to 127) */
  pitch: number;
  /** Length of the note in ticks; 960 ticks per quarter note. The length of the last object created in the editor (an application setting) when absent */
  length_ticks?: number;
  /** Velocity of the note (0 to 127) */
  velocity?: number;
  /** MIDI channel of the note (0 to 15) */
  midi_channel?: number;
}

/** The arguments of `note.transpose`. */
interface ZrythmNoteTransposeArgs {
  /** UUIDs of the MIDI notes to transpose (1 to 100000) */
  notes: string[];
  /** Number of semitones to raise the pitch of each note by; a negative number lowers it (-127 to 127) */
  semitones: number;
}

/** The arguments of `note.shift_velocities`. */
interface ZrythmNoteShiftVelocitiesArgs {
  /** UUIDs of the MIDI notes to shift (1 to 100000) */
  notes: string[];
  /** Number to add to each note's velocity (-127 to 127); each velocity is clamped to 0 to 127 */
  delta: number;
}

/** The arguments of `note.ramp_velocities`. */
interface ZrythmNoteRampVelocitiesArgs {
  /** UUIDs of the MIDI notes to ramp (1 to 100000) */
  notes: string[];
  /** Timeline position of the start of the ramp, in ticks; 960 ticks per quarter note */
  start_ticks: number;
  /** Velocity at the start of the ramp (0 to 127) */
  start_velocity: number;
  /** Timeline position of the end of the ramp, in ticks; 960 ticks per quarter note */
  end_ticks: number;
  /** Velocity at the end of the ramp (0 to 127) */
  end_velocity: number;
}

/** The arguments of `automation.add_point`. */
interface ZrythmAutomationAddPointArgs {
  /** UUID of the automation clip */
  clip: string;
  /** Position of the point, in ticks from the start of the clip; 960 ticks per quarter note */
  ticks: number;
  /** Value of the point, from 0 to 1 */
  value: number;
}

/** The arguments of `automation.shift_values`. */
interface ZrythmAutomationShiftValuesArgs {
  /** UUIDs of the automation points to shift (1 to 100000) */
  automation_points: string[];
  /** Number to add to the value of each point, from -1 to 1 */
  value: number;
}

/** The arguments of `automation.set_curve`. */
interface ZrythmAutomationSetCurveArgs {
  /** UUIDs of the automation points whose curve changes (1 to 100000) */
  automation_points: string[];
  /** Curve algorithm; keeps the current value when absent */
  curve_algorithm?: "Exponent" | "SuperEllipse" | "Vital" | "Pulse" | "Logarithmic";
  /** Curviness of the curve, from -1 to 1; keeps the current value when absent */
  curviness?: number;
}

/** The arguments of `automation.apply_function`. */
interface ZrythmAutomationApplyFunctionArgs {
  /** UUIDs of the automation points (1 to 100000); all points must belong to the same clip */
  automation_points: string[];
  /** Function to apply */
  function: "flip_horizontal" | "flip_vertical" | "flatten";
}

/** The arguments of `chord.add`. */
interface ZrythmChordAddArgs {
  /** UUID of the chord clip */
  clip: string;
  /** Position of the chord, in ticks from the start of the clip; 960 ticks per quarter note */
  ticks: number;
  /** Root note of the chord */
  root_note: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B";
  /** Type of the chord */
  chord_type: "None" | "Major" | "Minor" | "Diminished" | "SuspendedFourth" | "SuspendedSecond" | "Augmented" | "Custom";
  /** Accent of the chord */
  chord_accent: "None" | "Seventh" | "MajorSeventh" | "FlatNinth" | "Ninth" | "SharpNinth" | "Eleventh" | "FlatFifthSharpEleventh" | "SharpFifthFlatThirteenth" | "SixthThirteenth";
  /** Bass note of the chord; the chord has none when absent */
  bass_note?: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B";
  /** Inversion of the chord (-16 to 16) */
  inversion: number;
}

/** The arguments of `chord.set_descriptor`. */
interface ZrythmChordSetDescriptorArgs {
  /** UUIDs of the chord objects (1 to 100000) */
  chord_objects: string[];
  /** Root note of the chord */
  root_note: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B";
  /** Type of the chord */
  chord_type: "None" | "Major" | "Minor" | "Diminished" | "SuspendedFourth" | "SuspendedSecond" | "Augmented" | "Custom";
  /** Accent of the chord */
  chord_accent: "None" | "Seventh" | "MajorSeventh" | "FlatNinth" | "Ninth" | "SharpNinth" | "Eleventh" | "FlatFifthSharpEleventh" | "SharpFifthFlatThirteenth" | "SixthThirteenth";
  /** Bass note of the chord; the chord has none when absent */
  bass_note?: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B";
  /** Inversion of the chord (-16 to 16) */
  inversion: number;
}

/** The arguments of `midi.add_control_event`. */
interface ZrythmMidiAddControlEventArgs {
  /** UUID of the MIDI clip */
  clip: string;
  /** Position of the event, in ticks from the start of the clip; 960 ticks per quarter note */
  ticks: number;
  /** Type of the event */
  event_type: "ControlChange" | "PitchBend" | "ChannelPressure" | "PolyKeyPressure" | "ProgramChange";
  /** MIDI channel of the event (0 to 15) */
  channel: number;
  /** Controller number of the event (0 to 127) */
  controller: number;
  /** Value of the event (0 to 127; 0 to 16383 for a pitch bend) */
  value: number;
}

/** Interpolate note velocities across a curve */
interface ZrythmMidiApplyFunctionArgsFunctionCrescendo {
  /** Curve algorithm */
  curve_algorithm?: "Exponent" | "SuperEllipse" | "Vital" | "Pulse" | "Logarithmic";
  /** Curve bend (-1 to 1) */
  curviness?: number;
  /** Velocity of the last note (1 to 127) */
  end_velocity?: number;
  kind: "crescendo";
  /** Velocity of the first note (1 to 127) */
  start_velocity?: number;
}

/** Add a grace note before or after each note */
interface ZrythmMidiApplyFunctionArgsFunctionFlam {
  kind: "flam";
  /** Grace note offset in milliseconds (-100 to 100) */
  time_ms?: number;
  /** Velocity of the grace notes (1 to 127) */
  velocity?: number;
}

/** Spread note onsets over time by pitch following a curve */
interface ZrythmMidiApplyFunctionArgsFunctionStrum {
  /** Whether to spread from lowest to highest pitch */
  ascending?: boolean;
  /** Curve algorithm */
  curve_algorithm?: "Exponent" | "SuperEllipse" | "Vital" | "Pulse" | "Logarithmic";
  /** Curve bend (-1 to 1) */
  curviness?: number;
  kind: "strum";
  /** Total strum duration in milliseconds (1 to 200) */
  time_ms?: number;
}

/** The arguments of `midi.apply_function`. */
interface ZrythmMidiApplyFunctionArgs {
  /** UUIDs of the MIDI notes (1 to 100000); all notes must belong to the same clip */
  notes: string[];
  /** Function to apply and its parameters */
  function: ZrythmMidiApplyFunctionArgsFunctionCrescendo | ZrythmMidiApplyFunctionArgsFunctionFlam | { kind: "flip_horizontal" } | { kind: "flip_vertical" } | { kind: "legato" } | { kind: "portato" } | { kind: "staccato" } | ZrythmMidiApplyFunctionArgsFunctionStrum;
}

/** The arguments of `clip.get`. */
interface ZrythmClipGetArgs {
  /** UUID of the clip */
  clip: string;
  /** Maximum number of objects to return */
  limit?: number;
  /** Opaque pagination cursor from a previous response's next_cursor */
  cursor?: string;
}

/** The arguments of `marker.list`. */
interface ZrythmMarkerListArgs {
  /** Maximum number of markers to return */
  limit?: number;
  /** Opaque pagination cursor from a previous response's next_cursor */
  cursor?: string;
}

/** The arguments of `scale.list`. */
interface ZrythmScaleListArgs {
  /** Maximum number of scale objects to return */
  limit?: number;
  /** Opaque pagination cursor from a previous response's next_cursor */
  cursor?: string;
}

/** The arguments of `tempo.list`. */
interface ZrythmTempoListArgs {
  /** Maximum number of events to return */
  limit?: number;
  /** Opaque pagination cursor from a previous response's next_cursor */
  cursor?: string;
}

/** The arguments of `arranger.remove`. */
interface ZrythmArrangerRemoveArgs {
  /** UUIDs of the arranger objects to remove (1 to 100000) */
  objects: string[];
}

/** The arguments of `arranger.move`. */
interface ZrythmArrangerMoveArgs {
  /** UUIDs of the arranger objects to move (1 to 100000) */
  objects: string[];
  /** Number of ticks to move each object by, positive or negative; 960 ticks per quarter note */
  ticks: number;
}

/** The arguments of `arranger.resize`. */
interface ZrythmArrangerResizeArgs {
  /** UUIDs of the clips or MIDI notes to resize (1 to 100000) */
  objects: string[];
  /** The edge that moves: Start or End */
  edge: "Start" | "End";
  /** Number of ticks to make each object longer by; a negative number makes it shorter; 960 ticks per quarter note */
  ticks: number;
}

/** The arguments of `arranger.split`. */
interface ZrythmArrangerSplitArgs {
  /** UUIDs of the clips, MIDI notes or chord objects to split (1 to 100000) */
  objects: string[];
  /** Timeline position to split at, in ticks; 960 ticks per quarter note */
  ticks: number;
}

/** The arguments of `arranger.split_timeline`. */
interface ZrythmArrangerSplitTimelineArgs {
  /** Timeline position to split at, in ticks; 960 ticks per quarter note */
  ticks: number;
}

/** The arguments of `arranger.duplicate`. */
interface ZrythmArrangerDuplicateArgs {
  /** UUIDs of the arranger objects to duplicate (1 to 100000) */
  objects: string[];
  /** Optional tick offset for the duplicates; 960 ticks per quarter note. When absent, shifts by the group's span (or one bar when zero span) and requires all objects to share one position space (the timeline, or the same clip) */
  ticks?: number;
}

/** The arguments of `arranger.copy`. */
interface ZrythmArrangerCopyArgs {
  /** UUIDs of the arranger objects to copy (1 to 100000) */
  objects: string[];
}

/** The arguments of `arranger.cut`. */
interface ZrythmArrangerCutArgs {
  /** UUIDs of the arranger objects to cut (1 to 100000) */
  objects: string[];
}

/** The arguments of `arranger.paste`. */
interface ZrythmArrangerPasteArgs {
  /** Timeline position where the copied group's earliest object lands, in ticks; 960 ticks per quarter note */
  ticks: number;
  /** Optional UUID of the target track for MIDI or audio clips */
  track?: string;
  /** Optional UUID of the target automation track for automation clips */
  automation_track?: string;
}

/** The arguments of `arranger.mute`. */
interface ZrythmArrangerMuteArgs {
  /** UUIDs of the arranger objects to mute (1 to 100000) */
  objects: string[];
}

/** The arguments of `arranger.unmute`. */
interface ZrythmArrangerUnmuteArgs {
  /** UUIDs of the arranger objects to unmute (1 to 100000) */
  objects: string[];
}

/** The arguments of `transport.set_playhead_position`. */
interface ZrythmTransportSetPlayheadPositionArgs {
  /** Target position in ticks; 960 ticks per quarter note */
  ticks: number;
  /** Whether the cue point moves with the playhead */
  set_cue_point: boolean;
}

/** The arguments of `port.connect`. */
interface ZrythmPortConnectArgs {
  /** UUID of the source (output) port */
  source: string;
  /** UUID of the destination (input) port */
  destination: string;
}

/** The arguments of `port.disconnect`. */
interface ZrythmPortDisconnectArgs {
  /** UUID of the source port */
  source: string;
  /** UUID of the destination port */
  destination: string;
}

/** The arguments of `port.set_connection_multiplier`. */
interface ZrythmPortSetConnectionMultiplierArgs {
  /** UUID of the source port */
  source: string;
  /** UUID of the destination port */
  destination: string;
  /** New strength (-2.0 to 2.0; CV destinations accept -1.0 to 1.0) */
  multiplier: number;
}

/** The arguments of `port.set_connection_enabled`. */
interface ZrythmPortSetConnectionEnabledArgs {
  /** UUID of the source port */
  source: string;
  /** UUID of the destination port */
  destination: string;
  /** Whether the connection processes signal */
  enabled: boolean;
}

/** The arguments of `parameter.set_value`. */
interface ZrythmParameterSetValueArgs {
  /** UUID of the processor parameter */
  parameter: string;
  /** New base value in the normalized 0.0-1.0 range */
  value: number;
}

/** The arguments of `parameter.set_value_live`. */
interface ZrythmParameterSetValueLiveArgs {
  /** UUID of the processor parameter */
  parameter: string;
  /** New base value in the normalized 0.0-1.0 range */
  value: number;
}

/** The arguments of `plugin.list`. */
interface ZrythmPluginListArgs {
  /** Maximum number of plugins to return */
  limit?: number;
  /** Opaque pagination cursor from a previous response's next_cursor */
  cursor?: string;
}

/** The arguments of `plugin.get`. */
interface ZrythmPluginGetArgs {
  /** UUID of the plugin */
  plugin: string;
}

/** The plugin to add: its format and its identifier, as plugin.list reports them */
interface ZrythmPluginAddArgsDescriptor {
  /** Where the copy to use is installed; the first installed copy is taken when absent */
  path_or_id?: string;
  /** The plugin format */
  protocol: "Internal" | "LV2" | "DSSI" | "LADSPA" | "VST" | "VST3" | "AudioUnit" | "SFZ" | "SF2" | "CLAP" | "JSFX";
  /** The identifier the format gives the plugin, such as an LV2 URI or a CLAP id */
  unique_id: string;
}

/** The arguments of `plugin.add`. */
interface ZrythmPluginAddArgs {
  /** The plugin to add: its format and its identifier, as plugin.list reports them */
  descriptor: ZrythmPluginAddArgsDescriptor;
  /** UUID of the track to add the plugin to; absent adds the plugin to a new track */
  track?: string;
  /** Position of the plugin in its group, counting from 0; absent puts it at the end */
  index?: number;
}

/** The arguments of `plugin.remove`. */
interface ZrythmPluginRemoveArgs {
  /** UUIDs of the plugins to remove (1 to 1000) */
  plugins: string[];
}

/** The arguments of `plugin.move`. */
interface ZrythmPluginMoveArgs {
  /** UUIDs of the plugins to move (1 to 1000) */
  plugins: string[];
  /** UUID of the track that holds the target group; absent names the rack of the modulators that belong to no track */
  track?: string;
  /** The group to move the plugins into: instrument, midi_fx, inserts or modulators */
  group: "instrument" | "midi_fx" | "inserts" | "modulators";
  /** Position of the first plugin in the target group, counting from 0; absent puts the plugins at the end */
  index?: number;
}

/** The arguments of `plugin.copy`. */
interface ZrythmPluginCopyArgs {
  /** UUIDs of the plugins to copy (1 to 1000) */
  plugins: string[];
}

/** The arguments of `plugin.cut`. */
interface ZrythmPluginCutArgs {
  /** UUIDs of the plugins to cut (1 to 1000) */
  plugins: string[];
}

/** The arguments of `plugin.paste`. */
interface ZrythmPluginPasteArgs {
  /** UUID of the track that holds the target group; absent names the rack of the modulators that belong to no track */
  track?: string;
  /** The group to paste the plugins into: instrument, midi_fx, inserts or modulators */
  group: "instrument" | "midi_fx" | "inserts" | "modulators";
  /** Position of the first plugin in the target group, counting from 0; absent puts the plugins at the end */
  index?: number;
}

/** The arguments of `plugin.duplicate`. */
interface ZrythmPluginDuplicateArgs {
  /** UUIDs of the plugins to duplicate (1 to 1000) */
  plugins: string[];
}

/** The plugin to add in place of the old one: its format and its identifier, as plugin.list reports them */
interface ZrythmPluginReplaceArgsDescriptor {
  /** Where the copy to use is installed; the first installed copy is taken when absent */
  path_or_id?: string;
  /** The plugin format */
  protocol: "Internal" | "LV2" | "DSSI" | "LADSPA" | "VST" | "VST3" | "AudioUnit" | "SFZ" | "SF2" | "CLAP" | "JSFX";
  /** The identifier the format gives the plugin, such as an LV2 URI or a CLAP id */
  unique_id: string;
}

/** The arguments of `plugin.replace`. */
interface ZrythmPluginReplaceArgs {
  /** UUID of the plugin to replace */
  plugin: string;
  /** The plugin to add in place of the old one: its format and its identifier, as plugin.list reports them */
  descriptor: ZrythmPluginReplaceArgsDescriptor;
}

/** The arguments of `chordpad.list`. */
interface ZrythmChordpadListArgs {
  /** Maximum number of chord pads to return */
  limit?: number;
  /** Opaque pagination cursor from a previous response's next_cursor */
  cursor?: string;
}

/** The arguments of `chordpad.add`. */
interface ZrythmChordpadAddArgs {
  /** Root note of the chord */
  root_note: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B";
  /** Type of the chord */
  chord_type: "None" | "Major" | "Minor" | "Diminished" | "SuspendedFourth" | "SuspendedSecond" | "Augmented" | "Custom";
  /** Accent of the chord; None when absent */
  chord_accent?: "None" | "Seventh" | "MajorSeventh" | "FlatNinth" | "Ninth" | "SharpNinth" | "Eleventh" | "FlatFifthSharpEleventh" | "SharpFifthFlatThirteenth" | "SixthThirteenth";
  /** Bass note of the chord; the chord has none when absent */
  bass_note?: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B";
  /** Inversion of the chord (-16 to 16); 0 when absent */
  inversion?: number;
  /** Position of the new pad, counting from 0; absent appends it */
  index?: number;
}

/** The arguments of `chordpad.set_descriptor`. */
interface ZrythmChordpadSetDescriptorArgs {
  /** Position of the chord pad, counting from 0 */
  index: number;
  /** Root note of the chord */
  root_note: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B";
  /** Type of the chord */
  chord_type: "None" | "Major" | "Minor" | "Diminished" | "SuspendedFourth" | "SuspendedSecond" | "Augmented" | "Custom";
  /** Accent of the chord */
  chord_accent: "None" | "Seventh" | "MajorSeventh" | "FlatNinth" | "Ninth" | "SharpNinth" | "Eleventh" | "FlatFifthSharpEleventh" | "SharpFifthFlatThirteenth" | "SixthThirteenth";
  /** Bass note of the chord; the chord has none when absent */
  bass_note?: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B";
  /** Inversion of the chord (-16 to 16), within the range of the chord */
  inversion: number;
}

/** The arguments of `chordpad.remove`. */
interface ZrythmChordpadRemoveArgs {
  /** Position of the chord pad, counting from 0 */
  index: number;
}

/** The arguments of `chordpad.move`. */
interface ZrythmChordpadMoveArgs {
  /** Current position of the chord pad, counting from 0 */
  from: number;
  /** New position of the chord pad, counting from 0 */
  to: number;
}

/** The arguments of `chordpad.transpose`. */
interface ZrythmChordpadTransposeArgs {
  /** Number of semitones to raise every chord by; a negative number lowers it (-127 to 127) */
  semitones: number;
}

/** The arguments of `chordpad.apply_scale`. */
interface ZrythmChordpadApplyScaleArgs {
  /** Type of the scale */
  scale_type: "Chromatic" | "Major" | "Minor" | "Ionian" | "Dorian" | "Phrygian" | "Lydian" | "Mixolydian" | "Aeolian" | "Locrian" | "MelodicMinor" | "HarmonicMinor" | "WholeTone" | "MajorPentatonic" | "MinorPentatonic" | "OctatonicHalfWhole" | "OctatonicWholeHalf" | "Acoustic" | "HarmonicMajor" | "PhrygianDominant" | "MajorLocrian" | "Algerian" | "Augmented" | "DoubleHarmonic" | "Chinese" | "Diminished" | "DominantDiminished" | "Egyptian" | "EightToneSpanish" | "Enigmatic" | "Geez" | "Hindu" | "Hirajoshi" | "HungarianGypsy" | "Insen" | "NeapolitanMajor" | "NeapolitanMinor" | "Oriental" | "RomanianMinor" | "Altered" | "Maqam" | "Yo" | "BebopLocrian" | "BebopDominant" | "BebopMajor" | "SuperLocrian" | "EnigmaticMinor" | "Composite" | "Bhairav" | "HungarianMinor" | "Persian" | "Iwato" | "Kumoi" | "Pelog" | "Prometheus" | "PrometheusNeapolitan" | "PrometheusLiszt" | "Balinese" | "Ragatodi" | "Japanese1" | "Japanese2" | "Blues" | "Flamenco" | "Gypsy" | "HalfDiminished" | "In" | "Istrian" | "LydianAugmented" | "Tritone" | "UkranianDorian";
  /** Root note of the scale */
  root_note: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B";
}

/** The arguments of `chordpad.set_chords`. */
interface ZrythmChordpadSetChordsArgs {
  /** The new chord pads (0 to 1000) */
  chords: ({ bass_note?: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B"; chord_accent: "None" | "Seventh" | "MajorSeventh" | "FlatNinth" | "Ninth" | "SharpNinth" | "Eleventh" | "FlatFifthSharpEleventh" | "SharpFifthFlatThirteenth" | "SixthThirteenth"; chord_type: "None" | "Major" | "Minor" | "Diminished" | "SuspendedFourth" | "SuspendedSecond" | "Augmented" | "Custom"; inversion: number; root_note: "C" | "CSharp" | "C#" | "Db" | "D" | "DSharp" | "D#" | "Eb" | "E" | "F" | "FSharp" | "F#" | "Gb" | "G" | "GSharp" | "G#" | "Ab" | "A" | "ASharp" | "A#" | "Bb" | "B" })[];
}

/** The arguments of `transaction.begin`. */
interface ZrythmTransactionBeginArgs {
  /** Name of the undo step of the transaction; "Transaction" when absent */
  label?: string;
}

/** The arguments of `transaction.commit`. */
interface ZrythmTransactionCommitArgs {
  /** The id transaction.begin returned */
  id: string;
}

/** The arguments of `transaction.abort`. */
interface ZrythmTransactionAbortArgs {
  /** The id transaction.begin returned */
  id: string;
}

/** The arguments of `app.log`. */
interface ZrythmAppLogArgs {
  /** Message to write */
  message: string;
}

/** The arguments of `app.notify`. */
interface ZrythmAppNotifyArgs {
  /** Message to show */
  message: string;
}

/** The arguments of `app.check_script`. */
interface ZrythmAppCheckScriptArgs {
  /** JavaScript source of the script */
  source: string;
}

/** The arguments of `app.run_script`. */
interface ZrythmAppRunScriptArgs {
  /** JavaScript source of the script; what the script returns at the top level becomes result.value of the job */
  source: string;
  /** Name of the script in error messages and the undo history; "script" when absent */
  name?: string;
}

/** The arguments of `selection.get`. */
interface ZrythmSelectionGetArgs {
  /** The view: timeline, midi_editor, automation_editor, chord_editor, audio_editor, track or plugin */
  scope: "timeline" | "midi_editor" | "automation_editor" | "chord_editor" | "audio_editor" | "track" | "plugin";
}

/** The arguments of `project.save_as`. */
interface ZrythmProjectSaveAsArgs {
  /** Directory of the saved copy, or the project file in it */
  path: string;
  /** Whether to replace a project that exists at the path */
  overwrite: boolean;
}

/** The arguments of `project.load`. */
interface ZrythmProjectLoadArgs {
  /** Project directory or project file */
  path: string;
  /** Whether the open project may end with unsaved changes */
  discard_unsaved_changes: boolean;
}

/** The arguments of `project.import_files`. */
interface ZrythmProjectImportFilesArgs {
  /** Paths of the files to import */
  paths: string[];
  /** Start of the clips of every file on the timeline in ticks; 0 when absent; 960 ticks per quarter note */
  ticks?: number;
  /** UUID of the track to import into; absent creates a track per file */
  track?: string;
  /** UUID of the lane of the track where the first clip lands; absent starts at the first lane */
  lane?: string;
}

/** The arguments of `clip.import_file`. */
interface ZrythmClipImportFileArgs {
  /** UUID of the clip slot that receives the clip */
  clip_slot: string;
  /** Path of the audio or MIDI file to import */
  path: string;
}

/** The arguments of `job.get`. */
interface ZrythmJobGetArgs {
  /** UUID of the job */
  id: string;
}

/** The arguments of `job.list`. */
interface ZrythmJobListArgs {
  /** Maximum number of jobs to return */
  limit?: number;
  /** Opaque pagination cursor from a previous response's next_cursor */
  cursor?: string;
}

/**
 * The operations of the session, one method per operation. A method of
 * an operation with parameters takes `args`. A method of an operation
 * that requires the expected revision takes `expectedRevision` last.
 */
declare const zrythm: {
  app: {
    /**
     * Write a message to the application log. Kind: control.
     *
     * Returns nothing.
     */
    log (args: ZrythmAppLogArgs): ZrythmOperationReport;
    /**
     * Show a status message to the user. Kind: control.
     *
     * Returns nothing.
     */
    notify (args: ZrythmAppNotifyArgs): ZrythmOperationReport;
    /**
     * Check the syntax of a JavaScript script without running it. Kind: query.
     *
     * Returns an object with an `errors` array of at most one object holding
     * the first syntax error's `line` (integer) and `message` (string); the
     * array is empty when the script parses.
     */
    check_script (args: ZrythmAppCheckScriptArgs): ZrythmOperationReport;
    /**
     * Run a JavaScript script against the project as a job. Kind: control.
     *
     * Returns nothing. The call starts a job that runs the script; after the
     * job succeeded, the report of the job holds the value the script returned
     * at its top level as JSON, under `value`, or null there when the script
     * returned nothing.
     */
    run_script (args: ZrythmAppRunScriptArgs): ZrythmOperationReport;
    /**
     * Ask the application to quit. Kind: control.
     *
     * Returns nothing.
     */
    quit (): ZrythmOperationReport;
  };

  arranger: {
    /**
     * Remove one or more arranger objects. Kind: edit.
     *
     * Returns nothing.
     */
    remove (args: ZrythmArrangerRemoveArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Move arranger objects in time. Kind: edit.
     *
     * Returns nothing.
     */
    move (args: ZrythmArrangerMoveArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Make arranger objects longer or shorter. Kind: edit.
     *
     * Returns nothing.
     */
    resize (args: ZrythmArrangerResizeArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Split arranger objects at a timeline position. Kind: edit.
     *
     * Returns `splits` as an array of objects with `left` and `right`, the UUID
     * of the original object and the UUID of its new right half, in input
     * order.
     */
    split (args: ZrythmArrangerSplitArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Split every clip on the timeline at a position. Kind: edit.
     *
     * Returns `splits` as an array of objects with `left` and `right`, the UUID
     * of each split original and the UUID of its new right half; the array is
     * empty when no clip can be split.
     */
    split_timeline (args: ZrythmArrangerSplitTimelineArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Duplicate arranger objects. Kind: edit.
     *
     * Returns `duplicates` as an array of the new objects' UUIDs in input
     * order.
     */
    duplicate (args: ZrythmArrangerDuplicateArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Copy arranger objects to the clipboard. Kind: control.
     *
     * Returns `copied`, the number of objects copied, as an integer.
     */
    copy (args: ZrythmArrangerCopyArgs): ZrythmOperationReport;
    /**
     * Cut arranger objects to the clipboard. Kind: edit.
     *
     * Returns `cut`, the number of objects cut, as an integer.
     */
    cut (args: ZrythmArrangerCutArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Paste arranger objects from the clipboard onto the timeline. Kind: edit.
     *
     * Returns `objects` as an array of the pasted objects' UUIDs; when audio
     * content was skipped because its audio file is absent from the project,
     * the result also holds `warnings` as an array of warning strings.
     */
    paste (args: ZrythmArrangerPasteArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Mute one or more arranger objects. Kind: edit.
     *
     * Returns nothing.
     */
    mute (args: ZrythmArrangerMuteArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Unmute one or more arranger objects. Kind: edit.
     *
     * Returns nothing.
     */
    unmute (args: ZrythmArrangerUnmuteArgs, expectedRevision: number): ZrythmOperationReport;
  };

  automation: {
    /**
     * Add an automation point to an automation clip. Kind: edit.
     *
     * Returns the UUID of the new automation point, under `automation_point`.
     */
    add_point (args: ZrythmAutomationAddPointArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Shift the values of automation points. Kind: edit.
     *
     * Returns nothing.
     */
    shift_values (args: ZrythmAutomationShiftValuesArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set the curve from automation points to the next ones. Kind: edit.
     *
     * Returns nothing.
     */
    set_curve (args: ZrythmAutomationSetCurveArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Apply an editor function to automation points. Kind: edit.
     *
     * Returns nothing.
     */
    apply_function (args: ZrythmAutomationApplyFunctionArgs, expectedRevision: number): ZrythmOperationReport;
  };

  chord: {
    /**
     * Add a chord object to a chord clip. Kind: edit.
     *
     * Returns the UUID of the new chord object, under `chord_object`.
     */
    add (args: ZrythmChordAddArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set the chord of one or more chord objects. Kind: edit.
     *
     * Returns nothing.
     */
    set_descriptor (args: ZrythmChordSetDescriptorArgs, expectedRevision: number): ZrythmOperationReport;
  };

  chordpad: {
    /**
     * List the chord pads of the project. Kind: query.
     *
     * Returns one page of chord pads: `items` holds one object per pad with
     * `index`, `root_note`, `chord_type`, `chord_accent`, `bass_note` (null
     * when the pad has no bass note) and `inversion`; `total_count` is the
     * number of pads; `next_cursor` is the cursor of the next page, or null on
     * the last page; `revision_changed` states whether the revision changed
     * since the cursor was made.
     */
    list (args?: ZrythmChordpadListArgs): ZrythmOperationReport;
    /**
     * Add a chord pad. Kind: edit.
     *
     * Returns the position of the new chord pad under `index`, counting from 0.
     */
    add (args: ZrythmChordpadAddArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set the chord of one chord pad. Kind: edit.
     *
     * Returns nothing.
     */
    set_descriptor (args: ZrythmChordpadSetDescriptorArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Remove one chord pad. Kind: edit.
     *
     * Returns nothing.
     */
    remove (args: ZrythmChordpadRemoveArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Move one chord pad to another position. Kind: edit.
     *
     * Returns nothing.
     */
    move (args: ZrythmChordpadMoveArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Transpose every chord pad. Kind: edit.
     *
     * Returns nothing.
     */
    transpose (args: ZrythmChordpadTransposeArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Replace the chord pads with the diatonic triads of a scale. Kind: edit.
     *
     * Returns nothing.
     */
    apply_scale (args: ZrythmChordpadApplyScaleArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Replace every chord pad. Kind: edit.
     *
     * Returns nothing.
     */
    set_chords (args: ZrythmChordpadSetChordsArgs, expectedRevision: number): ZrythmOperationReport;
  };

  clip: {
    /**
     * Add a MIDI clip to a track, a lane or a clip slot. Kind: edit.
     *
     * Returns the UUID of the new MIDI clip, under `midi_clip`.
     */
    add_midi (args: ZrythmClipAddMidiArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Add an audio clip to a track, a lane or a clip slot. Kind: edit.
     *
     * Returns the UUID of the new audio clip, under `audio_clip`.
     */
    add_audio (args: ZrythmClipAddAudioArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Add a chord clip to the chord track. Kind: edit.
     *
     * Returns the UUID of the new chord clip, under `chord_clip`.
     */
    add_chord (args: ZrythmClipAddChordArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Add an automation clip to an automation track. Kind: edit.
     *
     * Returns the UUID of the new automation clip, under `automation_clip`.
     */
    add_automation (args: ZrythmClipAddAutomationArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Make clips longer or shorter; their loop points stay. Kind: edit.
     *
     * Returns nothing.
     */
    resize_loop (args: ZrythmClipResizeLoopArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Make the fade-in or the fade-out of audio clips longer or shorter. Kind:
     * edit.
     *
     * Returns nothing.
     */
    resize_fade (args: ZrythmClipResizeFadeArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set the curve of the fade-in or the fade-out of audio clips. Kind: edit.
     *
     * Returns nothing.
     */
    set_fade_curve (args: ZrythmClipSetFadeCurveArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set the color of one or more clips. Kind: edit.
     *
     * Returns nothing.
     */
    set_color (args: ZrythmClipSetColorArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Reset the color of one or more clips to their owner's color. Kind: edit.
     *
     * Returns nothing.
     */
    unset_color (args: ZrythmClipUnsetColorArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set a timebase override on one or more clips. Kind: edit.
     *
     * Returns nothing.
     */
    set_timebase (args: ZrythmClipSetTimebaseArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Clear the timebase override on one or more clips. Kind: edit.
     *
     * Returns nothing.
     */
    clear_timebase (args: ZrythmClipClearTimebaseArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set the timestretch mode of one or more audio clips. Kind: edit.
     *
     * Returns nothing.
     */
    set_timestretch_mode (args: ZrythmClipSetTimestretchModeArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set the loop points of a clip. Kind: edit.
     *
     * Returns nothing.
     */
    set_loop_points (args: ZrythmClipSetLoopPointsArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Reset the loop points of a clip to its bounds. Kind: edit.
     *
     * Returns nothing.
     */
    reset_loop_points (args: ZrythmClipResetLoopPointsArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Append a non-destructive audio transform to an audio clip. Kind: edit.
     *
     * Returns the zero-based `index` of the appended transform entry and the
     * entry object under `entry`. The entry holds `start_ticks` and `end_ticks`
     * in content ticks, `enabled`, the wire `kind` name, and the kind's
     * parameters: `gain` for the normalization kinds, and `curve_algorithm` and
     * `curviness` for the fade kinds.
     */
    add_audio_transform (args: ZrythmClipAddAudioTransformArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Move an audio transform entry within an audio clip's transform stack.
     * Kind: edit.
     *
     * Returns nothing.
     */
    move_audio_transform (args: ZrythmClipMoveAudioTransformArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Remove an audio transform entry from an audio clip. Kind: edit.
     *
     * Returns nothing.
     */
    remove_audio_transform (args: ZrythmClipRemoveAudioTransformArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Enable or bypass an audio transform entry on an audio clip. Kind: edit.
     *
     * Returns nothing.
     */
    set_audio_transform_enabled (args: ZrythmClipSetAudioTransformEnabledArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Bake an audio clip's transform stack into its audio source. Kind: edit.
     *
     * Returns nothing.
     */
    bake_audio (args: ZrythmClipBakeAudioArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Split every MIDI note or chord object inside a clip at a position. Kind:
     * edit.
     *
     * Returns the split pairs under `splits`, one object per split with the
     * `left` and `right` UUIDs; the array is empty when nothing inside the clip
     * can be split.
     */
    split_contents (args: ZrythmClipSplitContentsArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Paste arranger objects from the clipboard into a clip. Kind: edit.
     *
     * Returns the UUIDs of the pasted objects, as an array under `objects`.
     */
    paste_contents (args: ZrythmClipPasteContentsArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Describe a clip and list its objects. Kind: query.
     *
     * Returns the clip under `clip` with `uuid`, `kind`, `name`, `ticks`,
     * `length_ticks`, `content_length_ticks`, `clip_start_ticks`,
     * `loop_start_ticks`, `loop_end_ticks`, `looped`, `muted`, `color` (hex
     * string or null), `timebase_override` (string or null) and
     * `effective_timebase` (string or null), plus `timestretch_mode` and
     * `transform_entries` for an audio clip. The result also holds one page of
     * the clip's objects: `items` is an array of object descriptions, each with
     * `uuid`, `kind` and `ticks`, plus `length_ticks`, `pitch`, `velocity`,
     * `midi_channel` and `muted` for a MIDI note, `event_type`, `channel`,
     * `controller` and `value` for a control event, `root_note`, `chord_type`,
     * `chord_accent`, `bass_note` (string or null), `inversion` and `muted` for
     * a chord object, or `value`, `curve_algorithm` and `curve_curviness` for
     * an automation point; `total_count` is the total number of objects;
     * `next_cursor` is the cursor of the next page or null; `revision_changed`
     * states whether the revision moved since the cursor was made. A transform
     * entry holds `start_ticks`, `end_ticks`, `enabled` and `kind`, with `gain`
     * for a normalization entry and `curve_algorithm` and `curviness` for a
     * fade entry.
     */
    get (args: ZrythmClipGetArgs): ZrythmOperationReport;
    /**
     * Import an audio or MIDI file into a clip slot. Kind: edit.
     *
     * Returns the UUID of the imported clip under `clip`.
     */
    import_file (args: ZrythmClipImportFileArgs, expectedRevision: number): ZrythmOperationReport;
  };

  clipboard: {
    /**
     * Describe the current contents of the clipboard. Kind: query.
     *
     * Returns the contents of the clipboard: `empty` states whether the
     * clipboard is empty and `count` is the number of roots, which is 0 when it
     * is empty. When the clipboard holds a payload, `type` is
     * `arranger_objects`, `tracks` or `plugins` and `same_project` states
     * whether the payload comes from the current project.
     */
    get (): ZrythmOperationReport;
  };

  history: {
    /**
     * Undo the last edit. Kind: control.
     *
     * Returns the text of the command the step undid, under `undone`.
     */
    undo (expectedRevision: number): ZrythmOperationReport;
    /**
     * Redo the edit that was undone last. Kind: control.
     *
     * Returns the text of the command the step redid, under `redone`.
     */
    redo (expectedRevision: number): ZrythmOperationReport;
  };

  job: {
    /**
     * Return the report of the call that started a job, as it is now. Kind:
     * query.
     *
     * Returns the report of the call that started the job: `status` is
     * `"applied"` while the job runs and after it succeeded, and `"error"`
     * after the job failed or was canceled; `message` holds the reason after
     * the job failed or was canceled; `result` holds the result of the call
     * when it has one; `command_texts` lists the command texts;
     * `affected_objects` lists the changed objects with `uuid` and `kind`;
     * `revision_before` and `revision_after` are the revisions; and `job` holds
     * the job's `id`, `kind`, `state` and, after failure, `error`.
     */
    get (args: ZrythmJobGetArgs): ZrythmOperationReport;
    /**
     * List the jobs of the session. Kind: query.
     *
     * Returns one page of jobs: `items` holds one object per job with `id`,
     * `kind` and `state`, and `error` after the job failed; `total_count` is
     * the number of jobs; `next_cursor` is the cursor of the next page, or null
     * on the last page; `revision_changed` states whether the jobs changed
     * since the cursor was made.
     */
    list (args?: ZrythmJobListArgs): ZrythmOperationReport;
  };

  marker: {
    /**
     * Add a custom marker to a marker track. Kind: edit.
     *
     * Returns the UUID of the new marker, under `marker`.
     */
    add (args: ZrythmMarkerAddArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * List the markers of the project. Kind: query.
     *
     * Returns one page of markers: `items` is an array of objects with `uuid`,
     * `kind` (`marker`), `name`, `ticks` and `marker_type` (`Start`, `End` or
     * `Custom`); `total_count` is the total number of markers; `next_cursor` is
     * the cursor of the next page or null; `revision_changed` states whether
     * the revision moved since the cursor was made.
     */
    list (args?: ZrythmMarkerListArgs): ZrythmOperationReport;
  };

  midi: {
    /**
     * Add a MIDI control event to a MIDI clip. Kind: edit.
     *
     * Returns the UUID of the new MIDI control event, under
     * `midi_control_event`.
     */
    add_control_event (args: ZrythmMidiAddControlEventArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Apply an editor function to MIDI notes. Kind: edit.
     *
     * Returns the UUIDs of the notes the function added, as an array under
     * `added_notes`; the array is empty when the function added no note.
     */
    apply_function (args: ZrythmMidiApplyFunctionArgs, expectedRevision: number): ZrythmOperationReport;
  };

  modulator: {
    /**
     * List the modulators that belong to no track. Kind: query.
     *
     * Returns the modulators of the rack under `modulators`, each an object
     * with the modulator's UUID under `uuid` and its name under `name`, in rack
     * order.
     */
    list (): ZrythmOperationReport;
  };

  note: {
    /**
     * Add a MIDI note to a MIDI clip. Kind: edit.
     *
     * Returns the UUID of the new MIDI note, under `midi_note`.
     */
    add (args: ZrythmNoteAddArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Transpose MIDI notes. Kind: edit.
     *
     * Returns nothing.
     */
    transpose (args: ZrythmNoteTransposeArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Shift the velocities of MIDI notes. Kind: edit.
     *
     * Returns nothing.
     */
    shift_velocities (args: ZrythmNoteShiftVelocitiesArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Ramp the velocities of MIDI notes linearly. Kind: edit.
     *
     * Returns nothing.
     */
    ramp_velocities (args: ZrythmNoteRampVelocitiesArgs, expectedRevision: number): ZrythmOperationReport;
  };

  parameter: {
    /**
     * Set a parameter's base value. Kind: edit.
     *
     * Returns nothing.
     */
    set_value (args: ZrythmParameterSetValueArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set a parameter's base value as live, non-undoable state. Kind: control.
     *
     * Returns nothing.
     */
    set_value_live (args: ZrythmParameterSetValueLiveArgs): ZrythmOperationReport;
  };

  plugin: {
    /**
     * List the plugins installed on this system. Kind: query.
     *
     * Returns one page of installed plugins. `items` holds one object per
     * plugin with `protocol`, `unique_id`, `name`, `author`, `category`, the
     * flags `is_instrument`, `is_midi_modifier`, `is_modulator` and
     * `is_effect`, and `path_or_id` when the plugin has an install location.
     * `total_count` is the number of installed plugins, `next_cursor` is the
     * cursor of the next page or null on the last page, and `revision_changed`
     * states whether the catalog changed since the cursor was made.
     */
    list (args?: ZrythmPluginListArgs): ZrythmOperationReport;
    /**
     * Describe a plugin: its group, its state and its parameters. Kind: query.
     *
     * Returns the plugin's UUID under `uuid`, its name under `name`, its
     * identity under `identity` as an object with `protocol` and `unique_id`,
     * and its category under `category`. Returns its track UUID under `track`
     * (null in the rack of modulators that belong to no track), its group name
     * under `group`, its 0-based position in the group under `index`, whether
     * it is bypassed under `bypassed`, its instantiation status under
     * `instantiation_status` and its parameters under `parameters`, each with
     * `uuid` and `label`.
     */
    get (args: ZrythmPluginGetArgs): ZrythmOperationReport;
    /**
     * Add an installed plugin to a track, or to a new track of the type it
     * needs. Kind: edit.
     *
     * Returns the UUID of the new plugin under `plugin`, the name of its group
     * under `group`, and under `track` the UUID of the given track, or null
     * when the call creates a track or targets the rack of modulators that
     * belong to no track. The call starts a job for the instantiation; after
     * the job succeeded, the report of the job holds the same keys, and `track`
     * names the track the plugin joined, including a track the call created, or
     * null in the rack of modulators that belong to no track. When the
     * instantiation ended before the call returned, the report holds the final
     * result and no job.
     */
    add (args: ZrythmPluginAddArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Remove one or more plugins from the project. Kind: edit.
     *
     * Returns the UUIDs of the removed plugins under `plugins`.
     */
    remove (args: ZrythmPluginRemoveArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Move one or more plugins to another group, or to another position. Kind:
     * edit.
     *
     * Returns the UUIDs of the moved plugins under `plugins`, the UUID of the
     * track under `track` (null for the rack of modulators that belong to no
     * track) and the name of the group under `group`.
     */
    move (args: ZrythmPluginMoveArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Copy plugins to the clipboard. Kind: control.
     *
     * Returns the UUIDs of the copied plugins under `plugins`.
     */
    copy (args: ZrythmPluginCopyArgs): ZrythmOperationReport;
    /**
     * Cut plugins to the clipboard and remove them from the project. Kind:
     * edit.
     *
     * Returns the UUIDs of the cut plugins under `plugins`.
     */
    cut (args: ZrythmPluginCutArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Paste the plugins of the clipboard into a group. Kind: edit.
     *
     * Returns the UUIDs of the pasted plugins under `plugins`, the UUID of the
     * track under `track` (null for the rack of modulators that belong to no
     * track) and the name of the group under `group`. The call starts one job
     * for the instantiations; after the job succeeded, the report of the job
     * holds the same result. When every instantiation ended before the call
     * returned, the report holds the result and no job.
     */
    paste (args: ZrythmPluginPasteArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Duplicate plugins in their group. Kind: edit.
     *
     * Returns the UUIDs of the copies under `plugins`, the UUID of the track
     * under `track` (null for the rack of modulators that belong to no track)
     * and the name of the group under `group`. The call starts one job for the
     * instantiations; after the job succeeded, the report of the job holds the
     * same result. When every instantiation ended before the call returned, the
     * report holds the result and no job.
     */
    duplicate (args: ZrythmPluginDuplicateArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Replace a plugin with an installed plugin at the same position. Kind:
     * edit.
     *
     * Returns the UUID of the new plugin under `plugin`, the UUID of the old
     * plugin under `replaced`, the UUID of the track under `track` (null for
     * the rack of modulators that belong to no track), the name of the group
     * under `group` and the position under `index`. The call starts a job for
     * the new plugin's instantiation; after the job succeeded, the report of
     * the job holds the same keys, with `index` the position the new plugin
     * takes at the old plugin's place. When the instantiation ended before the
     * call returned, the report holds the final result and no job.
     */
    replace (args: ZrythmPluginReplaceArgs, expectedRevision: number): ZrythmOperationReport;
  };

  port: {
    /**
     * Connect two ports. Kind: edit.
     *
     * Returns nothing.
     */
    connect (args: ZrythmPortConnectArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Remove a port connection. Kind: edit.
     *
     * Returns nothing.
     */
    disconnect (args: ZrythmPortDisconnectArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Change a port connection's strength. Kind: edit.
     *
     * Returns nothing.
     */
    set_connection_multiplier (args: ZrythmPortSetConnectionMultiplierArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Enable or disable a port connection. Kind: edit.
     *
     * Returns nothing.
     */
    set_connection_enabled (args: ZrythmPortSetConnectionEnabledArgs, expectedRevision: number): ZrythmOperationReport;
  };

  project: {
    /**
     * Start saving the project to its directory. Kind: control.
     *
     * Returns the directory the save writes to, under `path`. The call starts a
     * job that saves the project; after the job succeeded, the report of the
     * job holds the same result.
     */
    save (): ZrythmOperationReport;
    /**
     * Start saving the project to another directory, which becomes the
     * directory of the project. Kind: control.
     *
     * Returns the directory the save writes to, under `path`, which becomes the
     * project directory. The call starts a job that saves the project; after
     * the job succeeded, the report of the job holds the same result.
     */
    save_as (args: ZrythmProjectSaveAsArgs): ZrythmOperationReport;
    /**
     * Ask the host to open the project at the path in place of this one. Kind:
     * control.
     *
     * Returns the project directory the host was asked to open, under `path`.
     */
    load (args: ZrythmProjectLoadArgs): ZrythmOperationReport;
    /**
     * Import audio and MIDI files into the project. Kind: edit.
     *
     * Returns the created tracks and clips and the failures: `tracks` holds the
     * UUIDs of the created tracks, `clips` holds the UUIDs of the created
     * clips, and `warnings` holds one object per failed file or clip, each with
     * `path` and `message`.
     */
    import_files (args: ZrythmProjectImportFilesArgs, expectedRevision: number): ZrythmOperationReport;
  };

  scale: {
    /**
     * Add a scale to the chord track. Kind: edit.
     *
     * Returns the UUID of the new scale object, under `scale`.
     */
    add (args: ZrythmScaleAddArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set the root note and the scale type of a scale object. Kind: edit.
     *
     * Returns nothing.
     */
    set (args: ZrythmScaleSetArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * List the scale objects of the project. Kind: query.
     *
     * Returns one page of scale objects: `items` is an array of objects with
     * `uuid`, `kind` (`scale`), `ticks`, `root_note`, `scale_type` and `muted`;
     * `total_count` is the total number of scale objects; `next_cursor` is the
     * cursor of the next page or null; `revision_changed` states whether the
     * revision moved since the cursor was made.
     */
    list (args?: ZrythmScaleListArgs): ZrythmOperationReport;
  };

  selection: {
    /**
     * Return the objects the user selected in a view. Kind: query.
     *
     * Returns the objects selected in the given view under `items`, each an
     * object with the object's UUID under `uuid` and its kind under `kind`, in
     * view order.
     */
    get (args: ZrythmSelectionGetArgs): ZrythmOperationReport;
  };

  tempo: {
    /**
     * Add a tempo event to the tempo map. Kind: edit.
     *
     * Returns the UUID of the new tempo event, under `tempo`.
     */
    add (args: ZrythmTempoAddArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Add a time signature event to the tempo map. Kind: edit.
     *
     * Returns the UUID of the new time signature event, under `time_signature`.
     */
    add_time_signature (args: ZrythmTempoAddTimeSignatureArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set the base tempo of the tempo map. Kind: edit.
     *
     * Returns nothing.
     */
    set_base_bpm (args: ZrythmTempoSetBaseBpmArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set the base time signature of the tempo map. Kind: edit.
     *
     * Returns nothing.
     */
    set_base_time_signature (args: ZrythmTempoSetBaseTimeSignatureArgs | undefined, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set the tempo of a tempo event. Kind: edit.
     *
     * Returns nothing.
     */
    set_tempo (args: ZrythmTempoSetTempoArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set the curve from a tempo event to the next one. Kind: edit.
     *
     * Returns nothing.
     */
    set_curve (args: ZrythmTempoSetCurveArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set the time signature of a time signature event. Kind: edit.
     *
     * Returns nothing.
     */
    set_time_signature (args: ZrythmTempoSetTimeSignatureArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * List the tempo events and the time signature events of the project. Kind:
     * query.
     *
     * Returns one page of tempo and time signature events: `items` is an array
     * of objects with `uuid`, `kind` (`tempo` or `time_signature`) and `ticks`,
     * where a tempo event holds `bpm` and `curve_type` and a time signature
     * event holds `numerator` and `denominator`; `total_count` is the total
     * number of events; `next_cursor` is the cursor of the next page or null;
     * `revision_changed` states whether the revision moved since the cursor was
     * made; `base` holds the `bpm`, `numerator` and `denominator` that apply
     * from tick 0 to the first event.
     */
    list (args?: ZrythmTempoListArgs): ZrythmOperationReport;
  };

  track: {
    /**
     * Rename a track. Kind: edit.
     *
     * Returns nothing.
     */
    set_name (args: ZrythmTrackSetNameArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set a track's color. Kind: edit.
     *
     * Returns nothing.
     */
    set_color (args: ZrythmTrackSetColorArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Reset a track's color to its type-derived default. Kind: edit.
     *
     * Returns nothing.
     */
    unset_color (args: ZrythmTrackUnsetColorArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set a track's comment. Kind: edit.
     *
     * Returns nothing.
     */
    set_comment (args: ZrythmTrackSetCommentArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Set a track's timebase override. Kind: edit.
     *
     * Returns nothing.
     */
    set_timebase (args: ZrythmTrackSetTimebaseArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Route a track to another track. Kind: edit.
     *
     * Returns nothing.
     */
    route (args: ZrythmTrackRouteArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Remove a track's route. Kind: edit.
     *
     * Returns nothing.
     */
    unroute (args: ZrythmTrackUnrouteArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Move tracks to a new position in the track list. Kind: edit.
     *
     * Returns the UUIDs of the moved tracks, including descendants, under
     * `tracks` as an array of strings.
     */
    move (args: ZrythmTrackMoveArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Remove tracks from the project. Kind: edit.
     *
     * Returns the UUIDs of the removed tracks, including descendants, under
     * `tracks` as an array of strings.
     */
    remove (args: ZrythmTrackRemoveArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Delete a track lane. Kind: edit.
     *
     * Returns the UUID of the deleted lane under `lane` and the UUID of its
     * track under `track`.
     */
    remove_lane (args: ZrythmTrackRemoveLaneArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Unsolo all tracks. Kind: edit.
     *
     * Returns the UUIDs of the parameters the call changed, under `parameters`
     * as an array of strings; the array is empty when no track is soloed.
     */
    unsolo_all (expectedRevision: number): ZrythmOperationReport;
    /**
     * Unmute all tracks. Kind: edit.
     *
     * Returns the UUIDs of the parameters the call changed, under `parameters`
     * as an array of strings; the array is empty when no track is muted.
     */
    unmute_all (expectedRevision: number): ZrythmOperationReport;
    /**
     * Unlisten all tracks. Kind: edit.
     *
     * Returns the UUIDs of the parameters the call changed, under `parameters`
     * as an array of strings; the array is empty when no track is listened to.
     */
    unlisten_all (expectedRevision: number): ZrythmOperationReport;
    /**
     * Copy tracks to the clipboard. Kind: control.
     *
     * Returns the UUIDs of the copied tracks, including descendants, under
     * `tracks` as an array of strings, in collection order.
     */
    copy (args: ZrythmTrackCopyArgs): ZrythmOperationReport;
    /**
     * Cut tracks to the clipboard and remove them from the project. Kind: edit.
     *
     * Returns the UUIDs of the cut tracks, including descendants, under
     * `tracks` as an array of strings.
     */
    cut (args: ZrythmTrackCutArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Paste the tracks of the clipboard into the track list. Kind: edit.
     *
     * Returns the UUIDs of the pasted tracks under `tracks` as an array of
     * strings, the counts of discarded audio objects and severed references
     * under `dropped_audio_objects` and `severed_references` as integers, and
     * whether the clipboard came from another project under `cross_project` as
     * a boolean. The call starts a job that waits for the pasted tracks'
     * plugins to instantiate; after the job succeeded, the report of the job
     * holds the same keys with the same values. When every plugin has already
     * instantiated inside the call, the tracks join the collection during the
     * call, the report carries no job, and the result has the same shape.
     */
    paste (args: ZrythmTrackPasteArgs | undefined, expectedRevision: number): ZrythmOperationReport;
    /**
     * Duplicate tracks. Kind: edit.
     *
     * Returns the UUIDs of the duplicated tracks under `tracks` as an array of
     * strings, the counts of discarded audio objects and severed references
     * under `dropped_audio_objects` and `severed_references` as integers, and
     * whether the source came from another project under `cross_project` as a
     * boolean. The call starts a job that waits for the duplicated tracks'
     * plugins to instantiate; after the job succeeded, the report of the job
     * holds the same keys with the same values. When every plugin has already
     * instantiated inside the call, the tracks join the collection during the
     * call, the report carries no job, and the result has the same shape.
     */
    duplicate (args: ZrythmTrackDuplicateArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Add a send to a track's channel. Kind: edit.
     *
     * Returns the UUID of the new send under `send`.
     */
    add_send (args: ZrythmTrackAddSendArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Remove a send from a track's channel. Kind: edit.
     *
     * Returns nothing.
     */
    remove_send (args: ZrythmTrackRemoveSendArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Move a send's tap point before or after the channel fader. Kind: edit.
     *
     * Returns nothing.
     */
    set_send_prefader (args: ZrythmTrackSetSendPrefaderArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Point a channel send at a track. Kind: edit.
     *
     * Returns nothing.
     */
    set_send_target_track (args: ZrythmTrackSetSendTargetTrackArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Point a channel send at a plugin sidechain input. Kind: edit.
     *
     * Returns nothing.
     */
    set_send_target_port (args: ZrythmTrackSetSendTargetPortArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Clear a channel send's destination. Kind: edit.
     *
     * Returns nothing.
     */
    clear_send_target (args: ZrythmTrackClearSendTargetArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * Add a new empty track. Kind: edit.
     *
     * Returns the UUID of the new track under `track` and its name under
     * `name`.
     */
    add (args: ZrythmTrackAddArgs, expectedRevision: number): ZrythmOperationReport;
    /**
     * List the project's tracks. Kind: query.
     *
     * Returns one page of tracks: `items` is an array of objects with `uuid`,
     * `name` and `type` as strings, where `type` is the track type's enumerator
     * name; `total_count` is the total number of tracks; `next_cursor` is the
     * cursor of the next page or null on the last page; `revision_changed` is
     * true when a cursor was supplied and the revision moved since it was made.
     */
    list (args?: ZrythmTrackListArgs): ZrythmOperationReport;
    /**
     * Describe a track: its lanes, its clip slots, its automation tracks, its
     * plugins, its fader parameters and the objects it owns. Kind: query.
     *
     * Returns an object describing the track. `track` holds `uuid`, `name`,
     * `type` and `folder_parent`; `lanes` is an array of `uuid`, `name` and
     * `clips`; a clip has `uuid`, `kind`, `name`, `ticks` and `length_ticks`;
     * `clip_slots` is an array of `scene_name`, `uuid` and `clip` (a UUID or
     * null); `automation_tracks` is an array of `uuid` and `clips` and, only
     * when the automation track has a parameter, `label` and `parameter`;
     * `plugins` holds arrays of `uuid` and `name` under `instrument`,
     * `midi_fx`, `inserts` and `modulators`; `fader_parameters` holds the UUIDs
     * of `mute`, `solo` and `listen` or is null when the track has no channel
     * or fader; `objects` holds the described markers, scales and chord clips.
     */
    get (args: ZrythmTrackGetArgs): ZrythmOperationReport;
  };

  transaction: {
    /**
     * Begin a transaction: the edits that follow, up to transaction.commit or
     * transaction.abort, become one undo step. Kind: control.
     *
     * Returns the UUID of the transaction, under `id`.
     */
    begin (args?: ZrythmTransactionBeginArgs): ZrythmOperationReport;
    /**
     * Commit the transaction as one undo step. Kind: control.
     *
     * Returns the UUID of the transaction, under `id`.
     */
    commit (args: ZrythmTransactionCommitArgs): ZrythmOperationReport;
    /**
     * Abort the transaction: its edits are reverted and leave no undo entry.
     * Kind: control.
     *
     * Returns the UUID of the transaction, under `id`.
     */
    abort (args: ZrythmTransactionAbortArgs): ZrythmOperationReport;
  };

  transport: {
    /**
     * Start playback. Kind: control.
     *
     * Returns nothing.
     */
    play (): ZrythmOperationReport;
    /**
     * Pause playback. Kind: control.
     *
     * Returns nothing.
     */
    pause (): ZrythmOperationReport;
    /**
     * Move the playhead to a position in ticks. Kind: control.
     *
     * Returns nothing.
     */
    set_playhead_position (args: ZrythmTransportSetPlayheadPositionArgs): ZrythmOperationReport;
  };

  /**
   * Calls the operation whose id is "group.function", with arguments
   * the script built at run time.
   */
  call (
    id: string,
    args?: Record<string, unknown>,
    expectedRevision?: number
  ): ZrythmOperationReport;
};
