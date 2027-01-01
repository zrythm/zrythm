.. SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _clip-launcher:

Clip Launcher
=============

.. experimental::

   The clip launcher is experimental. Its controls and its project
   data can change, and some parts are unfinished.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The project window with the clip launcher open: (1) the Clip
   Launcher toggle in the tracklist header, (2) the clip launcher
   between the tracklist and the timeline

The clip launcher plays clips from a grid of scenes and tracks. A scene
is a column of the grid and a track is a row, and every cell is a clip
slot that can hold a MIDI or an audio clip. The clips in the grid loop
while the transport rolls. This chapter describes the grid, how clips
get into it, and how clips and scenes are played.

Showing the Clip Launcher
-------------------------

The :guilabel:`Clip Launcher` button in the tracklist header
(:ref:`tracklist`) shows and hides the clip launcher. The button is off
when a project opens. The clip launcher is a pane of the Arrangement
panel between the tracklist and the timeline, and the timeline can stay
visible at the same time. The button is the only control that shows the
clip launcher; the View menu has no entry for it and there is no
keyboard shortcut.

The rows follow the tracks of the tracklist. A row has the height of its
track, the pinned tracks stay at the top, and the other rows scroll with
the timeline. A track that the tracklist hides has no row in the clip
launcher.

The Clip Launcher View
----------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The clip launcher: (1) the stop button, (2) the Play Scene button,
   (3) the scene label, (4) a clip slot with its launch button, (5) the
   column for a new scene, (6) the switch button of a track

The header of the clip launcher holds a stop button at its left, a scene
header for every scene, and a column at the end with a :guilabel:`+`
above it. The stop button has the tooltip :guilabel:`Stop Scenes` and
stops every clip of every track. Each scene header has a play button
with the tooltip :guilabel:`Play Scene` and the label
:guilabel:`Scene 1`, :guilabel:`Scene 2` and so on, in the order of the
columns.

Under the header, every track has a row with a stop button at its left,
a clip slot for every scene, and a switch button at its right. The stop
button at the left of each track row has no function yet. The switch
button at the right end of the header has no function yet either. The
switch button at the right of a track row returns the track to the
timeline. It is enabled while the track is in clip launcher mode
(:ref:`clip-playback`).

The last column of the grid has no scene. Its slots are the place to add
a scene (:ref:`clip-slots`).

.. toctree::
   :maxdepth: 1

   scenes-and-slots
   playback
