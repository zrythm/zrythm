.. SPDX-FileCopyrightText: © 2019-2022, 2024, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _preferences:

Preferences
===========

The Preferences dialog holds the settings that apply to Zrythm as a
whole: the theme and the language of the interface, the behavior of the
transport and of the controls, the folders that are searched for
plugins, the MCP server and the reset to the defaults. The settings of
a project are saved with the project and are not part of the dialog.

Opening the Dialog
------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Preferences dialog with the page Appearance: (1) the search
   field, (2) the list of categories, (3) the page with its groups of
   rows

The entry :menuselection:`Edit --> Preferences…` opens the dialog
(:ref:`menus`). The dialog is a window of its own, and the project
window stays usable while it is open. The list on the left holds the six
categories :guilabel:`Appearance`, :guilabel:`Playback & Mixing`,
:guilabel:`Editing`, :guilabel:`Plugins`, :guilabel:`Integrations` and
:guilabel:`Advanced`, and a click on a category shows its page on the
right. A page is made of groups of rows. A row has a title, and a row
that sets something has a line under it that explains it.

The window has no OK, Cancel or Apply button. A control applies its
change as soon as it is used, and :kbd:`Esc` closes the window.

Finding a Setting
-----------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The results of a search for the word "plugin": (1) the search field
   with the word, (2) the heading that counts the matches, (3) a result
   with the title of its row, its page and its group

The field :guilabel:`Search preferences` at the top searches all six
pages. It looks at the title and the description of each row, the title
of its group and the title of its page, and a row is a match when every
word of the search occurs in them. While the field holds text, the
results take the place of the page. The heading above them counts the
matches, as in :guilabel:`3 matching settings`, or reads
:guilabel:`No matching settings`. Each result shows the title of the
row, and under it the page and the group, as in :guilabel:`Plugins →
Search Paths`.

A click on a result opens the page of that row. The page does not
scroll to the row, so the row has to be looked for on the page.
:kbd:`Down` moves from the search field to the first result,
:kbd:`Enter` opens the current result, and :kbd:`Esc` clears the
search. A second :kbd:`Esc` closes the dialog.

Appearance
----------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The page Appearance with the list of accent colors open: (1) the
   group Theme with Interface Theme and Accent Color, (2) the group
   Language & Text with Language

The group :guilabel:`Theme` sets the colors of the interface.
:guilabel:`Interface Theme` switches between :guilabel:`Dark`, the
default, and :guilabel:`Light`. :guilabel:`Accent Color` is the color
of the selection, the focus and the active controls. Its list holds
seven colors, and the theme decides which of them are offered:
:guilabel:`Celestial Blue` and :guilabel:`Electric Purple` in both
themes, :guilabel:`Zrythm Orange`, :guilabel:`Jonquil Yellow`,
:guilabel:`Spring Green` and :guilabel:`Munsell Red` in the dark theme,
and :guilabel:`Gunmetal` in the light theme. When the theme changes to
one that does not offer the chosen color, the interface uses
:guilabel:`Zrythm Orange` in the dark theme and :guilabel:`Celestial
Blue` in the light theme, and the list shows that color, until another
color is chosen.

The group :guilabel:`Language & Text` sets the language of the menus,
the labels and the messages. The list of :guilabel:`Language` starts
with :guilabel:`System`, which follows the language of the operating
system, and goes on with the languages Zrythm is translated into, each
with the percentage of its translation that is finished, except
English. A new language is used at once, without a restart.

Playback & Mixing
-----------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The page Playback & Mixing: (1) the group Transport with Return To
   Cue and Start Playback On MIDI Input, (2) the group Controls with
   Pin The Cursor While Dragging

The group :guilabel:`Transport` holds the switches :guilabel:`Return To
Cue` and :guilabel:`Start Playback On MIDI Input`, which the page
:ref:`transport-controls` describes.

The group :guilabel:`Controls` holds :guilabel:`Pin The Cursor While
Dragging`, which is off by default. With it on, the mouse cursor is
hidden while a knob or a fader is dragged and is put back to where the
drag started, so that the drag can go on past the edge of the screen
(:ref:`Drag Comfort <zrythm-interface/transport-bar:Drag Comfort>`).

Editing
-------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The page Editing: (1) the group General, (2) the field Undo Stack
   Length

The page :guilabel:`Editing` has one setting. :guilabel:`Undo Stack
Length` is the number of steps that the undo history of a project
keeps. It runs from 16 to 1024 in steps of 16, and its default is 128.
The value applies to the open project at once and to every project that
is opened later.

Plugins
-------

The page :guilabel:`Plugins` holds the switch :guilabel:`Open Plugin
Editors On Instantiation`, the folders that are searched for plugins in
addition to the default locations, and the button that scans every
folder again. :ref:`scanning-plugins` describes the page.

Integrations
------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The page Integrations: (1) the group MCP Server with the switch
   Enable MCP Server and the field MCP Port, (2) the group MCP Access
   Tokens with one token and its button Remove

The page :guilabel:`Integrations` holds the settings of the MCP server.
The Model Context Protocol is a way for an AI assistant or another
program to talk to Zrythm. Its server answers on a port of the local
computer only, and a client needs an access token to connect. The
server is off by default. The group :guilabel:`MCP Server` has the
switch :guilabel:`Enable MCP Server` and the field :guilabel:`MCP
Port`. The line under the switch names the address that clients connect
to, or says what the server still needs. The port runs from 0 to 65535,
and its default is 7777. Port 0 makes the system choose a free port
when the server starts, and the line under the switch says so until the
server runs.

The switch can be turned on only when an access token exists. The group
:guilabel:`MCP Access Tokens` lists the tokens, each with its name and
its grant, and :guilabel:`Add Token…` creates one. The dialog
:guilabel:`Add Access Token` asks for a name and a grant. The grant
decides what a client may do.

:guilabel:`Read Only`
   The client reads the project and changes nothing.

:guilabel:`Read & Control`
   The client reads the project and controls the playback, the live
   parameters and saving. It cannot edit the content of the project.

:guilabel:`Full Access`
   The client reads, controls and edits the project. Every edit can be
   undone.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The dialog Access Token Created: (1) the server address, (2) the
   secret, (3) the button Copy, (4) the button Done

The dialog :guilabel:`Access Token Created` then shows the address of
the server and the secret of the token. The secret is shown once, and
Zrythm stores only its hash. A lost secret cannot be read again: the
token has to be removed with :guilabel:`Remove` and added anew. The
rows of the tokens are not part of the search.

When the environment variable ``ZRYTHM_MCP_TOKEN`` is set, the page
shows a notice, the server uses the tokens of the variable for that
session, and the controls of the page are disabled.

Advanced
--------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The page Advanced with the confirmation Reset Preferences? open:
   (1) the group Diagnostics with Show Cache Activity, (2) the group
   Maintenance with the button Reset All Preferences…, (3) the
   confirmation with the buttons Cancel and Reset

The group :guilabel:`Diagnostics` holds :guilabel:`Show Cache
Activity`, which is off by default. With it on, the status bar counts
the playback cache requests that are pending and complete, the timeline
marks the cache activity on the tracks, and the ruler shows a summary
bar at its bottom edge. The group :guilabel:`Maintenance` holds the
reset. :guilabel:`Reset All Preferences…` opens the confirmation
:guilabel:`Reset Preferences?`, and :guilabel:`Reset` restores every
setting of this dialog to its default: the theme, the accent color, the
language, the transport switches, the cursor pinning, the undo length,
the plugin editor switch, the cache activity, the plugin search paths
and the MCP settings. Projects, the list of recent projects, the layout
of the panels and the folder for new projects stay as they are.

Zrythm User Path
----------------

Zrythm stores its data in a user folder, which the Preferences dialog
has no control for. By default it is the place where the operating
system keeps the data of an application, in a subfolder for Zrythm:
under :file:`~/.local/share` on GNU/Linux, under
:file:`C:\\Users\\<user>\\AppData\\Roaming` on Windows and under
:file:`~/Library/Application Support` on macOS. The data folder holds
the file :file:`device_setup.xml` with the audio and MIDI devices, the
folder :file:`templates` with the project templates of the user, the
folder :file:`chord-presets`, the file
:file:`plugin-collections.json` and the folder :file:`themes/icons`
with icon themes of the user. A second folder, the cache folder, lies
under :file:`~/.cache` on GNU/Linux, under
:file:`C:\\Users\\<user>\\AppData\\Local` on Windows and under
:file:`~/Library/Caches` on macOS. It holds the plugin catalog
:file:`known_plugins.json` and the log files.

The option ``--user-data-dir`` on the command line puts all of it into
one folder of its own (:ref:`command-line`). Zrythm then creates the
folders :file:`data` and :file:`cache` in that folder and stores the
settings of the Preferences dialog in the file :file:`settings.ini`
there. Without the option, they are stored in the settings of the
operating system, in the file
:file:`~/.config/Zrythm.org/Zrythm.conf` on GNU/Linux.
