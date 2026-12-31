.. SPDX-FileCopyrightText: © 2020, 2022, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _chord-editor:

Chord Editor
============

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The chord editor: (1) the rows with the chords of the clip, (2) the
   count of a row, (3) the plus row, (4) the chord objects in the
   arranger, each from its position to the next

The chord editor opens for a chord clip (:ref:`clip-editors`). At its
left is a column of rows, one for each chord that the clip uses, in
alphabetical order. A row shows the name of its chord in bold and, when
the clip holds the chord more than once, the count next to it. To the
right of the rows lies the arranger, in which a chord object spans the
time from its position to the next chord object, or to the end of the
clip, and shows the name of its chord. A chord object has no length of
its own. Chord clips have no functions, so the Functions menu is
missing here, and the editor keeps its own scroll position and zoom
level. The Zoom In button at the right end of the ruler has no function
yet.

Chords
------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The rows of the chord editor: (1) a row label pressed, playing its
   chord, (2) the Chord Selector opened by a double click on a row label

Pressing a row label plays the chord of the row until the button is
released. A double click on a row label opens the Chord Selector
(:ref:`chord-selector`) with the chord of the row; accepting the dialog
changes every chord object of the row in one undo step.

.. _creating-chords:

Creating Chords
---------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A chord being created: (1) the press with the Pencil tool on a row,
   (2) the new chord object, (3) the plus row below the rows

A press with the Pencil tool, or a double click with the Select tool, on
a row adds a chord object with the chord of the row at the snapped
position (:ref:`snap-grid`), and selects it alone. A press below the
rows, or a click on the plus row, opens the Chord Selector; accepting it
adds the chosen chord at the position of the press, or at the start of
the clip for the plus row. Adding a chord does not add a scale object;
a scale is added on the Chord track in the timeline
(:ref:`timeline-markers`). A chord can also be dragged from the
:ref:`Chord Pad <chords-and-scales/chord-pad:Chord Pad>` onto the
arranger; it is created at the position of the drop.

.. _changing-chords:

Changing Chords
---------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A chord object dragged to another row: (1) the object on its row,
   (2) the row it is dragged to, (3) the object with the chord of that
   row

Chord objects are selected, moved, copied, cut and deleted like notes
(:ref:`piano-roll-notes`). A drag to the left or to the right moves
them in time. A drag onto another row changes them to the chord of that
row; a drop below the rows changes nothing. A double click on a chord
object opens the Chord Selector with its chord, and accepting the dialog
changes that object only. An edit of one chord object joins the edit
before it in the undo history, and an edit of several objects is one
undo step.

.. _chord-selector:

The Chord Selector
------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Chord Selector: (1) the tabs Custom and Diatonic, (2) the root
   notes, (3) the chord types, (4) the accents, (5) the bass notes and
   the inversions, (6) the OK and Cancel buttons

The Chord Selector builds a chord from its parts. On the Custom tab, a
root note, a chord type (Maj, min, dim, sus4, sus2 or aug), an accent
such as 7, j7 or 9, a bass note and an inversion are chosen; the
preview at the top shows the name of the chord. A new chord starts as C
Major. The check box :guilabel:`Constrain to A Aeolian`, named after
the scale at the playhead and shown only when a scale is active there,
disables the root notes, the chord types, the accents and the bass
notes outside that scale. The Diatonic tab lists the diatonic chords of
the scale at the playhead, each with its degree as a roman numeral, in
lower case for a minor chord and with a degree sign for a diminished
chord; without a scale at the playhead the tab says :guilabel:`No scale
at playhead`. Every choice of a note, a chord type, an accent, a bass
note, an inversion or a diatonic chord plays the chord for 400
milliseconds, and OK accepts it.
