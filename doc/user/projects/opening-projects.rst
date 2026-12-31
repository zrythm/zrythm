.. SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _opening-projects:

Opening a Project
=================

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The page Open a Project of the startup window: (1) the group Recent
   Projects with two rows, (2) the menu button of a row, which holds
   the action Show in File Manager, (3) the action Remove From List at
   the end of a row, (4) the action Clear Recent Projects in the
   header of the group, (5) the button Create New Project..., (6) the
   button Open From Path...

The Startup Window
------------------

Zrythm starts with the startup window. At the very first start, the
page :guilabel:`Welcome` comes first, with a short introduction on a
few slides. The last slide has the button :guilabel:`Get Started`,
which leads to the page :guilabel:`Open a Project`. That page lists
the recent projects and has the buttons :guilabel:`Create New
Project...` and :guilabel:`Open From Path...`.

The group :guilabel:`Recent Projects` holds up to twelve projects, the
last opened or saved first. A row shows the name of the project folder
and its path, and a click on the row opens the project. The menu of a
row has the action :guilabel:`Show in File Manager`, which opens the
folder in the file manager. The action :guilabel:`Remove From List`
takes the project out of the list without touching its folder. The
action :guilabel:`Clear Recent Projects` in the header of the group
empties the whole list after the confirmation :guilabel:`Clear Recent
Projects?`. A project whose folder no longer exists is dropped from
the list when Zrythm starts. Without entries, the page shows the text
:guilabel:`No recent projects yet.`

Ways to Open a Project
----------------------

A project opens from the recent list, with :guilabel:`Open From
Path...`, or with :guilabel:`Open…` in the :ref:`File menu <menus>` of
a project window. The last two open the file dialog :guilabel:`Open
Project`, which starts in the folder that was used for the last new
project. The :file:`project.zpj` file of a project is selected there,
and Zrythm opens the folder that holds it.

Where the system associates :file:`.zpj` files with Zrythm, a double
click on such a file in the file manager starts Zrythm with that
project. The :ref:`command line <command-line>` opens and creates
projects as well.

While the Project Loads
-----------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The progress dialog while a project loads: (1) the step that runs,
   (2) the progress bar, (3) the percentage, (4) the button Cancel

While a project loads, a dialog names the step that runs, from
verifying the project folder to starting the engine, with a progress
bar and its percentage. Its first text is :guilabel:`Loading
project...`. :guilabel:`Cancel` stops the loading while the project
file is read and parsed. The steps that follow, which build the
project, cannot be cancelled.

A plugin that is not installed on the system does not stop the
project from opening. It keeps its place in the project and is marked
as failed, and a warning names the plugins that could not be loaded.
The :ref:`Plugin Window <plugin-window>` says more about them.

One Project at a Time
---------------------

Zrythm has one project open at a time. When another project is opened
from the File menu, the window of the current project closes first,
after the dialog :guilabel:`Save Changes?` when it has unsaved changes
(:ref:`Closing a Project <closing-a-project>`). :guilabel:`Cancel`
keeps the current project open and drops the request for the other
one.

The startup window returns when the project window is closed. A new
project is created there, because the File menu has no entry for a
new project.

When Opening Fails
------------------

A project that cannot be opened is reported in the dialog
:guilabel:`Project Loading Failed`. It shows the text of the error, or
a sentence that points to the log for details. The startup window
returns to the page :guilabel:`Open a Project`. The section
:ref:`Compatibility <project-compatibility>` says which files Zrythm 2
opens.
