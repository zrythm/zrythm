.. SPDX-FileCopyrightText: © 2022, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _track-lanes:

Track Lanes
===========

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   An instrument track with its lanes shown: (1) the Show lanes button,
   (2) the lane rows with their names under the track, (3) the clips of
   each lane in the timeline

Instrument, audio and MIDI tracks can hold clips on several lanes, one
under the other, so that clips which overlap in time do not have to
share a row. A new track has one lane, named Lane 1. The button
:guilabel:`Show lanes` in the second row of the track shows the lanes.
Each lane then gets a row under the track in the tracklist, with its name
and a handle for its height, and a row of the same height in the
timeline.

A clip goes to the first lane that is free where the clip lies in time.
When every lane is taken there, a new lane is added under the last one
and the lanes are shown. The list always keeps one empty lane at the
end, and empty lanes at the end disappear again when clips are moved or
removed. Lanes are numbered by their position, so a lane is named after
the row it is in.

Deleting a Lane
---------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The context menu of a lane row with the entry Delete Lane

A right click on a lane row offers :guilabel:`Delete Lane`. It removes
the lane with the clips on it as one undo step. The entry is enabled on
every lane except the last one, since a track keeps its last lane.

Recording
---------

Lanes keep takes apart. With the record mode :guilabel:`Create takes`,
every pass of a looped recording lands on a new lane, and
:guilabel:`Create takes (mute previous)` also mutes the clip of the pass
before. :ref:`playback-and-recording/recording:Recording Modes` describes
the modes.

MIDI Export
-----------

.. not-available::

   Zrythm 1 could export the lanes of a track as separate tracks of a
   MIDI file. The export dialog of Zrythm 2 has the switch
   :guilabel:`Export Lanes as Tracks` on its MIDI page, but the switch is
   not connected to the export yet, so it changes nothing. The manual of
   Zrythm 1 describes the export at
   https://manual.zrythm.org/en/stable/tracks/track-lanes.html.
