.. SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _plugin-slots:

Plugin Slots
============

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A list of plugins in the Track Inspector: (1) the activate button
   of a slot, (2) the name of the plugin, (3) the empty slot at the
   end of the list

The plugins of a track stand in slot lists: :guilabel:`MIDI FX`,
:guilabel:`Instrument` and :guilabel:`Inserts` in the Track Inspector
(:ref:`tracks/inspector-page:MIDI FX, Instrument and Inserts`), and
:guilabel:`MIDI FX` and :guilabel:`Inserts` in the strip of the Mixer
(:ref:`mixer`). The signal passes through the plugins of a list in
the order of the slots, so the order matters.

The Slot
--------

A slot shows the name of its plugin and a round button that activates
or bypasses it. A bypassed plugin is dimmed, and a plugin that failed
to load shows an exclamation mark before its name in the error color.

A click on a slot selects the plugin and shows it in the
:ref:`Plugin Inspector <plugin-inspector-page>`. In the Mixer the
click also brings that tab to the front, and in the Track Inspector it
does not. A double click opens or closes the window of the plugin
(:ref:`plugin-window`). A right click opens the menu of the slot.

The Menu of a Slot
------------------

:guilabel:`Cut Plugin` and :guilabel:`Copy Plugin` put the plugin on
the clipboard, :guilabel:`Paste` inserts the plugins of the clipboard
at the slot, and :guilabel:`Duplicate Plugin` adds a copy of the
plugin to the list. :guilabel:`Remove Plugin` takes the plugin out of
the track. :guilabel:`Show Plugin UI` opens the window of the plugin,
and :guilabel:`Properties` shows the plugin in the Plugin Inspector.

Several plugins can be selected with :kbd:`Ctrl` and :kbd:`Shift`.
:guilabel:`Cut Plugin`, :guilabel:`Copy Plugin`, :guilabel:`Duplicate
Plugin` and :guilabel:`Remove Plugin` then act on all of them and
name the number, as in :guilabel:`Remove 2 Plugins`. :guilabel:`Paste`
inserts the plugins of the clipboard at the clicked slot, and
:guilabel:`Show Plugin UI` and :guilabel:`Properties` act on the
clicked plugin.

Reordering and Moving
---------------------

A plugin is moved by dragging its slot. Dropping it on another slot
of the same list puts it at that position, and dropping it on the
footer of a list appends it to that list, which may belong to another
track. A list shows an insert indicator where a dragged plugin will
land. A move into a list of another kind is refused, and so is a
second instrument in an :guilabel:`Instrument` list.

Adding and Removing
-------------------

Plugins are added by dragging them from the Plugin Browser or by
pasting them. An empty list reads :guilabel:`Drop or Paste Plugins
Here`, or shows the button :guilabel:`Paste Plugins` when the
clipboard holds plugins. A list with plugins ends with an empty slot
marked with a plus, and its footer reads :guilabel:`Drop plugins
here` while a plugin is dragged over it. The menu of a slot has no
entry for picking a new plugin.
