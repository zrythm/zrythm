.. SPDX-FileCopyrightText: © 2026, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _project-folder:

The Project Folder
==================

A project is one folder. It holds everything the project needs, so it
can be copied to another disk or to another computer as a whole.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The folder of a project in a file manager, with the folder pool
   expanded: (1) the file project.zpj, (2) the folder backups, (3) the
   folder exports, (4) the folder pool with its folder blocks

.. code-block:: text

    MyProject
    ├── project.zpj    the project file
    ├── backups        stays empty
    ├── exports        the exported audio, with the folder stems
    └── pool
        └── blocks     the audio of the project

The file :file:`project.zpj` holds the project: the tracks with their
clips and automation, the tempo map, the scenes and clip slots of the
:ref:`clip launcher <clip-launcher>`, the modulators and port
connections of the :ref:`Modular panel <modular-panel>`, and the plugins
with their settings. Zrythm writes it as a whole at each save and
replaces the old file in one step, so a save that is interrupted leaves
the previous file intact.

The folder :file:`pool` holds the audio of the project, in the folder
:file:`blocks`. Audio that is imported is copied there, and recorded
audio is written there, so the project does not depend on the files
that were imported. The files in it have generated names. After each
successful save, Zrythm deletes the audio that nothing in the project
refers to any more. Audio of a removed clip stays as long as its undo
step is in the history.

The folder :file:`exports` receives what the :ref:`Export dialog
<export-audio-and-midi>` writes. The folder :file:`backups` is created
by Zrythm and stays empty (:ref:`Backups <project-backups>`).

Moving a Project
----------------

A project is copied or moved as a whole, with the file manager, while
Zrythm does not have it open. A project that was moved is opened with
:guilabel:`Open From Path...`, and it is back in the list of recent
projects from then on. To give a project another name, use
:ref:`Save As <project-save-as>`.

.. _project-compatibility:

Compatibility
-------------

Zrythm does not open projects of Zrythm 1, and nothing converts
them. It also refuses project files that an earlier build of Zrythm
wrote in a different format. In both cases the dialog
:guilabel:`Project Loading Failed` appears. To take audio from a
project of Zrythm 1 into Zrythm, export the audio from Zrythm 1 and
:doc:`import the files </plugins-files/audio-midi-files/overview>`.
