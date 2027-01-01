.. SPDX-FileCopyrightText: © 2019, 2024, 2026, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _tracklist:

Tracklist
=========

The Tracklist Header
--------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The tracklist header: (1) the Add track button, (2) the Clip Launcher
   toggle, (3) the Timeline toggle, (4) the BPM & Time Signature toggle

The header above the tracklist has four buttons. The :guilabel:`Add
track` button at the left opens the menu that :ref:`creating-tracks`
describes. Next to it, the toggles :guilabel:`Clip Launcher` and
:guilabel:`Timeline` show or hide the two views to the right of the
tracklist. The timeline is shown by default and the clip launcher is
hidden, and both can be shown at once. The :ref:`clip launcher
<clip-launcher>` has its own chapter.

The :guilabel:`BPM & Time Signature` toggle at the right of the header
shows the tempo map as a lane under the ruler, together with a legend
under the header.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The tracklist header with BPM & Time Signature switched on: the
   legend under the header and the tempo map lane under the ruler

:doc:`/playback-and-recording/bpm-and-time-signatures` describes the
tempo map.

Selecting Tracks
----------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Three tracks selected in the tracklist: one by a click, one added
   with Ctrl held, and a range added with Shift held

A click on a track selects it alone. Holding :kbd:`Ctrl` while clicking
adds a track to the selection or removes it from the selection, and
holding :kbd:`Shift` selects the range from the track that was current
to the one that is clicked. There is no command that selects all tracks.

The selection shows in several places. The :ref:`Track Inspector
<track-inspector>` shows the track that was clicked last. The actions
:guilabel:`Cut`, :guilabel:`Copy`, :guilabel:`Duplicate` and
:guilabel:`Delete` in the :ref:`Edit menu <menus>` act on the selected
tracks, and so does the context menu of a track
(:ref:`track-operations`). Selecting a track also arms it for recording
and disarms the tracks that an earlier selection had armed, until the
setting for this is ported (see `Tracklist Settings`_). A track that is
added is selected by itself, and when the project window opens, the
last track of the project is selected.

Pinning Tracks
--------------

The pinned tracks at the top of the tracklist stay in place while the
rest of the list scrolls. Every project has its :ref:`Chord track
<chord-track>` and its :ref:`Marker track <marker-track>` there, so the
chords and the markers stay in view.

.. not-available::

   The entry Pin/Unpin Track of the Zrythm 1 context menu, which moved a
   track to the pinned part of the list or back, is not ported to Zrythm
   2 yet. The manual of Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/tracks/tracklist.html.

Track Visibility and Filtering
------------------------------

A track is shown when it is not inside a collapsed folder. The arrow of
a :ref:`folder track <folder-track>` or of a group track hides or shows
the tracks inside it, and the status bar counts the tracks of the
project.

.. not-available::

   The tracklist of Zrythm 1 had a button that opened a filter by name,
   track type and state, a table with a switch for each track, and a
   count of the visible tracks at its top. Its context menu had the
   entry Hide. None of this is ported to Zrythm 2 yet. The manual of
   Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/tracks/tracklist.html.

Tracklist Settings
------------------

.. not-available::

   The tracklist settings of Zrythm 1, Auto-arm for Recording and
   Auto-select, are not ported to the Preferences of Zrythm 2 yet. The
   auto-arm behavior is on by default and cannot be switched off from
   the interface yet, and selecting a track by selecting its clips has
   no effect yet. The
   manual of Zrythm 1 describes the settings at
   https://manual.zrythm.org/en/stable/tracks/tracklist.html.

The Area Below the Last Track
-----------------------------

The empty area under the last track reads :guilabel:`Drop files and
plugins here`. A file dropped there is imported, and a plugin dropped
there creates a track with that plugin at the end of the list
(:ref:`creating-tracks`).
