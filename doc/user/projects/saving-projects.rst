.. SPDX-FileCopyrightText: © 2026, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _saving-projects:

Saving a Project
================

Unsaved Changes
---------------

The title of the project window is the name of the project, with an
asterisk at the end as soon as the project differs from its last
save. The asterisk follows the undo history. It appears with the
first change after a save. It goes away when the project is saved, and
when the undo history is back at the point of the last save. A new
project is saved when it is created and starts without the asterisk.

A change that takes no undo step does not set the asterisk yet.

Save
----

:guilabel:`Save` in the :ref:`File menu <menus>`, or :kbd:`Ctrl+S`,
writes the project into its folder. The dialog
:guilabel:`Saving project...` names the step that runs and has a
:guilabel:`Cancel` button. Playback goes on during a save. A save
that is cancelled stops before the project file is written, so the
file stays as it was. The asterisk goes away when the save has
succeeded. Zrythm shows no message after a successful save. After a
failed one, the dialog :guilabel:`Project Save Failed` shows the error.

What a Save Stores
------------------

A save writes the whole project into the file :file:`project.zpj`:
the tracks with their clips and automation, the tempo map, the scenes
and clip slots of the :ref:`clip launcher <clip-launcher>`, the
modulators and port connections of the :ref:`Modular panel
<modular-panel>`, and the plugins with their settings. The audio of the
project is stored in the project folder (:ref:`The Project Folder
<project-folder>`).
After each successful save, Zrythm deletes the audio that nothing in
the project refers to any more. Audio of a removed clip stays as long
as its undo step is in the history. The undo history is not saved, so
nothing can be undone in a project that was just opened.

.. _project-save-as:

Save As
-------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The dialog Save Project As: (1) the group Destination with the
   fields Name and Location, (2) the path of the folder that will be
   created, (3) the status line, (4) the button Save

:guilabel:`Save As…` in the File menu, or :kbd:`Ctrl+Shift+S`, saves
the project as a new project in a new folder. The dialog
:guilabel:`Save Project As` has the fields :guilabel:`Name` and
:guilabel:`Location` under the same rules as on the page
:ref:`Create New Project <creating-projects>`, and it shows the path
of the folder that will be created. The dialog opens with the name of
the project in the folder that holds the project, so its first target
is the open project itself. Enter another name or another location to
get a new folder.

The status line of the dialog says when the name or the location
cannot be used, and the button stays disabled then. This is the case
for a name that is not valid, for a folder that exists and holds other
files, and for a location that Zrythm could not check. A folder that
exists and is empty can be used.

When a project exists in the target folder, the button reads
:guilabel:`Replace`, and the confirmation :guilabel:`Replace
Project?` says that the project file is overwritten and that the
other files in the folder stay on disk.

After a successful Save As, the project continues in the new folder.
The window shows the new name, and every following save goes there.
The audio of the project is copied into the new folder, and the
project file of the previous folder stays as it was at its last save.
Save As also gives a project another name, since Zrythm has no command
for renaming.

.. _closing-a-project:

Closing a Project
-----------------

The close button of the project window closes the project. When it
has unsaved changes, the dialog :guilabel:`Save Changes?` offers
:guilabel:`Save`, :guilabel:`Discard` and :guilabel:`Cancel`.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The dialog Save Changes? over the project window: (1) the text of
   the dialog, (2) the buttons Cancel, Discard and Save

:guilabel:`Save` saves first and closes the window when the save
succeeds. When the save fails, the window stays open.
:guilabel:`Discard` closes the window without saving, and
:guilabel:`Cancel` keeps it open. The startup window returns after
the close.

.. _project-backups:

Backups
-------

.. not-available::

   Zrythm 1 saved the project automatically after an interval and
   kept each save as a backup in the folder :file:`backups` of the
   project. When such a project was opened, Zrythm 1 offered to load a
   backup that was newer than the project file. Zrythm 2 does not save
   automatically and makes no backups. The manual of Zrythm 1
   describes it at
   https://manual.zrythm.org/en/stable/projects/saving-loading.html
   and at
   https://manual.zrythm.org/en/stable/projects/project-structure.html.

Zrythm creates the folder :file:`backups` in every project and
writes nothing into it. To keep versions of a project aside, use
:ref:`Save As <project-save-as>`: each Save As leaves the project
file of the previous folder as it was at its last save.
