.. SPDX-FileCopyrightText: © 2020, 2024, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
   This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _glossary:

Glossary
========

The glossary explains the terms that this manual uses for the parts of
Zrythm and for the concepts of digital audio. Each entry names the page
that describes the term in detail.

.. glossary::
   :sorted:

   Access token
     An access token authenticates a client of the MCP server of Zrythm.
     Its grant decides what the client can do: :guilabel:`Read Only`,
     :guilabel:`Read & Control` or :guilabel:`Full Access`
     (:ref:`mcp-server`).

   ADSR
     An :abbr:`ADSR (Attack, Decay, Sustain, Release)` envelope is a
     control signal that a note starts: it rises during the attack, falls
     to the sustain level during the decay, holds that level while the
     note lasts and falls during the release. The built-in modulator
     :guilabel:`ADSR` turns notes into such a signal
     (:ref:`modular-built-in-modulators`).

   Amount knob
     Each connection into a parameter has an amount knob in the parameter
     slot on the node. It scales the signal of the connection from -100
     percent to 100 percent, and a new connection starts at 100 percent
     (:ref:`modular-connections`).

   AppImage
     An AppImage is a program for GNU/Linux that ships as one file and
     runs without an installation. Zrythm publishes its builds for
     GNU/Linux as AppImages (:ref:`installers`).

   Arrangement panel
     The Arrangement panel fills the center of the project window. It
     holds the tracklist, the clip launcher and the timeline
     (:ref:`panels`).

   Audio backend
     The audio backend is the software layer between Zrythm and the sound
     hardware. Zrythm uses ALSA on GNU/Linux, CoreAudio on macOS, and on
     Windows WASAPI, DirectSound or ASIO
     (:doc:`/configuration/device-setup`).

   Audio device
     The audio device is the hardware or the virtual device that Zrythm
     plays and records through. It is chosen in the Audio/MIDI Setup
     (:doc:`/configuration/device-setup`).

   Audio editor
     The audio editor is the clip editor of an audio clip. It shows the
     waveform of the clip and holds the Transform Stack
     (:ref:`audio-editor`).

   Audio Unit
     :abbr:`AU (Audio Unit)` is the plugin standard of Apple for macOS.
     Zrythm hosts Audio Unit plugins on macOS (:ref:`scanning-plugins`).

   Automation
     Automation changes a parameter over time along the timeline. The
     values lie in automation clips on automation tracks, and the
     automation editor edits them (:ref:`automation`). A modulator moves
     a parameter as well; that is modulation (:ref:`modular-panel`).

   Automation clip
     An automation clip holds the automation points of one parameter of
     its track (:ref:`clips`).

   Automation editor
     The automation editor is the clip editor of an automation clip. It
     shows the automation points as circles that a curve joins
     (:ref:`automation-editor`).

   Automation point
     An automation point is one value of an automation at one position,
     shown as a circle in the automation editor. The curve between two
     points decides how the value moves from one to the next
     (:ref:`automation-curves`).

   Automation track
     An automation track is a row under a track that holds the automation
     of one parameter of the track, for example the volume of its fader
     (:ref:`automation`).

   Balance
     The balance sets how the signal of a stereo channel divides between
     the left and the right channel. The knob of a channel reads
     :guilabel:`C` in the middle and otherwise the side and the amount, as
     in :guilabel:`L40` (:ref:`Fader <tracks/inspector-page:Fader>`).

   Bar
   Beat
     A bar is one unit of a piece of music, as the time signature counts
     it, and a beat is one count within the bar. Zrythm counts bars and
     beats from 1 in every :term:`position`.

   Built-in
     The plugins that ship with Zrythm have the format Built-in. They are
     always available and are never scanned (:ref:`scanning-plugins`).

   Built-in modulators
     Zrythm comes with six built-in modulators: Macro, LFO, Envelope
     Follower, MIDI to CV, ADSR and Math. Five of them show their controls
     in their node (:ref:`modular-built-in-modulators`).

   Buffer size
     The buffer size is the number of samples that Zrythm processes at
     once. A smaller buffer makes the sound react sooner and gives the
     processor more work (:doc:`/configuration/device-setup`).

   Bus
     Some other digital audio workstations call a :term:`group` a bus
     (:ref:`routing`).

   Bypass
     Bypassing a plugin switches it off while it stays in its slot. The
     round button of a slot and the bypass button of the plugin window do
     it (:ref:`plugin-slots`).

   BPM
     :abbr:`BPM (Beats Per Minute)` is the number of beats in a minute,
     the tempo. A new project starts at 120 BPM (:ref:`tempo-map`).

   Cache folder
     The cache folder holds what Zrythm can build again: the plugin
     catalog and the log files. Its place is stated in :ref:`Files and
     Directories <files-and-directories>`.

   Channel
     A track that carries audio or MIDI has a channel, with a fader and
     inserts; every channel except the master has sends. The channel
     shows in the strip of the Mixer and in the Track Inspector
     (:ref:`mixer`).

   Chord
     A chord is described by a root note, a chord type, an accent, an
     optional bass note and an inversion, and its name is built from these
     parts: ``Amin`` is A minor and ``CMaj 7`` adds a seventh
     (:ref:`harmony`).

   Chord editor
     The chord editor is the clip editor of a chord clip. It shows the
     chord objects of the clip (:ref:`chord-editor`).

   Chord object
     A chord object spans the time from its position to the next chord
     object, or to the end of the clip, and shows the name of its chord.
     It has no length of its own (:ref:`chord-editor`).

   Chord Pad
     The Chord Pad is a tab of the bottom panel. It holds pads, and each
     pad plays one chord while it is pressed (:ref:`chord-pad-panel`).

   Chord Selector
     The Chord Selector builds a chord from its parts or lists the
     diatonic chords of the scale at the playhead (:ref:`chord-selector`).

   Chord suggestions
     Chord suggestions are the chords that may follow the chord of a pad
     that was pressed. They come from the scale at the playhead
     (:ref:`chord-pad-panel`).

   Chord track
     The Chord track holds the harmony of a project: the chords in chord
     clips and the scales in scale objects (:ref:`harmony`).

   CLAP
     :abbr:`CLAP (Clever Audio Plugin)` is an open plugin standard.
     Zrythm hosts CLAP plugins itself (:ref:`scanning-plugins`).

   Clip
   MIDI clip
   Audio clip
   Chord clip
     A clip is a stretch of material on a track, with a start and an end.
     A MIDI clip holds notes, an audio clip refers to audio, and a chord
     clip holds chord objects (:ref:`clips`).

   Clip editor
     The clip editors are the four editors of the Editor panel: the piano
     roll, the audio editor, the automation editor and the chord editor
     (:ref:`clip-editors`).

   Clip launcher
     The clip launcher plays clips from a grid of scenes and tracks. It is
     a pane of the Arrangement panel between the tracklist and the
     timeline, and it is experimental (:ref:`clip-launcher`).

   Clip slot
     Every scene has a clip slot for every track, and each slot holds one
     clip. The launch button of a slot starts and stops its clip
     (:ref:`clip-slots`).

   Clip start
   Loop start
   Loop end
     The playback of a clip begins at its clip start, runs to its loop
     end, jumps back to its loop start and repeats from there until the
     clip ends. The ruler of the clip editors shows the clip start as a
     red tab and the loop start and the loop end as green brackets
     (:ref:`editor-ruler`).

   Connection
     In the Modular panel, a connection joins an output port to an input
     port of the same signal type. Zrythm makes some connections itself;
     they are drawn dashed and grey and are read-only. Connections made
     by hand are solid and take the color of their signal
     (:ref:`modular-connections`).

   Count-in
     A count-in is a number of bars that the metronome counts before the
     playback starts, set in bars and 0 by default
     (:ref:`transport-controls`).

   Cue point
     The cue point is the position that the playhead returns to when the
     playback stops, while the preference :guilabel:`Return To Cue` is on
     (:ref:`loop-points-and-markers`).

   CV
     :abbr:`CV (Control Voltage)` is a control signal in the Modular
     panel. A port with the signal type CV carries it, a parameter takes
     only CV, and a plugin with at least one CV output is a modulator
     (:ref:`plugin-types`).

   DAW
     A :abbr:`DAW (Digital Audio Workstation)` is software for composing,
     recording, editing, arranging, mixing and mastering audio and MIDI
     data. Zrythm is one (:ref:`faq`).

   dBFS
     Decibels relative to full scale (:abbr:`dBFS`) state a level, with 0
     dBFS as the full scale of the audio. The meters of the Mixer and the
     peak readouts under them show levels in dBFS, and a peak above 0
     dBFS takes the error color (:ref:`mixer`).

   Diatonic
     The diatonic chords of a scale use only the notes of the scale. The
     Chord Selector lists them for the scale at the playhead, each with
     its degree (:ref:`chord-selector`).

   Direct output
     The direct output of a track is the track whose input receives the
     output of the track. The route control at the bottom of a strip in
     the Mixer sets it (:ref:`routing`).

   DSSI
     :abbr:`DSSI (Disposable Soft Synth Interface)` is a plugin standard
     for instrument plugins on GNU/Linux. Zrythm 1 hosted DSSI plugins;
     Zrythm 2 does not scan or load them (:ref:`scanning-plugins`).

   DSP
     :abbr:`DSP (Digital Signal Processing)` is the processing of audio by
     computation. The DSP load in the toolbar shows how much of the
     available processing time the audio engine uses
     (:ref:`main-toolbar`).

   DSP load
     The DSP load shows how much of the available processing time the
     audio engine uses. Its bar stands next to the master displays in the
     toolbar (:ref:`main-toolbar`).

   Dummy audio device
     The dummy audio device takes the place of the audio device with a
     fixed sample rate and buffer size. The option
     :option:`--dummy <zrythm --dummy>` selects it (:ref:`command-line`).

   Editor panel
     The Editor panel is the tab :guilabel:`Editor` of the bottom panel.
     It shows the clip editor of the clip that is selected in the
     timeline (:ref:`clip-editors`).

   Effect
     An effect is a plugin that processes audio. It goes into
     :guilabel:`Inserts` of any track with an audio channel
     (:ref:`plugin-types`).

   Export
     Exporting writes the audio of a project into a file that other
     programs can read (:ref:`exporting`).

   Fader
     The fader is the volume control of a channel and the last stage of
     its signal flow. It sets the volume from +6 decibels down to silence
     (:ref:`Fader <tracks/inspector-page:Fader>`).

   Fade
     A fade is a change of the gain of an audio clip over a short time.
     The fade-in starts at the clip start, and the fade-out ends at the
     clip end (:ref:`audio-fades`).

   File Browser
     The File Browser shows the files of the system. It is a tab of the
     right panel (:ref:`file-browser`).

   Folder track
     A folder track carries no signal and has no strip in the Mixer. It
     brings order into the tracklist only (:ref:`folder-track`).

   Format
     Every plugin has a format, the standard it was built for: CLAP, LV2,
     VST3, Audio Unit, LADSPA or Built-in (:ref:`scanning-plugins`).

   Free software
     Free software is software that its users can run, study, share and
     improve. Zrythm is free software under the GNU Affero General Public
     License (:ref:`faq`).

   FX track
     A track that receives sends only, never a direct output, is called
     an FX track: an audio FX track or a MIDI FX track (:ref:`routing`).

   Generic interface
     Every plugin that brings no interface of its own gets a generic
     interface: a window with the header of Zrythm and a list of the
     parameters of the plugin. LADSPA and Audio Unit plugins and the
     built-in plugins always use it (:ref:`plugin-window`).

   Global rack
     The project has one global rack. Its modulators appear in both scopes
     of the Modular panel (:ref:`modular-racks`).

   Group
     Zrythm calls a track that sums the direct outputs of other tracks a
     group: an audio group track or a MIDI group track (:ref:`routing`).

   Instrument
     An instrument is a plugin that turns MIDI into audio, such as a
     synthesizer. It goes into the :guilabel:`Instrument` section of an
     instrument track, which holds one instrument (:ref:`plugin-types`).

   Inserts
     :guilabel:`Inserts` is the slot list that holds the effects of a
     track (:ref:`plugin-slots`).

   JACK
     :abbr:`JACK (JACK Audio Connection Kit)` is a sound server for
     GNU/Linux that connects audio and MIDI between programs. Zrythm 2 has
     no JACK backend and exposes no ports to JACK or to PipeWire; it
     reaches PipeWire through ALSA (:doc:`/configuration/device-setup`).

   Job
     A job is work that takes longer than a call of an operation: saving a
     project, instantiating a plugin, duplicating a track, running a
     script. The call returns at once, and the report of the job says how
     it ended (:ref:`operations`).

   Kind
     Every operation has a kind that states what it touches: Edit changes
     the project, Control changes the state of the application, and Query
     returns data and changes nothing (:ref:`operations`).

   LADSPA
     :abbr:`LADSPA (Linux Audio Developers Simple Plugin API)` is an old
     plugin standard for effects. Zrythm hosts LADSPA plugins on
     GNU/Linux (:ref:`scanning-plugins`).

   Lane
     Instrument, audio and MIDI tracks can hold clips on several lanes,
     one under the other, so that clips which overlap in time do not have
     to share a row. A new track has one lane (:ref:`track-lanes`).

   Latency
     Latency is the delay that the audio device or a plugin adds to the
     signal. The diagnostics button of a plugin window shows the latency
     of the plugin in samples and in milliseconds (:ref:`plugin-window`).

   LFO
     An :abbr:`LFO (Low-Frequency Oscillator)` outputs a slow waveform
     that moves a parameter back and forth. The built-in modulator
     :guilabel:`LFO` of Zrythm offers a sine, a triangle, a saw and a
     square wave (:ref:`modular-built-in-modulators`).

   Listen
     Listen leaves the other tracks in the mix: it lowers the whole
     monitor output by the level :guilabel:`Dim` and adds the listened
     track at the level :guilabel:`Listen` (:ref:`monitor-section`).

   Loop range
   Loop points
     The loop range is the part of the timeline that the transport repeats
     while the loop is on. Two triangles at the top edge of the ruler mark
     its start and its end, with a band between them
     (:ref:`loop-points-and-markers`).

   LV2
     :abbr:`LV2 (LADSPA Version 2)` is an open plugin standard with a
     small core and extensions for advanced functions. Zrythm hosts LV2
     plugins itself (:ref:`scanning-plugins`).

   Marker
     Markers name positions on the Marker track, such as a verse or a
     chorus. A new project starts with the markers Start and End
     (:ref:`loop-points-and-markers`).

   Marker track
     The Marker track holds the markers of the project. It sits with the
     pinned tracks at the top of the tracklist (:ref:`marker-track`).

   Master track
     Every track that puts out audio is routed to the Master track when
     it is added, and the Master track hands the summed audio to the
     Monitor Section. Every project has one Master track
     (:ref:`master-track`).

   MCP
   Model Context Protocol
     The :abbr:`MCP (Model Context Protocol)` lets a program ask another
     program to do work. Zrythm runs an MCP server that offers the
     operations of the open project as tools (:ref:`mcp-server`).

   MCP server
     The MCP server of Zrythm runs inside the application and offers
     every operation of the open project as a tool, so that an AI
     assistant or another program can read, control and edit the project.
     It is off by default and needs access tokens (:ref:`mcp-server`).

   Metronome
     The metronome clicks on every beat while the project plays, and the
     click on the first beat of a bar is the emphasized one. The metronome
     button of the transport switches it on and off
     (:ref:`transport-controls`).

   MIDI
     :abbr:`MIDI (Musical Instrument Digital Interface)` is a standard
     that describes notes and other events of a performance as messages,
     with a channel, a note number and a velocity. MIDI clips hold notes,
     and MIDI tracks and MIDI effects process them (:ref:`midi-track`).

   MIDI effect
     A MIDI effect is a plugin that changes MIDI events. It goes into
     :guilabel:`MIDI FX` of a track whose channel takes MIDI
     (:ref:`plugin-types`).

   MIDI file
     A MIDI file (:abbr:`SMF (Standard MIDI File)`) stores MIDI events in
     tracks. Zrythm reads files of type 0, type 1 and type 2 whose time
     is measured in ticks per quarter note, and it imports their notes
     and track names (:doc:`/plugins-files/audio-midi-files/overview`).

   MIDI FX
     :guilabel:`MIDI FX` is the slot list that holds the MIDI effects of
     a track. It stands on tracks whose channel takes MIDI
     (:ref:`plugin-slots`).

   MIDI input
     A MIDI input is a source of MIDI events, such as a keyboard. An
     input is switched on in the Audio/MIDI Setup, and each track that
     takes MIDI picks one of them in its section :guilabel:`MIDI Input`
     (:doc:`/configuration/device-setup`).

   MIDI note
   Note
     A MIDI note is a note event with a note number and a velocity.
     Zrythm numbers the notes from C-1 to G9, and middle C is C4
     (:ref:`piano-roll-keys`).

   Mixdown
     The mixdown is the audio file that an export writes: the whole
     project as one file (:ref:`export-audio-and-midi`).

   Mixer
     The Mixer is a tab of the bottom panel. It shows one strip for each
     track that has a channel and is visible in the tracklist, and the
     master strip (:ref:`mixer`).

   Modulation
     Modulation moves a parameter with the signal of a modulator. It is
     separate from automation, which changes a parameter over time along
     the timeline (:ref:`modular-panel`).

   Modulator
     A modulator is a plugin with at least one CV output; its signal feeds
     the parameters of other plugins or their CV inputs. It goes into a
     modulator rack (:ref:`plugin-types`).

   Modulator rack
   Rack
     A rack holds modulators in an order and has no processing of its
     own. Every track except the folder track and the Marker track has a
     modulator rack (:ref:`modular-racks`).

   Monitor Section
     The Monitor Section is a tab of the right panel. It sets what the
     audio device plays (:ref:`monitor-section`).

   Monitoring
     Monitoring sends the live input of a track to its output, so that it
     is heard through the inserts, the fader and the pan of the track.
     :guilabel:`Auto` does so while the track is armed for recording,
     :guilabel:`On` always and :guilabel:`Off` never (:ref:`recording`).

   Mono
   Stereo
     A mono signal has one channel. A stereo signal has two channels,
     left and right. A mono file becomes stereo when it is imported.

   Mute
     Mute silences the track, and with it the sends after its fader and
     the track that receives its direct output (:ref:`monitor-section`).

   Node
     A node is one card of the Modular panel, with the name of its
     processor and one row for each of its ports. A node stands for a
     processor of a track, a modulator, a track collapsed into one node,
     or a hardware input or output (:ref:`modular-racks`).

   Operation
     An operation is one named action on the open project and on the
     application around it, such as adding a track or starting playback.
     Scripts and MCP clients call the same operations as the interface
     (:ref:`operations`).

   Panel
     Everything in the project window except the menu bar, the toolbar
     and the status bar is a panel, and every panel has a tab. Panels can
     be moved, docked and floated (:ref:`panels`).

   Parameter
     A parameter is a value of a processor that can be set, such as the
     gain of a fader or the cutoff of a filter. Parameters can be
     automated and modulated, and the Plugin Inspector lists the
     parameters of a plugin (:ref:`plugin-inspector-page`).

   Parameter slot
     A parameter slot is the row of a node in the Modular panel that holds
     a connection into a parameter and its amount knob. A parameter has a
     slot only while a connection leads into it (:ref:`modular-connections`).

   Pinned track
     Pinned tracks stay at the top of the tracklist while the rest of the
     list scrolls in step with the timeline (:ref:`tracklist`).

   Piano roll
     The piano roll is the clip editor of a MIDI clip. It shows the notes
     as bars in a grid, with a keyboard at the left and a lane for the
     velocities below (:ref:`piano-roll`).

   Playhead
     The playhead is the current position in the project. The playback
     starts from there, and a recording starts there too
     (:ref:`transport-controls`).

   Plugin
     A plugin is a program that Zrythm runs in its processing: an
     instrument, an effect, a MIDI effect or a modulator. The type of a
     plugin decides where it can be placed (:ref:`plugin-types`).

   Plugin Browser
     The Plugin Browser lists the plugins that Zrythm found on the
     system. It is a tab of the right panel (:ref:`plugin-browser`).

   Plugin catalog
     The plugin catalog is the file :file:`known_plugins.json` in the
     cache folder. Zrythm writes it when a scan finishes and reads it at
     startup (:ref:`scanning-plugins`).

   Plugin Inspector
     The Plugin Inspector is a tab of the left panel. It shows the
     parameters of the plugin that was selected last
     (:ref:`plugin-inspector-page`).

   Plugin scan
     A plugin scan searches the system for plugins. It runs in the
     background each time Zrythm starts, and the plugin scanner opens
     every plugin file (:ref:`scanning-plugins`).

   Plugin scanner
     The plugin scanner is a separate program that opens each plugin file
     during a scan, so that a plugin which crashes cannot take Zrythm
     down with it (:ref:`scanning-plugins`).

   Plugin window
     The plugin window shows the interface of a plugin, usually under a
     header of Zrythm with the bypass button, the preset selector and
     the diagnostics button. Some CLAP and LV2 plugins open a window of
     their own without that header (:ref:`plugin-window`).

   Pool
     The pool is the folder :file:`pool` of a project. It holds the audio
     of the project, in the folder :file:`blocks` (:ref:`project-folder`).

   Port
     A port is an input or an output of a processor with one signal type:
     audio, MIDI, CV or a parameter. On a node of the Modular panel, each
     port is a row with a dot whose color gives the signal type
     (:ref:`modular-racks`).

   Position
     Zrythm writes a position as four numbers separated by dots:
     bar.beat.sixteenth.tick. Bar, beat and sixteenth are counted from 1
     and the tick from 0 (:ref:`transport-controls`).

   Pre-fader and post-fader
     A send taps the signal of a track either before or after its fader.
     A send after the fader follows the fader, and a send before the
     fader keeps its level while the fader moves (:ref:`track-sends`).

   Preset
     A preset is a stored set of values of the parameters of a plugin.
     The preset selector of the plugin window steps through the presets
     that the plugin offers; Zrythm does not save presets
     (:ref:`plugin-window`).

   Project
     A project holds the work on one piece of music: the tracks with
     their clips and automation, the tempo map, the plugins with their
     settings and the audio that the project uses. A project is a folder
     (:ref:`projects`).

   Project window
     The project window is where a project is edited
     (:ref:`zrythm-interface`).

   Punch range
     The punch range bounds a recording. With :guilabel:`Punch in/out`
     switched on, the recording starts when the playhead reaches the punch
     in position and stops at the punch out position
     (:ref:`loop-points-and-markers`).

   Range
     A range is a selection of time between two positions. In the audio
     editor, a drag on the waveform selects a range of the audio
     (:ref:`audio-range`).

   Region
     The name of a :term:`clip` in Zrythm 1.

   Report
     Every call of an operation returns a report that says what happened:
     ``applied``, ``refused`` or ``error``, with the reason of a refusal,
     the result and the revision (:ref:`operations`).

   Revision
     The revision is the number of the latest entry in the journal of the
     undo history. Every push, undo, redo and abort adds an entry, and an
     Edit operation must receive the revision that its caller last saw
     (:ref:`operations`).

   Sample rate
     The sample rate is the number of samples that the audio device plays
     in a second (:doc:`/configuration/device-setup`).

   Scale
     A scale is a root note and a scale type, such as A Aeolian. It lies
     in a scale object on the Chord track (:ref:`harmony`).

   Scale object
     A scale object lies in the strip at the bottom of the Chord track and
     has no length. A double click on it opens the scale selector
     (:ref:`harmony`).

   Scene
     A scene is a column of the clip launcher, with one clip slot for
     every track. The clips of its slots start together when the scene is
     played (:ref:`clip-slots`).

   Scope
     The Modular panel has two scopes, shown by the tabs
     :guilabel:`Tracks` and :guilabel:`Global`. The Tracks scope shows the
     processors of the selected track, and the Global scope shows the
     whole project (:ref:`modular-panel`).

   Script
     A script is a JavaScript file that calls the operations of the open
     project through a global object named ``zrythm`` (:ref:`scripts`).

   Search paths
     The search paths are the extra folders that the plugin scan reads,
     set on the page :guilabel:`Plugins` of the Preferences. The default
     plugin locations are always scanned as well
     (:ref:`scanning-plugins`).

   Send
     A send feeds a copy of the signal of a track to another destination,
     such as an FX track, while the original signal goes on to the output
     of the track (:ref:`track-sends`).

   SF2
     :abbr:`SF2 (SoundFont 2)` is a file format for sample-based
     instruments. Zrythm 1 hosted SF2 plugins; Zrythm 2 does not scan or
     load them (:ref:`scanning-plugins`).

   SFZ
     SFZ is a file format for sample-based instruments. Zrythm 1 hosted
     SFZ plugins; Zrythm 2 does not scan or load them
     (:ref:`scanning-plugins`).

   Sidechaining
     Sidechaining makes an effect react to the signal of another track. A
     track sends its signal to the sidechain input of a plugin on another
     track (:ref:`routing`).

   Slot
     A slot holds one plugin in a slot list and shows its name and a
     button that activates or bypasses it (:ref:`plugin-slots`).

   Slot list
     The plugins of a track stand in slot lists: :guilabel:`MIDI FX`,
     :guilabel:`Instrument` and :guilabel:`Inserts` in the Track
     Inspector, and :guilabel:`MIDI FX` and :guilabel:`Inserts` in the
     strip of the Mixer. The signal passes through a list in the order of
     the slots (:ref:`plugin-slots`).

   Snap grid
   Snap point
     Whatever is moved, created or cut in the timeline and in the clip
     editors lands on the snap grid while snapping is switched on.
     :guilabel:`Snap Length` sets the distance between the snap points
     (:ref:`snap-grid`).

   Solo
     Solo silences every other track except the master. Several tracks
     can be soloed at once, and solo does not override a mute of the same
     track (:ref:`monitor-section`).

   Startup window
     Zrythm starts with the startup window, where a project is created or
     opened. At the first start it shows the welcome pages
     (:ref:`opening-projects`).

   Stems
     Stems are the export of the selected tracks of a project into one
     file per track. The Export dialog has the entry :guilabel:`Stems`,
     but the export always writes the mixdown
     (:ref:`export-audio-and-midi`).

   Take
     A take is one recorded pass of a track. With the record mode
     :guilabel:`Create takes`, every pass of a looped recording lands on
     a new lane of the track. A take of the Chord track, which has no
     lanes, goes onto the track itself (:ref:`track-lanes`).

   Tap point
     The tap point of a send states where the send takes its copy of the
     signal: before or after the fader of the track (:ref:`track-sends`).

   Template
     A template is a project folder that lies in a templates folder. A
     project that is created from a template takes its tracks, clips,
     plugins and audio (:ref:`project-templates`).

   Tempo
     The tempo is the speed of the music in beats per minute. The tempo of
     a project is part of its tempo map (:ref:`tempo-map`).

   Tempo badge
     The tempo badge is the badge with a note sign in the header of an
     audio clip in the Musical timebase whose source has a tempo. When the
     clip is stretched, it shows the tempo of the source, an arrow and
     the tempo of the project (:ref:`timebase`).

   Tempo change
   Time signature change
     A tempo change and a time signature change are objects on the tempo
     map, like clips and markers. A tempo change carries the curve from
     its tempo to the tempo of the next change (:ref:`tempo-map`).

   Tempo map
     The tempo map holds the tempo and the time signature of the project
     over its whole length. It starts with a base tempo and a base time
     signature at the beginning of the timeline, 120 BPM and 4/4 in a new
     project (:ref:`tempo-map`).

   Tick
     A tick is the smallest unit of time in a position. A quarter note has
     960 ticks and a sixteenth has 240 (:ref:`transport-controls`).

   Time signature
     The time signature states how many beats a bar has and which note
     value counts as a beat, as in 4/4. The base time signature is set in
     the transport bar, with a numerator from 1 to 16 and a denominator
     of 2, 4, 8 or 16 (:ref:`transport-bar`).

   Timebase
     The timebase of a clip decides how the clip reacts to a change of
     the tempo map. In the Musical timebase the clip keeps its position in
     bars and beats, and in the Absolute timebase it keeps its position in
     time (:ref:`timebase`).

   Timeline
     The timeline is the part of the Arrangement panel to the right of
     the tracklist. From top to bottom it holds the ruler, the part with
     the pinned tracks, the part with the other tracks and the minimap
     (:ref:`timeline`).

   Toast
     A toast is a short message at the top right corner of the project
     window that goes away on its own after a while. Information and
     success toasts go after 5 seconds, warnings after 10 and errors
     after 30 (:ref:`notifications`).

   Track
     A project keeps its material in tracks: an instrument with its
     notes, a recorded take, an effect that several tracks share, or a
     marker that names a section of the song. Every track has a header in
     the tracklist and a row of its own in the timeline (:ref:`tracks`).

   Track Inspector
     The Track Inspector is a tab of the left panel. It shows the settings
     of the selected track (:ref:`track-inspector`).

   Track Processor
     The Track Processor is the first processor of a track. It brings
     together what the track plays, the clips in the timeline and the live
     input (:ref:`signal-flow`), and it is the first node of a track in
     the Tracks scope of the Modular panel (:ref:`modular-panel`).

   Track type
     Zrythm has eleven types of tracks: Instrument, Audio, MIDI, Audio
     FX, MIDI FX, Audio Group, MIDI Group, Folder, Master, Chord and
     Marker. The type decides what a track takes in, what it puts out and
     what it holds (:doc:`/tracks/track-types`).

   Tracklist
     The tracklist holds the headers of the tracks, on the left of the
     Arrangement panel. The pinned tracks stay at its top while the rest
     scrolls (:ref:`tracklist`).

   Transaction
     A transaction groups several edits of one caller into one undo step.
     It ends with a commit or an abort, and while it is open only the
     caller that began it may edit (:ref:`operations`).

   Transform Stack
     The Transform Stack holds the audio functions applied to an audio
     clip, one entry per function, in the order of their application. The
     entries do not change the audio file (:ref:`transform-stack`).

   Transport
     The transport moves the project through time. Its controls sit in the
     middle of the toolbar and start and stop the playback and the
     recording (:ref:`playback-and-recording`).

   Undo history
   Undo step
     Zrythm records every change to the objects of a project in the undo
     history, and each undo step is named after its operation, such as
     ``Move Objects``. The history is not saved with the project
     (:ref:`common-operations`).

   Velocity
     The velocity is the force of a MIDI note, from 0 to 127. The velocity
     lane of the piano roll shows one bar per note whose height is the
     velocity (:ref:`velocity-editor`).

   VST2
     VST2 is the plugin standard before VST3. Zrythm 1 hosted VST2
     plugins; Zrythm 2 does not scan or load them
     (:ref:`scanning-plugins`).

   VST3
     VST3 is a plugin standard by Steinberg. Zrythm hosts VST3 plugins
     itself (:ref:`scanning-plugins`).

   WAV
     :abbr:`WAV (Waveform Audio File Format)` is an audio file format
     that keeps the audio without loss. Zrythm exports audio as a WAV
     file with two channels and 16 bits per sample
     (:ref:`export-audio-and-midi`).

   Xrun
     An xrun is a buffer that the audio engine did not process in time:
     an overrun or an underrun. Xruns are audible as crackles or pops,
     and the tooltip of the DSP load bar shows their number
     (:ref:`main-toolbar`).

   zrythm-headless
     :program:`zrythm-headless` is the program that opens or creates the
     project of the command line without showing a window. It takes the
     same options as :program:`zrythm` and needs a project
     (:ref:`command-line`).

   Zrythm user path
     The Zrythm user path is the folder where Zrythm keeps its data: the
     audio and MIDI device setup, the templates of the user and icon
     themes of the user. Its place is stated in :ref:`Files and
     Directories <files-and-directories>`.
