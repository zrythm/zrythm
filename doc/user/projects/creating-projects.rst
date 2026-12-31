.. SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _creating-projects:

Creating a Project
==================

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The page Create New Project of the startup window: (1) the back
   button in the header, (2) the field Name, (3) the field Location,
   (4) the field Template with its list closed, (5) the button Create
   Project, (6) the button Cancel

The button :guilabel:`Create New Project...` on the page
:guilabel:`Open a Project` of the startup window opens the page
:guilabel:`Create New Project`. A project can be created only while no
other project is open. The page has the group :guilabel:`Project
Details` with the fields :guilabel:`Name`, :guilabel:`Location` and
:guilabel:`Template`. :guilabel:`Create Project` becomes available when
the name is valid and a location is chosen. :guilabel:`Cancel` and the
back button return to the page :guilabel:`Open a Project`.

Zrythm needs an open audio device to create a project. Without one,
the dialog :guilabel:`Project Loading Failed` reports it and points to
the device settings.

Name, Location and Template
---------------------------

:guilabel:`Name` is the name of the project and, at the same time,
the name of the folder that Zrythm creates for it. The name has to work
as a folder name on every system. It cannot contain the characters
``/``, ``\``, ``<``, ``>``, ``:``, ``"``, ``|``, ``?`` or ``*``, and it
cannot end with a period or a space. When a folder with that name
exists in the location, Zrythm adds a number in parentheses to the
name, as in ``Untitled Project (1)``.

:guilabel:`Location` is the folder in which the project folder is
created. It starts at the folder that was used for the last new
project. At the first start, that is a folder named Zrythm in the
documents of the user.

:guilabel:`Template` decides what the new project contains. Its list
starts with :guilabel:`Blank Project`, and the section
:ref:`Templates <project-templates>` describes the rest.

The New Project
---------------

:guilabel:`Create Project` creates the folder, saves the new project
into it at once and opens it. While the project is created, the
startup window shows the page :guilabel:`Creating Project` with a busy
indicator.

A blank project contains three tracks: the :ref:`Chord track
<chord-track>` with the scale A Aeolian on it, the :ref:`Marker track
<marker-track>` with the markers Start and End, and the :ref:`Master
track <master-track>`. The tempo is 120 BPM in 4/4, and the :ref:`loop
<loop-points-and-markers>` is on and runs from bar 1 to bar 5.

When the project cannot be created, for example because the folder
cannot be written or the selected template cannot be read anymore, the
dialog :guilabel:`Project Loading Failed` reports it. The startup
window returns to the page :guilabel:`Open a Project`.

.. _project-templates:

Templates
---------

A template is a project folder that lies in a templates folder.
Zrythm reads two of them. The folder :file:`templates` in the
:ref:`Zrythm user path <configuration/preferences:Zrythm User Path>`
holds the templates of the user, and the folder :file:`templates` in
the data of the installation holds the templates that come with
Zrythm. No templates are shipped, so the list holds
:guilabel:`Blank Project` and the templates of the user. Each entry
is named after its folder.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The page Create New Project with the list of the field Template
   open: (1) the entry Blank Project, (2) the templates of the user,
   (3) the templates of the installation

To make a template, save a project and copy its folder into the
:file:`templates` folder of the user path with the file manager.
Zrythm has no command that saves a project as a template. The list of
templates is read when Zrythm starts, so a template that was added
appears after the next start.

A project that is created from a template gets the name and the
folder that were entered on the page. It takes the tracks, the clips,
the plugins with their settings and open windows, and the audio from
the template. The template folder itself is only read, so it stays as
it is and serves for any number of projects.
