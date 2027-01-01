.. SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _clip-slots:

Scenes and Clip Slots
=====================

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The last column of the clip launcher and the header of a scene: (1)
   the Play Scene button, (2) the scene label, (3) the :guilabel:`+`
   above the column for a new scene, (4) the slots of that column

A new project has no scenes. A scene is a column with one clip slot for
every track, and the clips of its slots start together when the scene is
played (:ref:`clip-playback`). Scenes are numbered in the order of the
columns, and the label in a scene header reads :guilabel:`Scene 1`,
:guilabel:`Scene 2` and so on.

A scene is created from the last column of the grid, which has a
:guilabel:`+` in its header and a slot for every track. A double click
on one of its slots creates a new scene; on a MIDI or instrument track
it also puts a MIDI clip in that slot. A file dropped on one of its
slots creates a new scene and imports the file into that slot. If the
clip cannot be added or the import is refused, the new scene stays
empty.

Clip Slots
----------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Clip slots: (1) an empty slot, (2) a slot with a MIDI clip, (3) a
   slot with an audio clip, (4) the launch button at the top left of a
   slot

Every scene has a clip slot for every track. Each slot holds one clip. A
MIDI clip can go into a slot of a :ref:`MIDI track <midi-track>` or an
:ref:`instrument track <instrument-track>`, and an audio clip into a
slot of an :ref:`audio track <audio-track>`. A slot on another track
type takes no clip. An empty slot has the color of the interface
buttons, and a slot with a clip takes the color of its track.

The launch button at the top left of a slot starts and stops its clip
(:ref:`clip-playback`). It is disabled while the slot is empty.

Adding a Clip
-------------

A file is imported into a slot by dropping it from the :ref:`File
Browser <file-browser>` or from a file manager onto the slot. Only the
first file of a drop is imported. A MIDI file becomes one MIDI clip with
the notes of all its tracks, and an audio file becomes an audio clip.
The clip replaces any clip in the slot and starts at the beginning of
the slot. The import is one undo step titled :guilabel:`Import File`. A
refused import shows the notification :guilabel:`Cannot Import File`
with the reason and leaves the slot unchanged. The supported formats are
listed in :doc:`/plugins-files/audio-midi-files/overview`, and the
notification is the same as in the File Browser import
(:ref:`plugins-files/audio-midi-files/file-browser:Importing Files`).

A double click on the slot of a MIDI or an instrument track creates a
MIDI clip in the slot and replaces the clip there. The clip holds two
placeholder notes for now.
