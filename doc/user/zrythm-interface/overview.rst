.. SPDX-FileCopyrightText: © 2019-2021, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

The Project Window
==================

When a project is created or opened, Zrythm opens it in a project window,
and everything that concerns the project happens there. The window is
arranged the same way in every project, so its parts are the same
whichever project is open.

.. figure:: /_static/img/interface-project-window.png
   :align: center

   The project window: (1) menu bar, (2) toolbar with the transport
   controls in its middle, (3) left panel, (4) Arrangement panel with the
   tracklist and the timeline, (5) bottom panel, (6) right panel, (7)
   status bar

Across the top of the window sit the menu bar (1) and the toolbar (2).
The toolbar has the :ref:`transport controls <transport-bar>` in its
middle, so that play, record, tempo and position are always in reach,
and the :ref:`editing tools <main-toolbar>` at its left end.

Everything else is a panel. The Arrangement panel (4) fills the center
of the window: it lists the tracks of the project in the tracklist on the
left and shows their clips in the timeline on the right, and this is
where most of the work on a project takes place. Around it are three
more areas, the left (3), bottom (5) and right (6) panels, which hold
the inspectors, the clip editors, the mixer, the browsers and the
monitor section. None of this is fixed: any panel can be dragged to any
place, or into a window of its own, as :ref:`panels` shows. The status
bar (7) at the bottom edge reports the sample rate and the buffer size
of the audio engine.

The title of the window is the title of the project, followed by an
asterisk as soon as something in it is not saved. Zrythm has one project
window at a time: when another project is opened, the current window
closes first, and it asks about unsaved changes if there are any.
