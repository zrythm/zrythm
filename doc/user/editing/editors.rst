.. SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _clip-editors:

Clip Editors
============

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Editor panel with a MIDI clip open: (1) the tab of the Editor in
   the bottom panel, (2) the header with the name of the clip, (3) the
   toolbar of the editor, (4) the ruler, (5) the piano roll

The clip editors are the four editors of the Editor panel, which sits in
the bottom panel of the project window (:ref:`panels`): the piano roll
for a MIDI clip, the audio editor for an audio clip, the automation
editor for an automation clip and the chord editor for a chord clip.
The panel shows the editor of the clip that is selected in the
timeline. A click on a clip opens it (:ref:`timeline`), a click on
empty space closes it, and a click on another clip opens that one. Only
one clip is open at a time; the open clip is not saved with the project
yet.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Editor panel with no clip selected: (1) the text No clip
   selected, (2) the instruction Select a clip from the timeline

Without a clip, the panel shows the text :guilabel:`No clip selected`
and the instruction :guilabel:`Select a clip from the timeline`.
:menuselection:`View --> Bottom Panel` shows or hides the panel.

.. _editor-header:

The Header and the Toolbar
--------------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The header and the toolbar of the editor: (1) the color strip, (2)
   the name of the clip, (3) the snap grid button, (4) the Highlight
   combo box of a MIDI clip, (5) the Functions menu

A strip in the color of the clip runs down the left edge of the editor,
next to the name of the clip, which is written vertically. The name
cannot be edited here. The toolbar on top holds the snap grid button of
the editors (:ref:`snap-grid`), the Highlight combo box, which appears
for a MIDI clip only (:ref:`chord-scale-highlighting`), and the
Functions menu (:ref:`functions-menu`). A button with the text
:guilabel:`right` at the right end of the toolbar has no function yet.
The tools are not in this toolbar; they are in the toolbar of the main
window (:ref:`edit-tools`).

.. _editor-ruler:

The Editor Ruler
----------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The ruler of the editor: (1) the Start tab, (2) the two loop brackets
   with the band between them, (3) the strip in the color of the clip,
   (4) the playhead and the loop points of the transport

The ruler of an editor shows where the open clip starts and which part
of it repeats. The playback of a clip begins at its clip start, runs to
its loop end, jumps back to its loop start and repeats from there until
the clip ends. The clip start is a red tab with the text Start, the loop
start and the loop end are green brackets, and a pale green band lies
between them. A strip in the color of the clip marks the extent of the
clip on the timeline.

The three markers are dragged in the top 18 pixels of the ruler: a loop
bracket within 7 pixels of it, and the clip start on its tab. The
position snaps to the grid (:ref:`snap-grid`), :kbd:`Shift` suspends
the snapping, and the clip start and the loop start stay before the
loop end. The release is one undo step named Change Clip Loop Points.
The cursor is a loop-resize cursor over the brackets and a hand over
the tab.

A press anywhere else in the ruler moves the playhead to the position
under the pointer, as in the timeline (:ref:`timeline`). The loop points
of the transport are on the same ruler and are dragged in the same way.
An editor has no loop of its own.

Zooming and Panning
-------------------

:kbd:`Ctrl` and the mouse wheel zoom the editor in or out around the
pointer, by a factor of 1.3 per step, and the zoom is blocked while a
drag is in progress. A drag with the middle mouse button pans, and the
scroll bars scroll as well. In the piano roll the view scrolls
vertically too, and the keys follow it; the audio editor and the
automation editor scroll horizontally only. During a drag of objects,
the view scrolls by itself when the pointer comes within 16 pixels of an
edge. Each editor saves its scroll position and its zoom level with the
edge. The scroll position and the zoom level of the editors are not
saved with the project yet.

.. _functions-menu:

The Functions Menu
------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Functions menu open in the piano roll: (1) the menu button, (2)
   the functions of the MIDI clip, with Legato and Portato disabled
   because one note is selected

The Functions menu applies a function to the selection of the open
editor. It is shown for MIDI, audio and automation clips; chord clips
have no functions. Each entry is enabled only when the selection has
enough objects for it, and the count is checked when the menu opens. A
function without parameters runs at once. A function with parameters
opens a dialog titled Apply and the name of the function, with one
control per parameter, filled in with the values of the last
application of the function or, the first time, with the defaults; Ok
applies the function and Cancel closes the dialog. The values used last
are kept in the application settings. Applying a function is one undo
step named Apply and the name of the function. There is no shortcut for
a function; the menu is the only way to start one.

The functions of each editor are described with the editor:
:ref:`midi-functions`, :ref:`audio-functions` and
:ref:`automation-functions`.
