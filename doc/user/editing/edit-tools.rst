.. SPDX-FileCopyrightText: © 2020, 2022, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _edit-tools:

Edit Tools
==========

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The toolbox in the toolbar: (1) Select, (2) Pencil, (3) Scissors,
   (4) Eraser, (5) Ramp, (6) Audition, with the tooltip of the Scissors
   tool shown

The tool decides what a press does in the timeline and in the clip
editors. The six tools sit in the :ref:`toolbar <main-toolbar>`, and the
keys :kbd:`1` to :kbd:`6` select them in the order of the toolbox. The
same tool is active in the timeline and in the editors; the selected
tool is not saved with the project yet. The default tool is Select.

Select Tool
-----------

The Select tool creates, selects, moves, copies, resizes and cuts. A
double click on empty space creates an object at the position under the
pointer, and the drag that follows sizes it or moves it
(:ref:`creating-clips`). A click, a :kbd:`Ctrl` click and a rubber band
select (:ref:`selecting-objects`), a drag moves or copies
(:ref:`clip-operations`), and :kbd:`Alt` and a click cuts. A drag with
the right mouse button deletes.

Pencil Tool
-----------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Pencil tool painting notes in the piano roll: (1) the brush
   cursor, (2) the notes painted so far, one per snap slot, (3) the
   pointer at the end of the drag

With the Pencil tool, a single press on empty space creates an object,
where the Select tool needs a double click. The cursor is a pencil.
:kbd:`Ctrl` and a drag paint instead: one object is created in every
snap slot the pointer crosses (:ref:`snap-grid`), each as long as the
default object length, and slots that a fast drag skips are filled. The
cursor is a brush over empty space where painting is possible. Painting
needs snapping to be switched on, and the whole drag is one undo step
named Paint Objects. The brush has no size of its own; the snap grid
sets the spacing and the length (:ref:`default-object-length`).

Scissors Tool
-------------

The Scissors tool cuts at the position of a click. On an object, it
selects the object and splits every selected object that spans the
position; on empty space, it splits every object that spans the position
(:ref:`cutting-clips`). The cut position snaps to the grid, and the
cursor is the cut cursor. :kbd:`Alt` held with any other tool has the
same effect, so that a cut needs no change of tool. While the scissors
are active, or :kbd:`Alt` is held, a line in the error color of the
theme shows where the cut would fall.

.. _eraser-tool:

Eraser Tool
-----------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Eraser tool in the piano roll: (1) a note deleted under the
   pointer, (2) the rectangle drawn from empty space, in the error color

The Eraser tool deletes. A press on an object deletes it at once, and
the drag that follows deletes every object the pointer touches within 6
pixels. A drag from empty space draws a rectangle in the error color and
deletes every object the rectangle touches on release. The whole drag is
one undo step named Erase Objects, and the cursor is the eraser cursor.
A drag with the right mouse button erases in the same way with every
tool; a right click without a drag opens the context menu instead.

.. _ramp-tool:

Ramp Tool
---------

The Ramp tool works in the velocity lane of the piano roll only. A drag
there draws a line, and the velocities of the notes follow it
(:ref:`velocity-editor`). In the timeline and in the other editors, a
press with the Ramp tool selects and moves like the Select tool. The
cursor is the ramp cursor.

Audition Tool
-------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Audition tool in the timeline: (1) the audition cursor, (2) the
   playhead at the position of the press, (3) the position the playhead
   returns to on release

The Audition tool listens. A press plays from the position under the
pointer, snapped to the grid, and the release stops the playback, puts
the playhead back where it was and resumes the playback only if it was
running before. A double click with this tool auditions only; it creates
nothing. The cursor is the audition cursor.
