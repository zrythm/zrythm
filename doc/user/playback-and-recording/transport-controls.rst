.. SPDX-FileCopyrightText: © 2019-2021, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _transport-controls:

Transport Controls
==================

The transport controls sit in the middle of the :ref:`toolbar
<main-toolbar>`. The :ref:`interface chapter <transport-bar>` shows
where each control lies and how the readouts are edited in place. This
page covers what the controls do while the project plays. :doc:`recording`
has the record button and its menu.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The transport controls while the project plays: (1) seek backward
   and seek forward, (2) skip to start, (3) play and pause, showing the
   pause icon, (4) the loop, switched on, (5) record, (6) the
   metronome, (7) the position readout

The Playhead and Its Position
-----------------------------

The playhead is the current position in the project. The playback
starts from there, and a recording starts there too. The timeline draws
it as a vertical line over all tracks, with a small triangle in the
ruler. Both take the accent colour of the theme and switch to the
record colour while a recording runs.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The playhead in the timeline: (1) the triangle in the ruler, (2) the
   line over the tracks, (3) the position readout of the transport bar
   at the same position

Zrythm writes a position as four numbers separated by dots:

::

  bar.beat.sixteenth.tick

Bar, beat and sixteenth are counted from 1 and the tick from 0, so
``3.2.4.120`` is the fourth sixteenth of the second beat of the third
bar, plus 120 ticks. A quarter note has 960 ticks and a sixteenth has
240. How many ticks a beat and a bar hold follows from the time
signature (:ref:`tempo-map`). The position readout of the transport bar
shows the position of the playhead in this form, with the tick padded
to three digits, and it follows the playhead during playback.

Moving the Playhead
-------------------

A click or a drag in the ruler of the timeline puts the playhead at the
position under the pointer. The position snaps to the grid of the
timeline unless :kbd:`Shift` is held (:ref:`snap-grid`). The clip
editors use the same ruler with their own grid, so a click there moves
the same playhead (:ref:`editor-ruler`).

Dragging a part of the position readout, or scrolling the mouse wheel
over it, moves the playhead by whole units of that part: one bar, one
beat, one sixteenth or one tick at a time. The playhead cannot go
before the start of the timeline this way.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The seek buttons and the position readout: (1) seek backward and
   seek forward, (2) the four parts of the readout, with the cursor
   dragging the bar part

The seek buttons jump to the previous or the next snap point of the
timeline grid. The grid spacing is the note length of the
:ref:`Position Snap <position-snap>`, a quarter note by default. Seek
backward goes one point further when the playhead sits on a point
already, unless it sits at the start of the timeline. While the project
plays, it also goes one point further when the playhead passed that
point less than 240 milliseconds ago. With snapping switched off, the
forward button does nothing and the backward button moves the playhead
back by one tick.

The Audition tool plays from the position under the pointer while the
button is held and puts the playhead back where it was on release
(:ref:`edit-tools`).

A click in the tracks below the ruler does not move the playhead. The
view does not follow the playhead during playback either; the
:ref:`Playhead Tracking <editing/timeline:Playhead Tracking>` notice
describes the state. While a recording runs, the seek buttons and the
position readout are disabled and the ruler refuses the move.

Play and Pause
--------------

The play button starts the playback at the playhead and turns into the
pause button while the transport rolls. :kbd:`Space` does the same from
the keyboard and is registered for the whole project window, so it works
from any part of it. It is the only transport shortcut; the menu bar has
no Transport menu.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The play button in its two states: (1) the play icon while the
   transport is paused, (2) the pause icon while it rolls

Pause stops the playback and, while the preference :guilabel:`Return
To Cue` is on, puts the playhead back on the cue point
(:ref:`loop-points-and-markers`). Play starts from the playhead and
never jumps to the cue point. There is no stop button, and the skip to
start button between the seek buttons and the play button has no
function yet.

Loop
----

The loop button switches the loop of the timeline on and off. A new
project starts with the loop on, from bar 1 to bar 5. The range of the
loop is set in the ruler, and switching the loop off and on does not
move the playhead. :ref:`loop-points-and-markers` describes the range.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The loop button and the loop range: (1) the loop button of the
   transport bar, switched on, (2) the two loop markers and the band
   between them in the ruler

Metronome
---------

The metronome button switches the click on and off. While the project
plays, the metronome clicks on every beat, and the click on the first
beat of a bar is the emphasized one.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The metronome button with its menu open: (1) the button, (2) the
   arrow that opens the menu, (3) the single entry (coming soon)

A count-in exists as a setting in bars, 0 by default. With a count-in
set, the playback waits while the metronome counts the bars before the
playhead. The Preferences have no row for the count-in yet. The
count-in does not depend on the metronome: with the metronome switched
off, the playback still waits the same time, in silence.

The arrow next to the button opens a menu with the single entry
:guilabel:`(coming soon)`; the metronome options are not implemented
yet.

.. not-available::

   The metronome options of Zrythm 1 set the volume of the metronome.
   The metronome of Zrythm 2 has no volume control yet. The manual of
   Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/playback-and-recording/transport-controls.html.

Record Button
-------------

The record button arms the transport for recording; the recording
itself starts with the playback. The arrow next to it opens the menu
with the recording mode and the punch switch. :doc:`recording` covers
both.

Transport Preferences
---------------------

Two preferences of the transport stand in the group :guilabel:`Transport`
on the page :guilabel:`Playback & Mixing` of the Preferences.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The group Transport on the page Playback & Mixing of the
   Preferences: (1) Return To Cue, (2) Start Playback On MIDI Input

:guilabel:`Return To Cue` is on by default. It makes the pause return
the playhead to the cue point. With it off, the playhead stays where
the playback stopped.

:guilabel:`Start Playback On MIDI Input` is off by default. With it on,
a MIDI note that arrives starts the playback when the transport is not
rolling. The preference starts the playback only; it does not switch
the recording on.

Position Display
----------------

.. not-available::

   The position readout of Zrythm 1 switched by a right click between
   bars, beats, sixteenths and ticks and a time in minutes and seconds.
   The readout of Zrythm 2 shows bars, beats, sixteenths and ticks only
   and has no menu. The manual of Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/playback-and-recording/transport-controls.html.

JACK Transport
--------------

.. not-available::

   Zrythm 1 could follow the JACK transport or act as its master, with
   the options behind a right click on the position readout. Zrythm 2
   has no JACK transport synchronization yet. The manual of Zrythm 1
   describes it at
   https://manual.zrythm.org/en/stable/playback-and-recording/transport-controls.html.
