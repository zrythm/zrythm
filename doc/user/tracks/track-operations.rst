.. SPDX-FileCopyrightText: © 2019, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _track-operations:

Track Operations
================

The operations on tracks act on the selected tracks (:ref:`tracklist`).
Each of them that changes the project is one entry in the undo history.

Moving Tracks
-------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Two tracks being dragged: (1) the dragged tracks drawn at half
   opacity, (2) the line that marks where they land, (3) a folder track
   tinted as the target of a drop into the folder

Tracks are moved by dragging their headers up or down. Dragging a track
that is not selected selects it, and all selected tracks move together
and keep their order. A line shows where they will land: above the track
under the pointer, or below the last track. Dragging is the only way to
move tracks, since there are no menu entries or shortcuts for it, and
the :ref:`Master track <master-track>` is dragged like any other.

To move tracks into a folder, they are dropped on the middle of a
:ref:`folder track <folder-track>`, of an :ref:`audio group track
<audio-group-track>` or of a :ref:`MIDI group track <midi-group-track>`.
The target is tinted while the pointer is over its middle, and the
dropped tracks become its children. A collapsed target expands to show
them. A drop on the top part or the bottom part of a track puts the
moved tracks above or below that track, inside the folder that the
track is in. A folder
that is moved brings the tracks inside it, and it cannot be dropped into
one of its own children. Tracks in the pinned part of the list stay in
that part.

The move is one undo step named Move Tracks, and the moved tracks stay
selected afterwards.

.. not-available::

   In Zrythm 1, holding :kbd:`Ctrl` while dropping copied the tracks
   instead of moving them. Zrythm 2 has no copy by drag yet;
   :guilabel:`Copy Track` with :guilabel:`Paste Tracks`, or
   :guilabel:`Duplicate Track`, copies tracks. The manual of Zrythm 1
   describes the old way at
   https://manual.zrythm.org/en/stable/tracks/track-operations.html.

The Context Menu
----------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The context menu of three selected tracks: Cut 3 Tracks, Copy 3
   Tracks, Paste Tracks, Duplicate 3 Tracks and Delete 3 Tracks

A right click on a track header selects that track when it is not
selected and opens a menu with five entries: :guilabel:`Cut Track`,
:guilabel:`Copy Track`, :guilabel:`Paste Tracks`, :guilabel:`Duplicate
Track` and :guilabel:`Delete Track`. With several tracks selected, the
entries name their number, as in :guilabel:`Delete 3 Tracks`. The same
actions are in the :ref:`Edit menu <menus>` with their shortcuts,
:kbd:`Ctrl+X`, :kbd:`Ctrl+C`, :kbd:`Ctrl+V`, :kbd:`Ctrl+D` and
:kbd:`Delete`, and they act on the tracklist when the tracklist has the
focus.

The entries that change or remove tracks are disabled when the
:ref:`Master track <master-track>`, the :ref:`Chord track <chord-track>`
or the :ref:`Marker track <marker-track>` is among the selected tracks,
since each of them exists once in every project.

Copying, Pasting and Duplicating
--------------------------------

:guilabel:`Copy Track` puts the selected tracks on the clipboard with
their lanes, clips, automation, channels and plugins, and a folder
brings the tracks inside it. :guilabel:`Paste Tracks` inserts them after
the last selected track, or at the end of the list when nothing is
selected, and the routing among the pasted tracks is kept. When content
could not be carried over, such as audio that lives in another project,
a warning lists what was dropped. A plugin on the clipboard has to be
instantiated before the paste completes. A plugin that fails, or that
takes longer than 30 seconds, fails the whole paste, and nothing is
pasted.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The warning after a paste that could not carry over an audio item and
   two references to other projects

:guilabel:`Duplicate Track` inserts a copy of each selected track as one
block after the last selected track, in the folder of the originals when
they share one, and selects the copies. The clipboard stays as it was.
Cut, paste and duplicate are one undo step each, named after the action
and the number of tracks.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Two tracks and their duplicates below them, with the copies selected

Deleting Tracks
---------------

:guilabel:`Delete Track` removes the selected tracks together with their
clips, and a folder or a group track takes the tracks inside it. Sends
and routes that led into a deleted track are cleared. The deletion is
one undo step named Delete Track or Delete Tracks, and undo brings the
tracks back at their old positions with their routes. When no track is
left selected after a delete, the track at the position of the first
removed track is selected.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The tracklist after the deletion of a folder track: the folder and
   the tracks that were inside it are gone

Renaming, Color and Notes
-------------------------

A track is renamed and colored in the :ref:`Track Inspector
<track-inspector>`, in its section :ref:`Track Properties
<track-properties>`: the name with a double click, the color from a
picker, and a note in the field :guilabel:`Notes`. Each of these changes
is one undo step.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Name field of the Track Inspector while it is edited, with the
   whole name selected

Changing the Track Icon
-----------------------

.. not-available::

   Each type of track has a fixed icon in Zrythm 2, and no control
   changes the icon of a track yet. The manual of Zrythm 1 describes
   the icon picker at
   https://manual.zrythm.org/en/stable/tracks/track-operations.html.

Lock and Freeze
---------------

.. not-available::

   The entry Lock, which blocked edits on a track, and the entry Freeze,
   which rendered a track to audio to save processing power, are not
   ported to Zrythm 2 yet. The manual of Zrythm 1 describes them at
   https://manual.zrythm.org/en/stable/tracks/track-operations.html.

Entries of the Zrythm 1 Context Menu
------------------------------------

.. not-available::

   Eight entries of the Zrythm 1 context menu are not ported to Zrythm
   2 yet: Hide, Pin/Unpin, Append Track Objects to Selection, Quick
   Bounce, Bounce…, Disable, Show Used Lanes and Hide Unused Lanes. The
   manual of Zrythm 1 describes the menu at
   https://manual.zrythm.org/en/stable/tracks/track-operations.html.

The table lists every entry of the context menu of Zrythm 1 and where
its function is in Zrythm 2.

.. list-table:: The entries of the Zrythm 1 context menu
   :header-rows: 1
   :widths: 40 60

   * - Entry in Zrythm 1
     - In Zrythm 2
   * - Delete
     - :guilabel:`Delete Track`
   * - Duplicate
     - :guilabel:`Duplicate Track`
   * - Hide
     - Not ported yet
   * - Pin/Unpin
     - Not ported yet
   * - Change Color
     - The Track Inspector, section :ref:`Track Properties
       <track-properties>`
   * - Rename
     - The Track Inspector, section :ref:`Track Properties
       <track-properties>`
   * - Append Track Objects to Selection
     - Not ported yet
   * - Quick Bounce, Bounce…
     - Not ported yet
   * - Fader controls
     - The section :ref:`Fader <track-inspector>` of the Track Inspector
       and the strip in the :ref:`Mixer <mixer>`
   * - Direct Output
     - The strip in the :ref:`Mixer <mixer>` (:ref:`mixing`)
   * - Disable
     - Not ported yet
   * - Track MIDI Channel
     - The Track Inspector, section :ref:`MIDI Input <track-inputs>`
   * - Show Used Lanes, Hide Unused Lanes
     - Not ported yet
