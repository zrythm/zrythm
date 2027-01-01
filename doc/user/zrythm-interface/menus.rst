.. SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _menus:

Menus
=====

The menu bar at the top of the project window has six menus. They are
shown here one by one, with what each entry does. The features
themselves are covered in the chapter they belong to.

.. note::

   The shortcuts shown are those of Windows and GNU/Linux. On macOS,
   :kbd:`Ctrl` is the :kbd:`Cmd` key, Redo is :kbd:`Ctrl+Shift+Z`,
   Fullscreen is :kbd:`Ctrl+Cmd+F` and Preferences is :kbd:`Ctrl+,`.

File
----

The File menu takes care of the project as a whole: saving it, opening
another one, and getting material in and out.

.. figure:: /_static/img/interface-menu-file.png
   :align: center

   The File menu, open

.. list-table::
   :header-rows: 1
   :widths: 26 24 50

   * - Entry
     - Shortcut
     - Action
   * - :guilabel:`Save`
     - :kbd:`Ctrl+S`
     - Saves the project.
   * - :guilabel:`Save As…`
     - :kbd:`Ctrl+Shift+S`
     - Saves the project under a new name or in a new folder.
   * - :guilabel:`Open…`
     - :kbd:`Ctrl+O`
     - Opens another project.
   * - :guilabel:`Import File…`
     -
     - Imports audio files and MIDI files
       (:doc:`/plugins-files/audio-midi-files/overview`).
   * - :guilabel:`Export…`
     -
     - Opens the export dialog (:ref:`export-audio-and-midi`).

Edit
----

The Edit menu holds the undo history and the clipboard actions. Undo and
Redo name the change they will take back or apply next, which makes it
easy to find the right point when several steps need to be undone. The
clipboard entries act on whatever has the focus in the window, such as
the timeline, an editor or the tracklist, and they are disabled when
there is nothing to cut, copy, paste or delete.

.. figure:: /_static/img/interface-menu-edit.png
   :align: center

   The Edit menu, open, with the name of the next change next to Undo

.. list-table::
   :header-rows: 1
   :widths: 26 24 50

   * - Entry
     - Shortcut
     - Action
   * - :guilabel:`Undo`
     - :kbd:`Ctrl+Z`
     - Takes back the last change.
   * - :guilabel:`Redo`
     - :kbd:`Ctrl+Shift+Z` or :kbd:`Ctrl+Y`
     - Applies the last change that was taken back.
   * - :guilabel:`Cut`
     - :kbd:`Ctrl+X`
     - Cuts the selection.
   * - :guilabel:`Copy`
     - :kbd:`Ctrl+C`
     - Copies the selection.
   * - :guilabel:`Paste`
     - :kbd:`Ctrl+V`
     - Pastes the clipboard.
   * - :guilabel:`Duplicate`
     - :kbd:`Ctrl+D`
     - Duplicates the selection.
   * - :guilabel:`Delete`
     - :kbd:`Delete`
     - Deletes the selection.
   * - :guilabel:`Preferences…`
     - :kbd:`Ctrl+Shift+,` on KDE
     - Opens the preferences (:ref:`preferences`). On Windows and on
       GNOME this entry has no shortcut.

View
----

The View menu decides what the window shows: the three panel areas, each
single panel, the full screen mode, and the layout as a whole.
:ref:`panels` explains the entries for the panels and the layout.

.. figure:: /_static/img/interface-menu-view.png
   :align: center

   The View menu, open

.. list-table::
   :header-rows: 1
   :widths: 26 24 50

   * - Entry
     - Shortcut
     - Action
   * - :guilabel:`Fullscreen`
     - :kbd:`F11`
     - Switches between a full screen window and a normal window.

Devices
-------

The Devices menu has one entry, :guilabel:`Audio/MIDI Setup`, which
opens the device selector. There the audio backend, the audio devices
and the MIDI inputs are chosen, which
:doc:`/configuration/device-setup` describes. The entry is disabled when
Zrythm runs with the ``--dummy`` option (:ref:`command-line`).

.. figure:: /_static/img/interface-menu-devices.png
   :align: center

   The Devices menu, open

Tools
-----

The Tools menu runs scripts: :guilabel:`Run Script…` opens a file dialog
for the script to run, and :guilabel:`Run Last Script` repeats the script
that ran last. Both entries are disabled while a script is running, and
:guilabel:`Run Last Script` also until a script has run. :ref:`scripting`
covers the scripting.

.. figure:: /_static/img/interface-menu-tools.png
   :align: center

   The Tools menu, open

Help
----

The Help menu has :guilabel:`About Zrythm`, which shows the version of
Zrythm, information about the system, and the licenses of Zrythm and of
the third-party components it comes with.

.. figure:: /_static/img/interface-menu-help.png
   :align: center

   The Help menu, open
