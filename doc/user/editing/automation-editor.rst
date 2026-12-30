.. SPDX-FileCopyrightText: © 2020, 2022, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _automation-editor:

Automation Editor
=================

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The automation editor: (1) the name of the clip at the left, (2) the
   curve through the automation points, (3) a selected point, (4) the
   ruler with the clip start and the loop brackets

The automation editor opens for an automation clip
(:ref:`clip-editors`) and shows the automation points of the clip as
circles, joined by a curve in the color of the track. The height of the
editor is the range of the parameter, from its minimum at the bottom to
its maximum at the top, and the width is time. The editor has no scale
with values. Which parameter the clip automates is set by its
automation row in the timeline (:ref:`automation`). During playback,
the parameter follows the curve from point to point.

The editor has two buttons without a function yet: a Drum Notation
button in its toolbar and a Zoom In button at the left of the ruler.

.. _automation-points:

Points
------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A point being created with the Pencil tool: (1) the new point at the
   height of the pointer, (2) the curve to the next point

A point is created like a note (:ref:`piano-roll-notes`): a double
click with the Select tool or a single press with the Pencil tool on
empty space, at the snapped position (:ref:`snap-grid`) and at the
height of the pointer, which is its value. :kbd:`Ctrl` and a drag with
the Pencil tool paints one point into every snap slot while snapping is
on (:ref:`edit-tools`). The new point is selected alone, and the drag
that follows moves it. Adding the point is one undo step with the Pencil
tool; with the Select tool, snapping the new point onto the grid adds a
step named Move Objects, as for a note (:ref:`piano-roll-notes`).

Selecting, copying, duplicating and deleting follow the common
operations (:ref:`common-operations`). A drag moves a point in time and
changes its value with the height of the pointer; the change of the
value is one undo step named Move Objects, and it is refused when a
point would leave the range of the parameter. :kbd:`Delete`, the Eraser
tool and Delete in the context menu remove the selected points.

.. _automation-curves:

Curves
------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A curve being bent: (1) the segment under the pointer, highlighted,
   (2) the vertical resize cursor, (3) the same segment bent the other
   way

The segment between two points decides how the value moves from one to
the next. A drag on a segment bends it: bending it up makes the change
fast at first and slow at the end, bending it down the other way round,
and a straight segment changes the value evenly. The release is one
undo step named Change Automation Curve. The flat parts before the first
point and after the last point cannot be bent. The Ramp tool draws no
ramp in the automation editor; with it, a drag moves the points and
selects them with a rectangle, like the Select tool.

Choosing the Curve Algorithm
~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. not-available::

   In Zrythm 1, a right click on a curve chose its algorithm, among
   Exponent, Superellipse, Vital and Pulse. Zrythm 2 bends every curve
   with the algorithm it already has, and the context menu has no entry
   for a curve. The manual of Zrythm 1 describes the algorithms at
   https://manual.zrythm.org/en/stable/editing/automation-editor.html.

.. _automation-functions:

Automation Functions
--------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Functions menu of an automation clip, with one point selected:
   (1) Flip Horizontal, (2) Flip Vertical, (3) Flatten

The Functions menu (:ref:`functions-menu`) holds three functions for the
selected points. Each runs at once and is one undo step named Apply and
the name of the function. All selected points must belong to the open
clip.

Flip Horizontal
   Mirrors the positions of the points between the first and the last
   selected point, and bends each curve the other way round.
Flip Vertical
   Sets every point to the opposite value, and bends each curve the
   other way round.
Flatten
   Gives every curve the shape of a step, so that each value holds
   until the next point.
