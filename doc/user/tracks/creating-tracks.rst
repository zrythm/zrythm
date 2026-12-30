.. SPDX-FileCopyrightText: © 2019, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _creating-tracks:

Creating Tracks
===============

Adding an Empty Track
---------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Add track menu, open from the tracklist header: (1) the Add track
   button, (2) the entries for the MIDI and audio tracks, (3) the entry
   Import File…, (4) the entries for the FX, group and folder tracks

The :guilabel:`Add track` button at the left of the tracklist header
opens a menu whose entries stand in groups separated by lines:
:guilabel:`Add MIDI Track` and :guilabel:`Add Audio Track`, then
:guilabel:`Import File…`, then :guilabel:`Add Audio FX Track`,
:guilabel:`Add MIDI FX Track`, :guilabel:`Add Audio Group Track`,
:guilabel:`Add MIDI Group Track` and :guilabel:`Add Folder Track`. Each
Add entry adds one empty track of that type.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A new audio track at the end of the list, selected and shown in the
   Track Inspector, with its route to the Master track

The new track goes to the end of the list, below the last track. In a
new project, that is the position below the :ref:`Master track
<master-track>`. The track is selected, which shows it in the Track
Inspector, and it is named after its type, with a number added when the
name exists already: Audio Track, Audio Track 1, and so on. Its color is
the default color of its type, and a track that puts out audio is routed
to the Master track. The whole step is one entry in the undo history,
named Add Track.

There are no entries for the instrument track and for the master, chord
and marker tracks. An instrument track is created together with its
instrument, as the next section shows, and the other three exist once in
every project.

Instantiating Plugins
---------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A plugin dragged from the Plugin Browser onto a track in the
   tracklist: the track is highlighted because it can take the plugin

A plugin can bring its own track along. Activating a plugin in the
:ref:`Plugin Browser <plugin-browser>`, with a double click or with the
entry :guilabel:`Import` of its context menu, creates a track for it: an
instrument plugin gets an :ref:`instrument track <instrument-track>`, an
audio effect an :ref:`audio FX track <audio-fx-track>` and a MIDI effect
a :ref:`MIDI FX track <midi-fx-track>`. The plugin is placed in the slot
list of its kind, and the undo step is named Import followed by the name
of the plugin. The track itself carries the name of its type; a new name
is given in the :ref:`Track Inspector <track-inspector>`.

A plugin can also be dropped on an existing track, in the tracklist or
in the timeline. The track is highlighted while the drop is possible,
and the plugin goes into the slot list of its kind on that track: an
audio effect into :guilabel:`Inserts`, a MIDI effect into
:guilabel:`MIDI FX` and an instrument into :guilabel:`Instrument`. A
track that cannot host that kind of plugin refuses the drop.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The area below the last track with the text Drop files and plugins
   here, and a plugin being dropped on it

A drop below the last track creates a new track with the plugin at the
end of the list, in the same way as activating the plugin does. The
places for it are the area under the tracklist that reads
:guilabel:`Drop files and plugins here` and the timeline below the last
track.

Importing Files
---------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A MIDI file imported into a new project: one MIDI track named after
   the file, with one lane for each track of the file

:guilabel:`Import File…`, in the Add track menu and in the :ref:`File
menu <menus>`, opens a dialog for MIDI files and audio files, and
several files can be chosen at once. Each MIDI file becomes one
:ref:`MIDI track <midi-track>` named after the file, with one
:ref:`lane <track-lanes>` for each track of the file, and each audio
file becomes one :ref:`audio track <audio-track>` with one clip. All
files of one import form a single undo step named Import Files, and a
file that cannot be read is reported with a warning.

Files can also be dropped onto the timeline. Dropped on a track, they
are imported into that track at the position of the drop: MIDI files
into MIDI and instrument tracks, and audio files into audio tracks.
Dropped below the last track in the timeline, they create their tracks
with the clips at the position of the drop. Dropped on the area under
the tracklist, they create their tracks with the clips at the start of
the project. :ref:`file-browser` describes the import in detail.

Duplicating and Pasting
-----------------------

A track that exists can be the template for a new one.
:ref:`track-operations` describes :guilabel:`Duplicate Track`, which
copies the selected tracks with everything on them, and
:guilabel:`Copy Track` with :guilabel:`Paste Tracks`.

Adding Tracks from the Tracklist
--------------------------------

.. not-available::

   In Zrythm 1, a right click on empty space in the tracklist offered
   the same track types as the add button. Zrythm 2 opens no menu there
   yet; tracks are added from the :guilabel:`Add track` button in the
   tracklist header. The manual of Zrythm 1 describes the old way at
   https://manual.zrythm.org/en/stable/tracks/creating-tracks.html.
