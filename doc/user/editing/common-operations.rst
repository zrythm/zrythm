.. SPDX-FileCopyrightText: © 2019-2020, 2022, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
   This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _common-operations:

Common Operations
=================

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Edit menu open: (1) Undo and Redo with the name of the next
   change, (2) the clipboard actions below them

Editing takes place in the timeline and in the clip editors
(:ref:`clip-editors`), and the operations on this page are the same in
both. Each view has a selection of its own, and the keyboard actions act
on the view that has the keyboard focus.

Undo and Redo
-------------

Zrythm records every change to the objects of a project, and each undo
step is named after its operation, such as Move Objects or Split 2
Object(s). A drag is one step: a clip created together with the drag
that sizes it, a painted row of notes and an erase drag are each one
step, although the view changes many times in between. The undo and redo
buttons of the :ref:`toolbar <main-toolbar>` and the entries of the
:ref:`Edit menu <menus>` take back or apply one step, and the list next
to the buttons jumps to any earlier step. A new action after an undo
discards the redo history. The history keeps 128 steps by default, and
the preferences set the number.

.. _selecting-objects:

Selecting
---------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A rubber-band selection in the timeline: (1) the rectangle from the
   press to the pointer, (2) the clips it touches, drawn selected

A click on an object that is not selected selects it alone. A click on
an object that is already selected keeps the selection, so that a group
can be dragged by any of its objects. :kbd:`Shift` and a click add the
object to the selection. :kbd:`Ctrl` and a click add an unselected
object, and a :kbd:`Ctrl` click on a selected object removes it when the
button is released; until then it stays selected, so that a
:kbd:`Ctrl` drag always has an object to copy. A click on empty space
clears the selection.

A drag from empty space draws a rectangle from the press to the pointer,
and every object it touches is selected. With :kbd:`Ctrl` held, the
rectangle adds to the selection instead of replacing it. In the
timeline, a selection can span the pinned part and the other part
(:ref:`timeline`), and in the piano roll the note grid and the velocity
lane share one selection (:ref:`piano-roll`). The audio editor has no
objects to select; a range of the audio is selected there instead
(:ref:`audio-range`).

Select All
~~~~~~~~~~

.. not-available::

   In Zrythm 1, Select All (:kbd:`Ctrl+A`) selected every object of the
   current editor. Zrythm 2 has no select-all command yet. The manual of
   Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/editing/common-operations.html.

Clear Selection
~~~~~~~~~~~~~~~

.. not-available::

   In Zrythm 1, Clear Selection removed the selection of the current
   editor. In Zrythm 2 a click on empty space clears the selection, and
   there is no command for it. The manual of Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/editing/common-operations.html.

Loop Selection
~~~~~~~~~~~~~~

.. not-available::

   In Zrythm 1, Loop Selection (:kbd:`Ctrl+L`) put the loop points of
   the transport around the selection. Zrythm 2 has no loop selection
   command yet; the loop points are dragged in the ruler
   (:ref:`timeline`). The manual of Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/editing/common-operations.html.

.. _clipboard-operations:

Copying, Cutting, Pasting and Duplicating
-----------------------------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A clip duplicated: (1) the selected clip, (2) its copy right after
   it, (3) the Edit menu with Duplicate highlighted

Copy, Cut and Paste are on the standard keys of the platform,
:kbd:`Ctrl+C`, :kbd:`Ctrl+X` and :kbd:`Ctrl+V`, and Duplicate is on
:kbd:`Ctrl+D` on every platform (:ref:`menus`). They act on the view
that has the keyboard focus, and the context menu of every object holds
the same entries.
Copy and Cut need the selection to be in one place: all on the timeline,
or all inside the open clip. The Start and End markers cannot be copied.

Copy puts the selected objects on the clipboard and pushes no undo step.
Cut does the same and removes them, as one undo step named Cut N
Object(s). Paste places the copies so that the earliest of them lands at
the playhead. In the timeline, the copies go to the selected track that
comes first in the tracklist, except markers, which go to the Marker
track, and chord clips and scale objects, which go to the Chord track.
In a clip editor, the copies go into the open clip, with their
positions counted from the start of the clip. Objects that do not fit
the destination are skipped, with a warning when audio content was
skipped. The pasted objects become the selection, and one paste is one
undo step named Paste N Object(s).

Duplicate copies the selected objects without the clipboard and shifts
the copies by the span of the selection, from its earliest start to its
latest end, or by one bar when the selection has no span. The copies
become the selection, so that a second Duplicate continues the row. One
Duplicate is one undo step named Duplicate N Object(s).

Deleting
--------

:kbd:`Delete` removes the selected objects of the focused view, as one
undo step named Delete N Object(s), and so does :guilabel:`Delete` in the
context menu. The Eraser tool and a drag with the right mouse button
delete as well (:ref:`edit-tools`). The Start and End markers cannot be
deleted, and a deletion that includes them is refused as a whole.

.. _muting-objects:

Muting
------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Two clips on a track: (1) the muted clip, drawn without color and
   half transparent, (2) the context menu with Toggle Mute highlighted

:kbd:`Shift+M` mutes or unmutes the selected objects while the view has
the keyboard focus. :guilabel:`Toggle Mute` in the context menu does the
same for every selected object that can be muted, to the opposite of the
state of the first of them. Mute applies to clips, MIDI notes, chord
objects and scale objects. A muted object is drawn without color, and a
muted clip also half transparent. One toggle is one undo step named Mute
N Object(s), or Unmute N Object(s) when the first selected object was
already muted.

Quantize
--------

.. not-available::

   The toolbar of each editor in Zrythm 1 had a Quantize button that
   opened the quantize settings: the note length and type to quantize
   to, whether starts and ends were moved, the amount, swing and
   randomization. Zrythm 2 has no quantize yet. The manual of Zrythm 1
   describes it at
   https://manual.zrythm.org/en/stable/editing/editor-toolbars.html.

Quick Quantize
--------------

.. not-available::

   Zrythm 1 had a Quick-Quantize action that quantized the selection
   with the settings used last. Zrythm 2 has no quick quantize yet. The
   manual of Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/editing/editor-toolbars.html.

Event Viewer
------------

.. not-available::

   Zrythm 1 listed the objects of the timeline or of an editor in an
   event viewer, a table with sortable columns in which some values could
   be typed. Its selection was the selection of the view. Zrythm 2 has no
   event viewer yet. The manual of Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/editing/editor-toolbars.html.

Insert Silence
--------------

.. not-available::

   Zrythm 1 inserted empty space at a range selected in the ruler and
   pushed everything after the range to the right. Zrythm 2 has neither
   a range selection in the ruler (:ref:`timeline`) nor an insert-silence
   command yet. The manual of Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/editing/editor-toolbars.html.

Remove Range
------------

.. not-available::

   Zrythm 1 removed every object inside a range selected in the ruler
   and moved what came after the range to the left. Zrythm 2 has no
   remove-range command yet. The manual of Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/editing/editor-toolbars.html.

Merging Clips
-------------

.. not-available::

   In Zrythm 1, :kbd:`Ctrl+J` merged the selected clips into one. Zrythm
   2 has no merging of clips yet. The manual of Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/editing/editor-toolbars.html.

.. _editing-modifiers:

The Modifier Keys
-----------------

.. list-table::
   :header-rows: 1
   :widths: 1 3

   * - Key
     - Effect during editing
   * - :kbd:`Shift`
     - suspends the snapping to the grid while it is held; with a click,
       adds the object to the selection
   * - :kbd:`Ctrl`
     - with a click, adds or removes an object; with a drag, copies;
       with the Pencil tool, paints; with the mouse wheel, zooms
   * - :kbd:`Alt`
     - switches to the scissors while it is held, so that a click cuts
   * - :kbd:`Shift+M`
     - mutes or unmutes the selected objects
   * - :kbd:`Ctrl+D`
     - duplicates the selected objects
   * - Middle mouse button
     - dragged, pans the view

Canceling a Drag
~~~~~~~~~~~~~~~~

.. not-available::

   In Zrythm 1, :kbd:`Esc` canceled an action in progress, such as a
   drag. In Zrythm 2 a drag applies its change on release, and only a
   press that the system cancels, for example by a pop-up, reverts the
   gesture. The manual of Zrythm 1 describes the key at
   https://manual.zrythm.org/en/stable/editing/common-operations.html.
