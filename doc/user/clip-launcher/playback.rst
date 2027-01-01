.. SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _clip-playback:

Playing Clips and Scenes
========================

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The launch button and its menu: (1) the play icon of a stopped slot,
   (2) the stop icon of a playing slot, (3) the menu Launch Quantization
   with the entries Launch Immediately, Launch on Next Bar and Launch on
   Next Beat

A clip of the clip launcher sounds only while the transport rolls. When
the transport stops, the clip is silent and continues when the transport
rolls again. A clip or a scene launched while the transport is stopped
waits, and starts at its launch boundary after the transport starts. A
stop queued while the transport is stopped takes effect at once.

Launching a Clip
----------------

The launch button at the top left of a slot starts and stops its clip. A
click on the button of a stopped slot starts the clip on the next bar.
While the launch waits for the boundary, the button blinks. While the
clip plays, the button shows a stop icon and a thin line moves across
the slot to show the playback position. A click on the button of a
playing clip stops the clip at the next bar.

A right click on the launch button opens the menu
:guilabel:`Launch Quantization` while the slot is stopped or waits for a
stop. The menu holds the entries :guilabel:`Launch Immediately`,
:guilabel:`Launch on Next Bar` and :guilabel:`Launch on Next Beat`. The
choice applies to that launch only.

Playing Scenes
--------------

The play button in the header of a scene launches every clip of the
scene on the next bar. A track whose slot in the scene is empty keeps
playing the clip that runs on it. The stop button at the left of the
header stops every playing clip of every track at the next bar. The
scene header and the stop button have no quantization choice.

Switching a Track to the Timeline
---------------------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   One track row of the clip launcher: (1) the stop button, (2) the clip
   slots, (3) the switch button

The launch of a clip puts its track in clip launcher mode. In this mode
the track plays the clips of the clip launcher and not its clips in the
timeline. The switch button at the right of the track row returns the
track to the timeline, where its timeline clips play again. The button
is enabled while the track is in clip launcher mode, and a click on it
stops the clip of the track. Stopping a clip does not leave clip launcher
mode; a track stays in clip launcher mode until the switch button returns
it to the timeline.

Limitations
-----------

Some parts of the clip launcher are not implemented yet:

* A clip in a slot cannot be opened in the clip editor. The
  :ref:`clip editors <clip-editors>` show a clip that is selected in the
  timeline.
* A clip cannot be removed from a slot; another import, or a double click
  in a slot of a MIDI or an instrument track, replaces it.
* Clips cannot be dragged from the timeline into a slot.
* Recording records to the timeline (:ref:`recording`); recording into a
  clip slot is not available.
* Scenes cannot be renamed, reordered, recolored or removed, and adding a
  scene is not an undo step.
* Follow actions, which start another clip when a clip ends, do not exist
  yet.
* The clip launcher mode of a track is not restored when a project is
  opened.
* Removing a track deletes the clips in its clip slots, and undoing the
  removal does not bring them back.
* No keyboard shortcut shows the clip launcher or starts and stops its
  clips and scenes.
