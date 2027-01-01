.. SPDX-FileCopyrightText: © 2020-2022, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _main-toolbar:

Toolbar
=======

The toolbar sits below the menu bar and holds the controls that are
needed while working on a project: at its left end the undo buttons, the
editing tools and the snap grid setting, in its middle the :ref:`transport
controls <transport-bar>`, and at its right end a few displays, the panel
toggles and the notification bell.

.. figure:: /_static/img/interface-toolbar.png
   :align: center

   The toolbar: (1) Undo and Redo, (2) tools, (3) snap grid button, (4)
   transport controls, (5) master output spectrum, (6) master output
   visualizer, (7) DSP load, (8) panel toggles, (9) notification bell

Undo and Redo
-------------

.. figure:: /_static/img/interface-undo-menu.png
   :align: center

   The Undo button with its menu open, listing the last changes

Zrythm records every change made to a project, so nothing is final. A
click on :guilabel:`Undo` or :guilabel:`Redo` takes back or applies one
change, and the tooltip of the button tells which change comes next. The
arrow next to each button opens the list of recorded changes: picking
one of them jumps straight to that point, which is quicker than clicking
Undo ten times.

Tools
-----

.. figure:: /_static/img/interface-tools.png
   :align: center

   The six tools, with the Pencil tool selected

The six tools decide what a click in the timeline or in an editor does:
Select moves and resizes things, Pencil draws them, Scissors cuts them,
Eraser deletes them, Ramp draws velocity ramps, and Audition plays from
the point of the click. The keys :kbd:`1` to :kbd:`6` switch between
them, and holding :kbd:`Alt` cuts while another tool is active. The
:ref:`editing` chapter shows each tool at work.

Snap Grid
---------

.. figure:: /_static/img/interface-snap-grid.png
   :align: center

   The snap grid button, with the Snap/Grid Settings dialog open next to
   it

Whatever is moved or drawn in the timeline lands on the snap grid, and
the label of the snap grid button shows the current setting. A click
opens the :guilabel:`Snap/Grid Settings` dialog, with a switch for
snapping, the snap length, the note type, and the default length of new
objects. The :ref:`editing` chapter explains each option.

Master Displays and DSP Load
----------------------------

.. figure:: /_static/img/interface-master-displays.png
   :align: center

   The master output spectrum, the master output visualizer and the DSP
   load bar

The two small displays take their signal from the master track: the left
one draws its spectrum and the right one its waveform. Next to them, the
DSP load bar shows how much of the available processing time the audio
engine uses. The bar has the text color below a load of 50 %, turns
orange at 50 % and red at 75 %. A load near 100 % means that the
computer is at its limit; the tooltip of the bar shows the load in
percent and the number of xruns, the buffers that the engine did not
process in time.

Panel Toggles and Notifications
-------------------------------

.. figure:: /_static/img/interface-panel-toggles.png
   :align: center

   The three panel toggles and the notification bell, with a badge that
   counts two unread messages

The three toggle buttons show or hide the left, the bottom and the right
panel, and they do the same as the View menu entries that :ref:`panels`
describes. The bell opens the :ref:`notification history
<notifications>`, and it carries a badge when warnings or errors are
waiting.
