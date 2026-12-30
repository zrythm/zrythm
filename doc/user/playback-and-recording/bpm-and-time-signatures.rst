.. SPDX-FileCopyrightText: © 2019, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _tempo-map:

Tempo and Time Signatures
=========================

The tempo map holds the tempo and the time signature of the project
over its whole length. It starts with a base tempo and a base time
signature at the beginning of the timeline, 120 BPM and 4/4 in a new
project, and it holds any number of tempo changes and time signature
changes after that. Everything that counts in bars and beats follows
the tempo map: the ruler, the position readout, the loop
(:ref:`loop-points-and-markers`) and a clip in the Musical timebase
(:ref:`timebase`).

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The tempo map switched on: (1) the toggle BPM & Time Signature at
   the right of the tracklist header, (2) the Tempo lane with two tempo
   changes and the curve between them, (3) the Time Signature lane
   with one change

Base Tempo and Base Time Signature
----------------------------------

The base tempo and the base time signature hold from the beginning of
the timeline up to the first change of their kind, or over the whole
timeline when there is none. They are changed in the transport bar: the
tempo readout and the time signature readout are dragged, scrolled or
clicked for a dialog, as the :ref:`interface chapter <transport-bar>`
describes. Each change is one entry in the undo history, named Change
Base Tempo or Change Base Time Signature.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The tempo readout and the time signature readout of the transport
   bar: (1) the tempo at the playhead, (2) the dot that shows a tempo
   at the playhead different from the base tempo, (3) the time
   signature at the playhead

Both readouts follow the playhead and show the tempo and the time
signature in effect at its position. A dot next to the tempo appears
while the tempo at the playhead differs from the base tempo. Before the
first tempo change it stays hidden.

Tempo Changes and Time Signature Changes
----------------------------------------

A tempo change and a time signature change are objects, like clips and
markers. They are shown with the toggle :guilabel:`BPM & Time
Signature` at the right of the :ref:`tracklist header <tracklist>`,
which is off by default. The toggle adds two lanes under the ruler of
the timeline: the lane :guilabel:`Tempo` holds the tempo changes over
the drawn tempo curve, and the lane :guilabel:`Time Signature` holds
the time signature changes.

A change is created like a clip (:ref:`creating-clips`): a double
click on an empty spot of the lane with the Select tool, or a press
with the Pencil tool, creates the object at the clicked position,
snapped to the grid, and the drag that follows moves it. A new tempo
change is 140 BPM with a linear curve. A new time signature change is
4/4 and goes to the start of the clicked bar. The creation is one
entry in the undo history, named Create Tempo Object or Create Time
Signature Object.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A new tempo change in the Tempo lane: (1) the object with its label
   140 (linear), (2) the curve it draws to the next tempo change, (3)
   the time signature change labeled 4/4 in the lane below

A right click on a tempo change opens its context menu with the
sub-menus :guilabel:`Set Tempo` and :guilabel:`Curve`.
:guilabel:`Set Tempo` offers 90 to 160 BPM in steps of 10, and
:guilabel:`Curve` offers :guilabel:`Constant` and :guilabel:`Linear`.
A double click opens the dialog :guilabel:`Edit Tempo`, which takes a
tempo from 1.0 to 999.0 and the curve. A right click on a time
signature change offers :guilabel:`Set Beats Per Bar`, from 1 to 16,
and :guilabel:`Set Beat Unit`, 2, 4, 8 or 16; a double click opens the
dialog :guilabel:`Edit Time Signature` with the same ranges. Each
change is one entry in the undo history, named Change Tempo, Change
Tempo Curve or Change Time Signature.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The context menu of a tempo change and the dialog Edit Tempo: (1)
   the sub-menu Set Tempo, (2) the sub-menu Curve, (3) the dialog with
   the spin box BPM and the combo box Curve

Both kinds of change are moved by a drag along their lane, and they
stay in their lane. A time signature change must start on the first
beat of a bar; a drag to another position is refused. Both are copied,
cut, pasted, duplicated and deleted like other objects
(:ref:`common-operations`); a paste in the tempo map puts the earliest
copied object at the playhead, and a paste that would put a time
signature change anywhere but the first beat of a bar is refused too.

Tempo Curves
------------

A tempo change carries the curve from its tempo to the tempo of the
next change. :guilabel:`Constant` jumps to the new tempo at the
change and keeps it. :guilabel:`Linear` ramps from the tempo of the
change to the tempo of the next one over the ticks between them, so
the tempo in between is interpolated. The curve is set through the
context menu or the dialog of the tempo change; no gesture in the
lane draws a curve.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Two tempo changes with a linear curve between them: (1) the first
   change, (2) the ramp to the second change, (3) the second change
