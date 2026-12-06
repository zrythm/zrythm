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

/** The arguments of `transport.set_play_state`. */
interface ZrythmTransportSetPlayStateArgs {
  /** Requested play state */
  state: "RollRequested" | "Rolling" | "PauseRequested" | "Paused";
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
    /** Write a message to the application log. Kind: control. */
    log (args: ZrythmAppLogArgs): ZrythmOperationReport;
    /** Show a status message to the user. Kind: control. */
    notify (args: ZrythmAppNotifyArgs): ZrythmOperationReport;
    /** Ask the application to quit. Kind: control. */
    quit (): ZrythmOperationReport;
  };

  history: {
    /** Undo the last edit. Kind: control. */
    undo (expectedRevision: number): ZrythmOperationReport;
    /** Redo the edit that was undone last. Kind: control. */
    redo (expectedRevision: number): ZrythmOperationReport;
  };

  job: {
    /** Return the report of the call that started a job, as it is now. Kind: query. */
    get (args: ZrythmJobGetArgs): ZrythmOperationReport;
    /** List the jobs of the session. Kind: query. */
    list (args?: ZrythmJobListArgs): ZrythmOperationReport;
  };

  parameter: {
    /** Set a parameter's base value. Kind: edit. */
    set_value (args: ZrythmParameterSetValueArgs, expectedRevision: number): ZrythmOperationReport;
    /** Set a parameter's base value as live, non-undoable state. Kind: control. */
    set_value_live (args: ZrythmParameterSetValueLiveArgs): ZrythmOperationReport;
  };

  port: {
    /** Connect two ports. Kind: edit. */
    connect (args: ZrythmPortConnectArgs, expectedRevision: number): ZrythmOperationReport;
    /** Remove a port connection. Kind: edit. */
    disconnect (args: ZrythmPortDisconnectArgs, expectedRevision: number): ZrythmOperationReport;
    /** Change a port connection's strength. Kind: edit. */
    set_connection_multiplier (args: ZrythmPortSetConnectionMultiplierArgs, expectedRevision: number): ZrythmOperationReport;
    /** Enable or disable a port connection. Kind: edit. */
    set_connection_enabled (args: ZrythmPortSetConnectionEnabledArgs, expectedRevision: number): ZrythmOperationReport;
  };

  project: {
    /** Start saving the project to its directory. Kind: control. */
    save (): ZrythmOperationReport;
    /** Start saving the project to another directory, which becomes the directory of the project. Kind: control. */
    save_as (args: ZrythmProjectSaveAsArgs): ZrythmOperationReport;
    /** Ask the host to open the project at the path in place of this one. Kind: control. */
    load (args: ZrythmProjectLoadArgs): ZrythmOperationReport;
  };

  selection: {
    /** Return the objects the user selected in a view. Kind: query. */
    get (args: ZrythmSelectionGetArgs): ZrythmOperationReport;
  };

  track: {
    /** Rename a track. Kind: edit. */
    set_name (args: ZrythmTrackSetNameArgs, expectedRevision: number): ZrythmOperationReport;
    /** Set a track's color. Kind: edit. */
    set_color (args: ZrythmTrackSetColorArgs, expectedRevision: number): ZrythmOperationReport;
    /** Reset a track's color to its type-derived default. Kind: edit. */
    unset_color (args: ZrythmTrackUnsetColorArgs, expectedRevision: number): ZrythmOperationReport;
    /** Set a track's comment. Kind: edit. */
    set_comment (args: ZrythmTrackSetCommentArgs, expectedRevision: number): ZrythmOperationReport;
    /** Set a track's timebase override. Kind: edit. */
    set_timebase (args: ZrythmTrackSetTimebaseArgs, expectedRevision: number): ZrythmOperationReport;
    /** Route a track to another track. Kind: edit. */
    route (args: ZrythmTrackRouteArgs, expectedRevision: number): ZrythmOperationReport;
    /** Remove a track's route. Kind: edit. */
    unroute (args: ZrythmTrackUnrouteArgs, expectedRevision: number): ZrythmOperationReport;
    /** Add a send to a track's channel. Kind: edit. */
    add_send (args: ZrythmTrackAddSendArgs, expectedRevision: number): ZrythmOperationReport;
    /** Remove a send from a track's channel. Kind: edit. */
    remove_send (args: ZrythmTrackRemoveSendArgs, expectedRevision: number): ZrythmOperationReport;
    /** Move a send's tap point before or after the channel fader. Kind: edit. */
    set_send_prefader (args: ZrythmTrackSetSendPrefaderArgs, expectedRevision: number): ZrythmOperationReport;
    /** Point a channel send at a track. Kind: edit. */
    set_send_target_track (args: ZrythmTrackSetSendTargetTrackArgs, expectedRevision: number): ZrythmOperationReport;
    /** Point a channel send at a plugin sidechain input. Kind: edit. */
    set_send_target_port (args: ZrythmTrackSetSendTargetPortArgs, expectedRevision: number): ZrythmOperationReport;
    /** Clear a channel send's destination. Kind: edit. */
    clear_send_target (args: ZrythmTrackClearSendTargetArgs, expectedRevision: number): ZrythmOperationReport;
    /** Add a new empty track. Kind: edit. */
    add (args: ZrythmTrackAddArgs, expectedRevision: number): ZrythmOperationReport;
    /** List the project's tracks. Kind: query. */
    list (args?: ZrythmTrackListArgs): ZrythmOperationReport;
  };

  transport: {
    /** Set the transport play state (rolling, pause requested, ...). Kind: control. */
    set_play_state (args: ZrythmTransportSetPlayStateArgs): ZrythmOperationReport;
    /** Move the playhead to a position in ticks. Kind: control. */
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
