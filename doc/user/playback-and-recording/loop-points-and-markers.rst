.. SPDX-FileCopyrightText: © 2019-2020, 2022, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _loop-points-and-markers:

Loop, Punch, Cue Point and Markers
==================================

The transport keeps three positions of its own: the loop range, the
punch range and the cue point. The loop moves the playhead during
playback, the punch range bounds a recording, and the cue point is where
the playhead returns when the playback stops. The markers of the
:ref:`Marker track <marker-track>` name positions of their own. All of
them are saved with the project.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The ruler of the timeline with the loop switched on, and the Marker
   track below the other pinned tracks: (1) the loop start marker, (2)
   the loop end marker, (3) the band of the loop, (4) the Start and End
   markers, (5) a custom marker

The Loop
--------

While the loop is on, the playhead jumps back to the loop start as
soon as it reaches the loop end, and the playback goes on from there.
The loop is on in a new project and runs from bar 1 to bar 5. The loop
button of the :ref:`transport controls <transport-controls>` switches
it off and on; with the loop off, the playhead runs past the loop end.

The loop range is set in the ruler of the timeline (:ref:`timeline`).
Two triangles at the top edge of the ruler mark the start and the end,
with a band between them. Either triangle is dragged in the top 8
pixels of the ruler, and a drag inside the band with :kbd:`Ctrl` held
moves both points and keeps the length of the loop. The dragged point
snaps to the grid unless :kbd:`Shift` is held. The start cannot go
before the start of the timeline or onto the end, and the end stays at
least one tick after the start. The markers can also be dragged while
the project plays. A change of the loop range is not undoable, and the
timeline selection plays no part in it.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The loop markers being dragged: (1) the resize cursor on the loop
   start marker, (2) the band that moves both points with Ctrl held,
   (3) the loop button of the transport bar, switched on

A tempo change moves the loop in time and keeps it in bars and beats,
because the loop positions are stored in ticks (:ref:`tempo-map`).

The Punch Range
---------------

The punch range bounds a recording. With :guilabel:`Punch in/out`
switched on in the menu of the record button, the recording starts
when the playhead reaches the punch in position and stops at the punch
out position, while the playback runs on (:ref:`recording`). The punch
range is a range of its own, separate from the loop. In a new project
it runs from bar 3 to bar 5, and the punch mode is off.

.. not-available::

   In Zrythm 1, the ruler showed the punch in and punch out positions
   as red markers. Zrythm 2 draws no markers for the punch range yet
   and has no control that sets the range. The manual of Zrythm 1
   describes it at
   https://manual.zrythm.org/en/stable/playback-and-recording/recording.html.

The Cue Point
-------------

The cue point is the position the playhead returns to when the
playback stops, while the preference :guilabel:`Return To Cue` is on
(:ref:`transport-controls`). It moves with the playhead whenever the
playhead is moved by a click or a drag in the ruler or by the seek
buttons. It therefore stays at the last position the playhead was taken
to by a click or by the seek buttons, and a pause returns the playhead
there. A drag on the position readout leaves the cue point where it is.

The ruler draws no marker for the cue point, and the double click that
set it in Zrythm 1 has no counterpart yet; the
:ref:`Cue Point <editing/timeline:Cue Point>` notice of the Editing
chapter describes the state.

Markers
-------

Markers name positions on the :ref:`Marker track <marker-track>`, which
sits with the pinned tracks at the top of the :ref:`tracklist`. A new
project has two: :guilabel:`Start` at the beginning of the timeline
and :guilabel:`End` at bar 129. The export renders the project from
the Start marker to the End marker, so the End marker sets where the
export stops. Both markers can be moved, and neither can be deleted,
copied, cut or duplicated. They do not bound the playback.

A custom marker is created like a clip (:ref:`creating-clips`): a
double click on the Marker track with the Select tool, or a press with
the Pencil tool, adds a marker named :guilabel:`Custom Marker` at the
position under the pointer, snapped to the grid, and the drag that
follows moves it. A custom marker
is moved, deleted, copied and duplicated like any other object
(:ref:`common-operations`); a double click on it does nothing. The
ruler does not show the markers (:ref:`Markers in the Ruler
<editing/timeline:Markers in the Ruler>`).

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Marker track with a custom marker: (1) the Start marker, (2) the
   End marker at bar 129, (3) a custom marker named Custom Marker,
   (4) the context menu of the custom marker with Delete

Jumping to a Marker
~~~~~~~~~~~~~~~~~~~

.. not-available::

   In Zrythm 1, moving backwards or forwards jumped to a marker.
   Zrythm 2 has no button, key or menu entry that jumps to a marker
   yet; the seek buttons move the playhead between snap points only.
   The manual of Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/playback-and-recording/loop-points-and-markers.html.

Renaming a Marker
~~~~~~~~~~~~~~~~~

.. not-available::

   Zrythm 2 has no control that renames a marker yet, so a custom
   marker keeps the name Custom Marker. The manual of Zrythm 1
   describes the Marker track at
   https://manual.zrythm.org/en/stable/tracks/track-types.html.
