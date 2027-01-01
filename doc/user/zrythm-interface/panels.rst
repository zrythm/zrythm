.. SPDX-FileCopyrightText: © 2026, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _panels:

Panels and Layout
=================

Everything in the project window except the menu bar, the toolbar and the
status bar is a panel, and every panel has a tab. The panels are grouped
in areas of the window, and since they can be moved freely, the layout
that comes up at the start is only the default.

.. figure:: /_static/img/interface-default-layout.png
   :align: center

   The default layout: (1) the tabs of the left panel, which show icons
   only; (2) the tabs of the center, below the content; (3) the tabs of
   the bottom panel, below the content; (4) the tabs of the right panel,
   which show icons only

In the default layout, the left panel (1) holds the Track Inspector and
the Plugin Inspector, the right panel (4) the Plugin Browser, the File
Browser and the Monitor Section, and the bottom panel (3) the Editor, the
Mixer and the Chord Pad. The center (2) holds the Arrangement panel and
the Modular panel. The tabs of the left and the right panel show icons
only; their tooltips give the names.

.. list-table:: The panels
   :header-rows: 1
   :widths: 22 48 30

   * - Panel
     - Shows
     - Described in
   * - Track Inspector
     - The settings of the selected track
     - :doc:`/tracks/inspector-page`
   * - Plugin Inspector
     - The parameters of the selected plugin
     - :doc:`/plugins-files/plugins/inspector-page`
   * - Plugin Browser
     - The plugins that Zrythm found on the system
     - :doc:`/plugins-files/plugins/plugin-browser`
   * - File Browser
     - The files and folders of the system
     - :doc:`/plugins-files/audio-midi-files/file-browser`
   * - Monitor Section
     - The volume, the mono, the dim and the mute controls of the monitor
       outputs
     - :doc:`/mixing/monitor-section`
   * - Editor
     - The editor of the selected clip, for example the piano roll
     - :doc:`/editing/intro`
   * - Mixer
     - A channel strip for each track with a channel, and one for the
       master
     - :doc:`/mixing/mixer`
   * - Chord Pad
     - Pads that play chords
     - :doc:`/chords-and-scales/chord-pad`
   * - Arrangement
     - The tracklist, the clip launcher and the timeline
     - :doc:`/tracks/tracklist`, :doc:`/clip-launcher/intro` and
       :doc:`/editing/timeline`
   * - Modular
     - The modulators and the routing graph
     - :doc:`/modular-panel/intro`

Showing and Hiding
------------------

.. figure:: /_static/img/interface-view-menu-panels.png
   :align: center

   The View menu with its Panels submenu open

The View menu controls what the window shows. The entries
:menuselection:`View --> Left Panel`, :menuselection:`View --> Bottom
Panel` and :menuselection:`View --> Right Panel` show or hide a whole
area, and so do the three toggle buttons at the right end of the
toolbar; Zrythm remembers these choices. :menuselection:`View --> Panels`
lists every panel with a check mark, so that each one can be shown or
hidden on its own.

.. figure:: /_static/img/interface-panel-tab-menu.png
   :align: center

   The context menu of a panel tab

To close a panel, right-click its tab and choose :guilabel:`Close
Panel`. A closed panel does not have to be opened again by hand: when a
panel is needed it appears on its own, so clicking a plugin in the Mixer
brings up the Plugin Inspector, together with the left panel if that had
been hidden.

Moving Panels
-------------

.. figure:: /_static/img/interface-panel-drag.png
   :align: center

   A panel dragged over the Mixer panel: the highlighted outline shows
   that it will be added as a tab

To move a panel, drag its tab. Where it is dropped decides what happens:
in the middle of another panel, it becomes a new tab there; near an edge
of another panel, it is placed beside it and splits the area; on the
empty area at the top of the window, it takes that area for itself. A
highlighted outline shows where the panel will land before the mouse
button is released.

Floating Windows
----------------

.. figure:: /_static/img/interface-floating-window.png
   :align: center

   A panel in a window of its own, with Return to Dock in the toolbar of
   that window

To have a panel in a separate window, for example on a second screen,
drag its tab onto :guilabel:`Drop to Detach}`, which appears at the top
center of the window during a drag. The context menu of the tab has the
same function as :guilabel:`Move to New Window`. The toolbar of the new
window has :guilabel:`Return to Dock`, which puts the panel back where
it came from, and closing the window does the same.

Saving the Layout
-----------------

To keep an arrangement, choose :menuselection:`View --> Save Layout`.
Zrythm then stores the positions and the sizes of the panels, the
floating windows and the hidden panels, and restores them at the next
start; changes made afterwards last only until the window closes.
:menuselection:`View --> Reset Layout` puts everything back where it is
by default.
