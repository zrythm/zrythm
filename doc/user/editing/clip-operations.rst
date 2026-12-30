.. SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _clip-operations:

Clip Operations
===============

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A MIDI clip being dragged along its track: (1) the clip at the
   position of the pointer, (2) the grid line of the snap point that it
   lands on

Clips are moved, copied, resized, cut and deleted with the Select tool
(:ref:`edit-tools`) and with the keyboard. The same gestures work on
markers and scale objects, with the exceptions noted on this page. A
drag shows its result in the timeline while it lasts and applies the
change once, on release, so that one undo step takes back the whole
drag.

Moving and Copying
------------------

A press on the body of a clip and a drag moves every selected object.
The horizontal distance snaps to the grid (:ref:`snap-grid`), and no
object moves to a position before the start of the timeline. The undo
step is named Move Objects, and a drag that does not change the position
pushes no undo step.

:kbd:`Ctrl` and a drag copies. On release, the selected objects are
cloned at their positions before the drag, as one undo step named Copy
Objects, and the originals then take the position of the drag. The
copies stay where the selection was.

Moving to Another Track
~~~~~~~~~~~~~~~~~~~~~~~

.. not-available::

   In Zrythm 1, a clip was dragged to another track, or to another lane,
   when the track type allowed it. Zrythm 2 keeps every clip on its
   track and its lane during a drag; the move to another track is not
   ported yet. The manual of Zrythm 1 describes the move at
   https://manual.zrythm.org/en/stable/editing/edit-tools.html.

Linking Clips
~~~~~~~~~~~~~

.. not-available::

   In Zrythm 1, :kbd:`Alt` and a drag created a linked copy of a clip,
   and the clips of a link group shared their content; a link icon marked
   them. Zrythm 2 has no link groups yet. :kbd:`Alt` held at the press
   cuts the clip instead (:ref:`edit-tools`), and :kbd:`Alt` pressed
   during a drag performs a plain move. The manual of Zrythm 1 describes
   the linking at
   https://manual.zrythm.org/en/stable/editing/edit-tools.html.

.. _clip-resizing:

Resizing and Looping
--------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Two clips being resized: (1) the handle at the right edge of a clip,
   in its upper part, (2) the lower third of a looped clip, with the
   dashed lines of its loop points and the loop sign in its corner

Every object with a length has a handle of 5 pixels at each edge, shown
while the object is hovered or pressed. A drag on a handle changes the
start or the end of the object, the edge snaps to the grid, and the undo
step is named Resize Objects. Resizes of the same objects at the same
edge that follow within a second are one undo step. An object cannot be
made shorter than 1 tick or moved before the start of the timeline; the
resize is refused as a whole when the drag would do so.

Where the drag starts on a clip decides what it changes. In the upper
two thirds of a clip that is not looped, the drag changes the start and
the end of the clip, and its loop points move with it. In the lower
third of a clip, or anywhere on a clip that is already looped, the drag
keeps the loop points and moves the edge of the clip: a clip that ends
past its loop end repeats its content from there (:ref:`clips`), and a
clip dragged at its left edge keeps its content in place while its start
moves. The cursor shows the difference, a resize cursor over the upper
part and a loop-resize cursor over the lower third. The loop points of
a clip are set on the ruler of the clip editors (:ref:`editor-ruler`).

Stretching
~~~~~~~~~~

.. not-available::

   In Zrythm 1, :kbd:`Ctrl` and a drag at a top edge of an audio clip
   stretched the clip to a new length. Zrythm 2 has no stretching by
   dragging yet. An audio clip follows the tempo of the project through
   its timebase (:ref:`clip-context-menu`). The manual of Zrythm 1
   describes the stretching at
   https://manual.zrythm.org/en/stable/editing/edit-tools.html.

.. _cutting-clips:

Cutting
-------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A clip cut with the scissors: (1) the cut line over the clip, in the
   error color, (2) the two clips after the cut

The Scissors tool (:ref:`edit-tools`) cuts at the position of a click. A
click on a clip selects it and splits every selected clip that spans the
position. A click on empty space splits every MIDI, audio, chord and
automation clip that spans the position, and leaves the notes and chords
inside them whole. The cut position snaps to the grid. Each cut is one
undo step named Split N Object(s): the clip ends at the cut, and a copy
of it starts there. A clip whose part at the cut would be shorter than 1
tick is skipped.

An audio clip keeps its fade-in on the left part and its fade-out on the
right part, each shortened to the length of its part, and the two cut
edges get a fade of zero length. While the Scissors tool is active, or
while :kbd:`Alt` is held, the timeline shows the cut position as a
vertical line in the error color of the theme, over the clip under the
pointer or over the full height.

Deleting
--------

:kbd:`Delete` deletes the selected objects of the view that has the
keyboard focus, as one undo step named Delete N Object(s), and so does
:guilabel:`Delete` in the context menu (:ref:`clip-context-menu`). The
Eraser tool and a drag with the right mouse button delete as well
(:ref:`edit-tools`). The Start and End markers cannot be deleted, and a
deletion that includes them is refused as a whole.
