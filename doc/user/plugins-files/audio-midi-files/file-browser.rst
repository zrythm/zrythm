.. SPDX-FileCopyrightText: © 2019-2021, 2024, 2026, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _file-browser:

File Browser
============

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The File Browser: (1) the tree of folders and files, (2) the line
   with the path, the type and the size of the selected file

The File Browser shows the files of the system. It is a tab of the
right panel, and the entry :guilabel:`File Browser` of the submenu
:guilabel:`Panels` in the View menu shows it (:ref:`panels`).

The panel lists the folders and files of the system as a tree. A
click on a file selects it, and the line under the tree shows its
path, its type and its size. A file is imported by dragging it from
the tree into the project.

Bookmarks
---------

.. not-available::

   Zrythm 1 had a list of bookmarked folders in the File Browser, with
   a predefined bookmark for the home directory and entries to add
   and delete bookmarks. Zrythm 2 has no bookmarks yet. The manual of
   Zrythm 1 describes them at
   https://manual.zrythm.org/en/stable/plugins-files/audio-midi-files/file-browser.html.

Filtering
---------

.. not-available::

   Zrythm 1 had buttons that limited the list to audio files, MIDI
   files or preset files. Zrythm 2 has no filters in the File Browser
   yet. The manual of Zrythm 1 describes them at
   https://manual.zrythm.org/en/stable/plugins-files/audio-midi-files/file-browser.html.

Searching
---------

.. not-available::

   Zrythm 1 had a search box that filtered the list by a term. Zrythm
   2 has no search in the File Browser yet. The manual of Zrythm 1
   describes it at
   https://manual.zrythm.org/en/stable/plugins-files/audio-midi-files/file-browser.html.

Auditioning
-----------

.. not-available::

   Zrythm 1 could play the selected file in the File Browser, with a
   volume control and an instrument for MIDI files. Zrythm 2 has no
   auditioning yet. The manual of Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/plugins-files/audio-midi-files/file-browser.html.

Preferences
-----------

.. not-available::

   Zrythm 1 had settings for the File Browser that played a file when
   the selection changed and showed unsupported and hidden files.
   Zrythm 2 has no such settings yet. The manual of Zrythm 1
   describes them at
   https://manual.zrythm.org/en/stable/plugins-files/audio-midi-files/file-browser.html.

Importing Files
---------------

:guilabel:`Import File…` in the File menu and in the Add track menu
open the dialog :guilabel:`Import Files`, where several files can be
chosen at once (:ref:`creating-tracks`). Each file becomes a track of
its own, with its clips at the start of the project.

A file can also be dropped into the project:

* onto a track in the timeline, where it is imported into that track
  at the position of the drop, snapped to the grid: an audio file
  into an :ref:`audio track <audio-track>`, a MIDI file into a
  :ref:`MIDI track <midi-track>` or an :ref:`instrument track
  <instrument-track>`
* below the last track in the timeline, where it creates its tracks
  with the clips at the position of the drop
* onto the area under the tracklist, which reads :guilabel:`Drop
  files and plugins here`, where it creates its tracks with the clips
  at the start of the project
* onto a :ref:`clip slot <clip-slots>` of the clip launcher, which
  imports the first dropped file into that slot

A double click on a file in the File Browser does not import it yet.

What an Import Creates
----------------------

An audio file becomes an :ref:`audio track <audio-track>` named after
the file, with one clip. A MIDI file becomes a :ref:`MIDI track
<midi-track>` named after the file, with one :ref:`lane
<track-lanes>` for each track of the file that has notes, and each
clip takes the name of its track in the file when it has one.

All files of one import form a single undo step named :guilabel:`Import
Files`. A file that cannot be imported is reported with the
notification :guilabel:`Cannot Import File` and the reason, and the
other files are still imported. A file is refused when its type is not
supported, when a MIDI file cannot be read or has no notes, and when
it is dropped on a track that cannot hold it.

Zrythm copies the audio of an imported file into the project, so the
file can be moved or deleted afterwards without changing the project.
