.. SPDX-FileCopyrightText: © 2019-2020, 2022, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

Tracks and the Tracklist
========================

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The tracklist in the Arrangement panel: (1) the tracklist header,
   (2) the pinned tracks Chords and Markers, (3) the Master track and the
   tracks below it, (4) the timeline, (5) the drop area below the last
   track

A track is a row of the project. Its header stands in the tracklist at
the left of the Arrangement panel, and its clips lie in the timeline to
the right at the same height, so the two stay aligned while the list
scrolls. A track that carries audio or MIDI also has a channel in the
:ref:`Mixer <mixer>`, with a fader, inserts and sends.

The tracklist has two parts. The pinned tracks at the top stay in place
while the rest of the list scrolls in step with the timeline. A new
project has three tracks: the :ref:`Chord track <chord-track>` and the
:ref:`Marker track <marker-track>`, which are pinned, and the
:ref:`Master track <master-track>` below them. Every track that is added
afterwards goes to the end of the list.

.. _track-header:

The Track Header
----------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   An instrument track header, enlarged: (1) the color strip, (2) the
   icon, (3) the name, (4) the MIDI activity indicator, (5) the mute,
   solo and record buttons, (6) the meters, (7) the Show lanes and Show
   automation buttons, (8) the resize handle at the bottom edge

From left to right, the header shows an indent for each folder level
that the track sits in, a strip in the color of the track, the icon of
its type, and its name in bold while the track is selected. On a
foldable track, an arrow comes before the icon. Its tooltip is
:guilabel:`Collapse` while the track is expanded and :guilabel:`Expand`
while it is collapsed, and a click switches between the two.

The buttons at the right end of the row are the mute button
(:guilabel:`M`), the solo button (:guilabel:`S`) and the record button,
whose tooltip is :guilabel:`Record`. They appear on tracks that have a
channel, and the record button only on tracks that can record. A
:ref:`Folder track <folder-track>` therefore shows none of them. A track
that puts out MIDI has a small indicator next to its name that lights up
with each event, and the meters at the right edge show the level of the
track.

A second row appears when the track is made tall enough. It holds the
button :guilabel:`Show lanes` on tracks that can have lanes, the button
:guilabel:`Show automation` on tracks that have automation, and the
label :guilabel:`Scales` on the Chord track. The handle at the bottom
edge of a track changes its height when it is dragged.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The second row of two tracks, enlarged: (1) the Show lanes button,
   (2) the Show automation button, (3) the label Scales on the chord
   track

A click on a track selects it, and the :ref:`Track Inspector
<track-inspector>` then shows that track. :ref:`tracklist` describes the
selection and the rest of the tracklist.
