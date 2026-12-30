.. SPDX-FileCopyrightText: © 2020, 2022-2024, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _timeline:

Timeline
========

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The timeline of the Arrangement panel: (1) the ruler, (2) the part
   with the pinned tracks, Chords and Markers, (3) the part with the
   other tracks, one of them with its lanes shown, (4) the minimap,
   (5) the playhead

The timeline is the part of the Arrangement panel to the right of the
:ref:`tracklist`. From top to bottom it holds the ruler, the part with
the pinned tracks, the part with the other tracks and the minimap. When
the tempo map is switched on (:ref:`tracklist`), its lane sits under the
ruler. The pinned part has the height of the pinned tracks and stays in
place while the other part scrolls together with the tracklist. A
selection can span both parts. The timeline is 256 bars long, and
nothing can be placed beyond that.

A row of the timeline holds the main area of the track, then its visible
lanes (:ref:`track-lanes`), then its visible automation rows
(:ref:`automation`). On the Chord track, the chord clips fill the area
above a strip that holds the scale objects, and on the Marker track the
markers sit in a strip at the bottom. The playhead is a vertical line
over the full height in the accent color of the theme, and it takes the
record color while the transport records.

Ruler
-----

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The ruler: (1) the lines and labels of bars, beats and sixteenths,
   (2) the triangle of the playhead, (3) the two loop points with the
   band between them

The ruler shows bars, beats and sixteenths as lines with labels, each
level fainter than the one above. More of it appears as the view is
zoomed in: the sixteenth lines when a sixteenth is 32 pixels wide, and
their labels when it is 64 pixels wide. A press on the ruler moves the
playhead to the position under the pointer, on the press and on every
move while the button is held, and the position snaps to the grid
(:ref:`snap-grid`). While the transport records, the playhead cannot be
moved.

The loop points are shown only while looping is switched on with the
:ref:`loop button of the transport bar <transport-bar>`: two triangles
at the top edge of the ruler and a band between them. Either point is
dragged in the top 8 pixels of the ruler, with the horizontal resize
cursor. A drag with :kbd:`Ctrl` held inside the band moves both points
and keeps the length of the loop. :kbd:`Shift` suspends the snapping of
the playhead and of the loop points while it is held.
:ref:`loop-points-and-markers` describes the loop.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Both loop points moved at once: :kbd:`Ctrl` and a drag inside the
   band, with the move cursor

Range Selection
~~~~~~~~~~~~~~~

.. not-available::

   In Zrythm 1, a drag in the top half of the ruler selected a range of
   the timeline, and an existing range was moved by dragging it. Zrythm
   2 has no range selection in the ruler yet. The manual of Zrythm 1
   describes it at
   https://manual.zrythm.org/en/stable/editing/timeline.html.

Cue Point
~~~~~~~~~

.. not-available::

   In Zrythm 1, a double click in the ruler set the cue point, the
   position that playback returns to when it stops. Zrythm 2 has no
   double click for the cue point yet and shows no marker for it; the
   cue point takes the position of the playhead whenever the playhead
   is moved in the ruler. The manual of Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/editing/timeline.html.

Markers in the Ruler
~~~~~~~~~~~~~~~~~~~~

.. not-available::

   The ruler of Zrythm 1 showed the markers of the Marker track. The
   ruler of Zrythm 2 does not show them yet. The manual of Zrythm 1
   describes the ruler at
   https://manual.zrythm.org/en/stable/editing/timeline.html.

Minimap
-------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The minimap: (1) the clips over the whole length of the timeline,
   (2) the rectangle of the visible range

The minimap is a strip of 32 pixels under the timeline. It draws every
MIDI clip and every audio clip of the visible tracks over the whole
length of the timeline, each in the color of its track, and a rectangle
for the range that is visible. Chord clips, automation clips, markers
and scale objects are left out, and the picture follows changes with a
delay of up to half a second.

Dragging inside the rectangle scrolls the timeline so that the rectangle
follows the pointer. A click outside it centers the view on the click.
Dragging an edge of the rectangle zooms, and the opposite edge stays
where it is; the rectangle cannot become narrower than 10 pixels.
:kbd:`Ctrl` and the mouse wheel over the minimap zoom as well.

Zooming and Panning
-------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Zooming with the mouse wheel: the position under the pointer stays in
   place while the rest of the timeline widens

:kbd:`Ctrl` and the mouse wheel zoom the timeline in or out around the
pointer, over the timeline or the ruler, so the position under the
pointer stays where it is; over the minimap, the wheel changes the zoom
level only. One step of the wheel zooms by a factor of 1.3. The zoom
level is not saved with the project yet. The mouse wheel, or a
two-finger scroll, scrolls the timeline, and a drag with the middle
mouse button pans it. During a drag of objects, the view scrolls by
itself when the pointer comes within 16 pixels of an edge.

Zoom Buttons
~~~~~~~~~~~~

.. not-available::

   The toolbar of Zrythm 1 had buttons to zoom in, to zoom out, to
   return to the original size and to fit all objects into the view.
   Zrythm 2 has none of them yet. The manual of Zrythm 1 describes them
   at
   https://manual.zrythm.org/en/stable/editing/editor-toolbars.html.

Vertical Zoom
~~~~~~~~~~~~~

.. not-available::

   In Zrythm 1, :kbd:`Ctrl+Shift` and the mouse wheel zoomed the
   timeline vertically. Zrythm 2 zooms horizontally only. The manual of
   Zrythm 1 describes the zoom at
   https://manual.zrythm.org/en/stable/editing/common-operations.html.

Panning with Alt
~~~~~~~~~~~~~~~~

.. not-available::

   In Zrythm 1, :kbd:`Alt` and a drag panned the view, in the arranger
   and in the ruler. In Zrythm 2, :kbd:`Alt` switches to the scissors
   (:ref:`edit-tools`), and the view is panned with the middle mouse
   button only.

Playhead Tracking
~~~~~~~~~~~~~~~~~

.. not-available::

   Zrythm 1 keeps the playhead in view during playback, either by
   scrolling when the playhead reaches an edge of the view or by
   centering the view on the playhead. Zrythm 2 does not follow the
   playhead yet. The manual of Zrythm 1 describes the two options at
   https://manual.zrythm.org/en/stable/editing/editor-toolbars.html.

.. _timeline-markers:

Markers and Scale Objects
-------------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Markers track and the Chord track in the timeline: (1) the Start
   and End markers, (2) a custom marker, (3) a chord clip, (4) the strip
   with a scale object

Markers and scale objects have no length. They are created like clips
(:ref:`creating-clips`): a double click with the Select tool, or a press
with the Pencil tool, on the Marker track adds a marker named Custom
Marker, and on the strip at the bottom of the Chord track it adds a
scale object, which is A Aeolian until it is changed. The drag that
follows moves the new object to the position under the pointer. The
project starts with two markers, Start at the beginning and End at bar
129. Both can be moved, and neither can be deleted or copied.

A double click on a scale object opens the scale selector, where the
root note and the scale are set in one undo step. :ref:`loop-points-and-markers`
describes the markers, and :ref:`chords-scales` the scales.

Opening a Clip in an Editor
---------------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A clip selected in the timeline and open in the Editor panel below

A click on a clip selects it, and the selected clip opens in the Editor
panel (:ref:`clip-editors`) at once. A double click on the clip adds
nothing to that. A click on empty space in the timeline clears the
selection, and the Editor panel shows that no clip is selected; a click
on another clip opens that one.
