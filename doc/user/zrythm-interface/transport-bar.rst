.. SPDX-FileCopyrightText: © 2019, 2022, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _transport-bar:

Transport Controls
==================

The transport controls sit in the middle of the :ref:`toolbar
<main-toolbar>`, where they are in reach from anywhere in the window.
They move the playhead, start and stop playback and recording, and show
the position in the project.

.. figure:: /_static/img/interface-transport-controls.png
   :align: center

   The transport controls: (1) seek backward and seek forward, (2) skip
   to start, (3) play and pause, (4) loop, (5) record, (6) metronome, (7)
   tempo, (8) position, (9) time signature

Getting Around
--------------

.. figure:: /_static/img/interface-transport-playing.png
   :align: center

   The seek buttons and the play button, while the transport is playing

The playhead is where playback starts and where new clips land, so it
moves often. The seek buttons (1) jump to the previous or the next snap
point, which is a quick way to reach the next bar or beat, and the
play/pause button (3) starts and stops playback; the :kbd:`Space` key
does the same from the keyboard. The skip to start button (2) between
them has no function yet.

Readouts
--------

.. figure:: /_static/img/interface-readouts.png
   :align: center

   The three readouts of the transport controls: tempo, position and
   time signature

To the right of the buttons are three readouts, the tempo (7), the
position (8) and the time signature (9). All three follow the playhead,
so they always show the tempo and the time signature that are in effect
at that position. Each one can be changed in place: by dragging it up or
down, by scrolling the mouse wheel over it, or by holding :kbd:`Shift`
while dragging for finer steps.

.. figure:: /_static/img/interface-position-readout.png
   :align: center

   The position readout, zoomed

The position is shown as bar, beat, sixteenth and tick, for example
``3.2.4.120``. Dragging or scrolling the bar, the beat or the sixteenth
part moves the playhead by whole bars, beats or sixteenths, and the tick
part moves it by single ticks. While a recording runs, the readout is
disabled.

.. figure:: /_static/img/interface-tempo-readout.png
   :align: center

   The tempo readout with the dot that marks a tempo change at the
   playhead, and the Edit Base Tempo dialog

Dragging the tempo changes the base tempo, the one at the start of the
timeline: a wheel step is 1 BPM, and with :kbd:`Ctrl` held it is 0.1
BPM. To set an exact value, click the readout without dragging; this
opens the :guilabel:`Edit Base Tempo` dialog. A dot next to the value
marks that the tempo at the playhead differs from the base tempo, which
is the case after a tempo change in the tempo map.

.. figure:: /_static/img/interface-time-signature-readout.png
   :align: center

   The time signature readout and the Edit Time Signature dialog

The time signature works the same way: dragging or scrolling changes the
base time signature at the start of the timeline, with a numerator from
1 to 16 and a denominator of 2, 4, 8 or 16, and a click opens the
:guilabel:`Edit Time Signature` dialog. Tempo changes and time signature
changes elsewhere in the project are part of the tempo map, which
:doc:`/playback-and-recording/bpm-and-time-signatures` covers.

Loop, Recording and Metronome
-----------------------------

.. figure:: /_static/img/interface-record-menu.png
   :align: center

   The loop, record and metronome buttons, with the record options menu
   open

The loop button (4) turns looping on and off;
:doc:`/playback-and-recording/loop-points-and-markers` shows where the
loop is set. :guilabel:`Record` (5) arms the transport, and the button
blinks once a recording is running. Its arrow opens the record options:
:guilabel:`Create takes` is the default, :guilabel:`Create takes (mute
previous)` is the alternative, and :guilabel:`Punch in/out` switches
punch recording on. :doc:`/playback-and-recording/recording` goes into
the details. :guilabel:`Metronome` (6) turns the click on and off. Its
arrow menu is a placeholder; the metronome options are not implemented
yet.

Drag Comfort
------------

With the preference :guilabel:`Pin The Cursor While Dragging` turned on,
the mouse cursor is hidden during a drag on a readout and is put back to
where the drag started whenever it moves, so that a drag can go on past
the edge of the window. On windowing systems where an application cannot
move the mouse cursor, such as Wayland, the cursor is only hidden.
:ref:`preferences` describes the preferences.
