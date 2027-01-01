.. SPDX-FileCopyrightText: © 2019, 2022, 2026, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _plugin-browser:

Plugin Browser
==============

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Plugin Browser: (1) the search field, (2) the Filters button,
   (3) the chips of the active filters, (4) the list with the favorite
   and import actions of a row and its menu button, (5) the
   description of the highlighted plugin

The Plugin Browser lists the plugins that Zrythm found on the system
(:ref:`scanning-plugins`). It is a tab of the right panel, and the
entry :guilabel:`Plugin Browser` of the submenu :guilabel:`Panels` in
the View menu shows it (:ref:`panels`).

Search and Filters
------------------

The search field filters the list by the name of the plugin, and the
text is remembered between sessions. The button :guilabel:`Filters`
opens a popup with three kinds of filters: :guilabel:`Favorites`, the
types :guilabel:`Instrument`, :guilabel:`Effect`, :guilabel:`MIDI` and
:guilabel:`Modulator`, and one entry for each format that was found.
Each active filter appears as a chip under the search row, and the
small button on the chip removes it. :guilabel:`Clear` in the popup
removes all filters at once. The type and format filters are
remembered between sessions.

The List
--------

The list is sorted by name. A row shows the icon of the type, the
name of the plugin and its vendor, or its format when the vendor is
unknown. The star at the right of a row marks it as a favorite, which
is remembered between sessions, and the second action imports the
plugin. The menu button of the row offers :guilabel:`Show in File
Manager`, which opens the folder of the plugin file, and
:guilabel:`Plugin Info`, which opens a dialog with the vendor, the
format, the category and the location of the plugin.

The area under the list describes the highlighted plugin: its name,
its category and format, and its vendor. A click on a row highlights
it, and the :kbd:`Up` and :kbd:`Down` keys move the highlight. No key
imports the highlighted plugin yet.

When the search or the filters exclude every plugin, the list is
empty and the browser reads :guilabel:`No Plugins Match` and offers
:guilabel:`Clear Filters`.

Instantiating Plugins
---------------------

The import action of a row and a double click on the row add the
plugin to the project. An instrument gets a new :ref:`instrument
track <instrument-track>`, an effect a new :ref:`audio FX track
<audio-fx-track>`, a MIDI effect a new :ref:`MIDI FX track
<midi-fx-track>`, and a :ref:`modulator <plugin-types>` goes into the
global rack without a track of its own. The new track is placed at the
end of the tracklist.

A plugin can also be dragged into the project:

* onto a slot of a plugin list, which inserts it at that position in
  the list of its kind on that track
* onto the footer of a plugin list, which appends it to the list of
  its kind on that track
* onto a track in the tracklist or in the timeline, which puts it into
  the list of its kind on that track
* below the last track or onto the area under the tracklist, which
  adds it to the project in the same way as the import action

A track that cannot hold the plugin refuses the drop
(:ref:`creating-tracks`).

A modulator dropped on a track goes into the modulator rack of that
track, and one dropped below the last track or onto the area under the
tracklist goes into the global rack (:ref:`modular-panel`).

.. not-available::

   Zrythm 1 had collections of plugins, and tabs that filtered the
   browser by collection, author, category and protocol. Zrythm 2 has
   favorites and filters by type and format instead, and collections
   and the filters by author and category are not available yet. The
   manual of Zrythm 1 describes the collections at
   https://manual.zrythm.org/en/stable/plugins-files/plugins/plugin-browser.html.
