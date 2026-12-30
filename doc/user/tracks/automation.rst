.. SPDX-FileCopyrightText: © 2019-2020, 2022, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _automation:

Automation
==========

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A track with two automation rows shown: (1) the Show automation
   button, (2) an automation row with its parameter and its value, (3)
   the mode buttons, (4) the buttons for adding and hiding a row, (5)
   the automation clips in the timeline

Automation Tracks
-----------------

An automation track is a row under a track that holds the automation of
one parameter of the track, for example the volume of its fader. Every
type of track except the :ref:`folder track <folder-track>` and the
:ref:`marker track <marker-track>` has automation tracks. A track gets
one for each automatable parameter of its fader and of its track
processor when it is created. The rows stay hidden until the automation
is shown.

The button :guilabel:`Show automation` in the second row of the track
shows or hides the rows. A row names its parameter, shows the current
value as a percentage, and carries the automation clips in the timeline
at the same height. Switching the automation on with no row visible
shows the first one.

Choosing the Parameter
----------------------

.. not-available::

   In Zrythm 1, a click on the name of an automation lane opened a
   chooser for the parameter to automate, and any automatable control of
   the track could be picked. In Zrythm 2, the button of an automation
   row has the tooltip Change automatable and no function yet. The
   parameter of a row therefore cannot be changed, and rows for the
   parameters of plugins are not created yet. The manual of Zrythm 1
   describes the chooser at
   https://manual.zrythm.org/en/stable/tracks/automation.html.

Playback Modes
--------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The mode buttons of an automation row: On, Touch and Off, and under
   them the same row with the middle button switched to Latch

Three buttons set how the automation behaves: :guilabel:`On`,
:guilabel:`Touch` or :guilabel:`Latch`, and :guilabel:`Off`. With
:guilabel:`On`, the parameter follows the automation during playback,
which is the default. The middle button records new automation while the
control is moved, and a click on it while it is active switches between
:guilabel:`Touch` and :guilabel:`Latch`, the two recording modes that
:ref:`playback-and-recording/recording:Recording Automation` describes.
With :guilabel:`Off`, the automation has no effect.

Adding and Hiding Rows
----------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The right end of two automation rows with the button for hiding a row
   and the button for adding one

The button :guilabel:`Add automation lane` shows the next automation
track under the row it belongs to, and the rows that were shown before
come first. The button :guilabel:`Hide automation lane` hides a row.
The automation of a hidden row stays and keeps working. The height of a
row changes through the handle at its bottom edge.

Editing Automation
------------------

Automation is drawn into automation clips. With the Select tool, a
double click on an empty spot of an automation row creates an empty clip
there, which can then be stretched. The Edit tool creates one with a
single click, and a drag with :kbd:`Ctrl` held paints one clip per snap
step. A clip shows the curve of its automation and is named after the
track and the parameter. The points of the curve are edited in the
:ref:`automation editor <automation-editor>`.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   An automation clip with its curve in the timeline, and the automation
   editor open below it with the points of the curve

Behavior
--------

Inside an automation clip, the parameter follows the curve at the
position of the playhead. Where the playhead is past a clip, the
parameter holds the last value of that clip, and before the first clip
the automation has no effect and the parameter has its set value. While
the value differs from the set one, the fader in the :ref:`Track
Inspector <track-inspector>` and in the mixer shows a thin marker at the
automated value.
