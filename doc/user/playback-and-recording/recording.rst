.. SPDX-FileCopyrightText: © 2020, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _recording:

Recording
=========

A recording takes three steps: the tracks are armed for recording, the
record button of the transport is switched on, and the playback starts.
Each armed track then records what arrives at its input into a new
clip. :ref:`transport-controls` has the playback.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A recording in progress: (1) the record button of the transport,
   blinking, (2) the armed track with its record button lit, (3) the
   clip that grows on the new lane, (4) the REC item of the status bar

Arming Tracks
-------------

A track records only while it is armed. The record button of the
:ref:`track header <track-header>` arms the track, and the record
button of its :ref:`Fader <tracks/inspector-page:Fader>` does the same.
Only audio, instrument, MIDI and chord tracks can record, so only they
have the button. Any number of tracks can be armed at once, and each
records into clips of its own.

Selecting a track arms it as well, and disarms the tracks that the
previous selection had armed. This behavior is on by default and has
no switch yet; the :ref:`Tracklist Settings
<tracks/tracklist:Tracklist Settings>` notice of the Tracks chapter
describes the state. A track armed by hand stays armed.

An armed track records nothing before the playback starts.

Monitoring the Input
--------------------

An audio track has the combo box :guilabel:`Monitoring` in the
:ref:`Inputs <track-inputs>` section of the Track Inspector.
:guilabel:`Auto`, the default, sends the input of the track to its
output while the track is armed, so the input is heard through the
inserts, the fader and the pan of the track. :guilabel:`On` sends it
always and :guilabel:`Off` never.

A MIDI track has no monitoring switch. It passes its input to its
output at all times, so the instrument of an instrument track sounds
whenever a key is played, whether or not the track is armed and whether
or not the playback runs. The section :guilabel:`MIDI Input` of the
Track Inspector chooses the device and the channel the track listens
to (:ref:`track-inputs`).

Recording Audio and MIDI
------------------------

The record button of the transport arms the transport; the recording
starts with the playback, started by the play button or :kbd:`Space`.
While the recording runs, the record icon and the REC item of the
status bar blink, the playhead takes the record colour, and the
playhead cannot be moved.

The audio of a recording is taken from the input of the track, before
the input gain, the inserts and the fader, so the recorded clip holds
the raw input. MIDI is recorded from the hardware input chosen in the
MIDI Input section, with the channel filter of that section. The
recording ends when the playback pauses. Switching the record button off
while the playback runs also stops the recording of every armed track,
and switching it on again starts a new take. A recording from its first
clip to its end is one entry in the undo history, named Record.

A count-in and a recording preroll exist as settings in bars, both 0
by default. A count-in holds the playhead for its bars while the
metronome counts them, before the playback starts
(:ref:`transport-controls`). A preroll starts the playback that many
bars before the position of the playhead and records only from the
position of the playhead on. The Preferences have no row for either
yet.

The Recorded Clips
------------------

Every take lands on a new lane of its track, below the existing lanes,
and the clip takes the name of the track (:ref:`track-lanes`). A chord
track has no lanes, so its take goes onto the track itself. An audio
recording is stored as 32-bit float blocks in the pool of the project;
no WAV file is written. The clip starts where the recording started
and grows with the recorded audio. Silence is not detected: a clip is
created from the first recorded block on, whatever its content, and its
length is at least one tick.

A MIDI recording shows a note in the clip only when the note is
released; its start is the note-on and its end the note-off. A note
that is still held when the recording ends is ended at the end of the
last recorded block. Control changes, pitch bend, channel pressure,
poly key pressure and program changes are recorded as well. Nothing
is quantized; the notes keep the positions at which they were played.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A track after three takes: (1) the three lanes with one clip each,
   named after the track, (2) the MIDI clip of the third take with its
   notes

Recording Modes
---------------

The arrow of the record button opens the menu with the recording mode
and the punch switch. The recording mode decides what happens to the
take that ended when a new take starts. A new take starts whenever the
recording is interrupted: when the record button is switched on again,
when the playhead jumps back at the loop end, or when a new pass of the
punch range starts.

:guilabel:`Create takes` is the default. Each take goes to a new lane
of the track.

:guilabel:`Create takes (mute previous)` does the same and mutes the
clip of the take before when the next take starts.

Loop recording therefore gives one take per pass: with the loop on,
every pass ends at the loop end, the playhead jumps back, and the next
pass records a new clip on a new lane. Takes are not numbered: the
clips carry the name of the track, and each lane is numbered by its
position.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The menu of the record button: (1) Create takes, selected, (2)
   Create takes (mute previous), (3) Punch in/out

Overwrite Events and Merge Events
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. not-available::

   Zrythm 1 had the recording modes Overwrite events, which replaced
   the existing events of a track while recording, and Merge events,
   which added the recorded events to the existing ones. Zrythm 2 has
   the two takes modes only; the other two are not implemented yet.
   The manual of Zrythm 1 describes them at
   https://manual.zrythm.org/en/stable/playback-and-recording/recording.html.

Punch In/Out
------------

:guilabel:`Punch in/out` in the menu of the record button switches the
punch mode on. With it on, the recording of every armed track starts
when the playhead reaches the punch in position and stops at the punch
out position, while the playback runs on. :ref:`loop-points-and-markers`
describes the punch range and its state in Zrythm 2.

Start on MIDI Input
-------------------

The preference :guilabel:`Start Playback On MIDI Input` starts the
playback when a MIDI note arrives (:ref:`transport-controls`). With
the record button switched on and the tracks armed, the recording
starts with that playback. The preference itself does not switch the
recording on.

Recording Automation
--------------------

An automation track has three modes, set with the buttons at the
bottom of its row (:ref:`automation`): :guilabel:`On`,
:guilabel:`Touch` or :guilabel:`Latch`, and :guilabel:`Off`. With
:guilabel:`On`, the parameter follows the automation during playback.
With :guilabel:`Touch` or :guilabel:`Latch` active, the parameter does
not follow the automation, and a click on the active button switches
between the two.

.. not-available::

   In Zrythm 1, the Touch and Latch modes recorded the movements of a
   control as automation while the playback ran: Latch from the start
   of the playback, Touch only while the control was moved. Zrythm 2
   records no automation yet; the two modes can be selected and record
   nothing. The manual of Zrythm 1 describes them at
   https://manual.zrythm.org/en/stable/playback-and-recording/recording.html.
