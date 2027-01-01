.. SPDX-FileCopyrightText: © 2019-2020, 2022, 2024, 2026, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _plugin-window:

Plugin Window
=============

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A plugin window with the interface of the plugin: (1) the title
   bar, (2) the header with the bypass button, the preset selector,
   the A/B button and the diagnostics button, (3) the interface of
   the plugin

A double click on a slot, :guilabel:`Show Plugin UI` in the menu of a
slot and :guilabel:`Show UI` in the Plugin Inspector open the window
of a plugin. A plugin that was just added opens its window by itself
when the switch :guilabel:`Open Plugin Editors On Instantiation` on
the page :guilabel:`Plugins` of the :ref:`preferences
<configuration/preferences:Preferences>` is on, which is the default;
the built-in modulators are excepted; their controls are in the
:ref:`Modular panel <modular-panel>`. Closing the window hides the
interface and keeps the plugin in the track.

Custom UIs
----------

A CLAP, VST3 or LV2 plugin that ships with its own interface shows it
in a window. Zrythm embeds the interface in a window of its own under
a header that belongs to Zrythm, and the title names the track, the
plugin and the format. Some CLAP and LV2 plugins open a window of
their own instead, which has no header of Zrythm. When the interface
cannot be embedded, a plugin that can open its own window shows that
window, and every other plugin gets the generic interface instead.

Generic UIs
-----------

Every other plugin gets a generic interface: a window with the same
header and a list of the parameters of the plugin, grouped as the
plugin groups them. A switch, a :guilabel:`Trigger` button or a
slider with its value stands next to the name of each parameter.
LADSPA and Audio Unit plugins and the built-in plugins always use
this interface.

The Header
----------

The header is the same in both kinds of window. The bypass button
switches the plugin off and on. The preset selector shows the current
preset. The :guilabel:`A/B` button switches between two states of the
plugin. The diagnostics button at the right shows the load and the
latency of the plugin, as in :guilabel:`Load: 12.5% · Latency: 512
samples (11.6 ms)`.

Presets
-------

The preset selector shows the name of the current preset between two
arrows that step through the list, and the name opens the preset
browser. The browser has a search field, a pane with the groups of
presets, and the list. Moving through the list loads each preset into
the plugin, so it can be heard before it is chosen. :guilabel:`OK`
and a double click keep the preset, and :guilabel:`Cancel` brings
back the preset that was loaded before. An asterisk after the name of
a preset marks a preset whose parameters were changed after it was
loaded.

Where the presets come from depends on the format. A VST3 plugin
offers the programs of its program list, an LV2 plugin the presets
that are published with it, grouped by bank, and a CLAP plugin the
presets that its preset discovery finds, grouped by location. Zrythm
does not save presets.

Saved with the Project
----------------------

The project keeps the state of every plugin, the preset that is
selected and whether its window was open, so a project opens with the
same plugin windows. The two states of the :guilabel:`A/B` button are
not saved. A plugin that is not installed on the system is kept in
the project and marked as failed.

Bridging
--------

.. not-available::

   Zrythm 1 ran plugins in a separate process by default and offered
   a menu entry for each plugin to choose how it is hosted. Zrythm 2
   hosts every plugin in its own process, and the choice is not
   available yet. Only the plugin scanner runs as a separate program
   (:ref:`scanning-plugins`). The manual of Zrythm 1 describes the
   options at
   https://manual.zrythm.org/en/stable/plugins-files/plugins/plugin-window.html.
