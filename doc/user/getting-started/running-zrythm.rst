.. SPDX-FileCopyrightText: © 2019-2022, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _running-zrythm:

Running Zrythm
==============

Zrythm starts with the startup window. On the first start the window
shows a few welcome pages; on every later start it shows the page Open
a Project. A project opens in a project window, and the plugin scan
runs in the background from the moment the startup window opens.

First Start
-----------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The first-start page Read the Manual: (1) the button to the previous
   page, (2) the slide with the link to the user manual, (3) the page
   indicator, (4) the button to the next page

At the first start the startup window shows the welcome pages in this
order:

* Welcome
* Read the Manual
* Donate, in builds that are not installer builds and in trial builds
* All Ready!

The arrows at the sides of a page move to the previous page and to the
next page. The dots at the bottom show the position; a click on a dot
jumps to its page, and a swipe moves to another page as well. The last
page has the button :guilabel:`Get Started`, which closes the welcome
pages and shows the page :guilabel:`Open a Project`. After the welcome
pages are completed, later starts open that page directly. A project
passed on the command line opens at once and skips the welcome pages
(:ref:`command-line`).

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The last welcome page All Ready!: (1) the title, (2) the button Get
   Started

When no audio device is open, :guilabel:`Get Started` posts the warning
:guilabel:`No Audio Device` with the button :guilabel:`Open Device
Selector`. A run with the dummy device has no device to select and does
not post the warning (:ref:`command-line`). The :doc:`device setup page
</configuration/device-setup>` describes the behavior when no device
can be opened.

Plugin Scan
-----------

The scan for plugins starts when the startup window is created and runs
in the background. While the scan runs, the page :guilabel:`Open a
Project` shows a busy indicator with the text :guilabel:`Scanning
Plugins...` at its bottom. The scan does not block the welcome pages,
and a project can be created or opened while it runs.
:ref:`scanning-plugins` describes the scan, the formats and the
folders.

Opening a Project
-----------------

The page :guilabel:`Open a Project` lists the recent projects and has
the buttons :guilabel:`Create New Project...` and :guilabel:`Open From
Path...`. :ref:`opening-projects` describes the page and
:ref:`creating-projects` describes how a project is created. The
project then opens in its project window, which
:doc:`/zrythm-interface/overview` describes.

Language and User Path
----------------------

Zrythm has no first-start dialog for the interface language or for the
folder of the user data. The language is a setting on the page
:guilabel:`Appearance` of the :ref:`preferences`, in the group
:guilabel:`Language & Text`. The Preferences dialog opens from the menu
of a project window, so the language is chosen after a project window
exists. :guilabel:`System` follows the language of the operating
system, and a chosen language is used at once.

Zrythm keeps the user data in the default folder of the operating
system. The option ``--user-data-dir`` on the command line puts it into
a folder of its own (:ref:`command-line`). The :ref:`Zrythm User Path
<configuration/preferences:Zrythm User Path>` section describes the
folders and their contents. A new ``--user-data-dir`` starts with the
welcome pages.
