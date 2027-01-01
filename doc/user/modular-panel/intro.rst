.. SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _modular-panel:

Modular Panel
=============

.. experimental::

   The Modular panel is experimental. Its controls and its project
   data can change, and some parts are unfinished.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Modular panel in the Tracks scope: (1) the scope tabs, (2) the
   Add Modulator button, (3) the zoom controls and Auto-arrange, (4) the
   track sidebar, (5) the canvas with nodes and connections, (6) the
   status line and the legend

The Modular panel shows the processing graph of the project as nodes
and connections. It is where the modulators of a track or of the
project are added and edited, and where connections are drawn between
ports. A modulator is a plugin with a CV output; its signal feeds the
parameters of other plugins or their CV inputs. Modulation is separate
from automation: automation changes a parameter over time along the
timeline (:ref:`automation`), and a modulator sends a control signal
into a parameter from its output.

Showing the Panel
-----------------

The Modular panel is a tab of the center panel, next to the
:guilabel:`Arrangement` tab, and its tab reads :guilabel:`Modular`. In
the default layout the Arrangement tab is active and the Modular tab
stands at the bottom of the center panel. To show the Modular panel,
click its tab, or check :guilabel:`Modular` in the
:menuselection:`View --> Panels` submenu. The panel is a normal dock
panel (:ref:`panels`): its tab can be dragged to another place, the
context menu of the tab holds :guilabel:`Close Panel` and
:guilabel:`Move to New Window`, and closing the panel hides it. No
keyboard shortcut shows the panel.

Interface
---------

The toolbar holds the scope tabs at the left, the :guilabel:`Add
Modulator` button and the controls of the view: :guilabel:`−`, the zoom
percentage, :guilabel:`+`, :guilabel:`Fit` and
:guilabel:`Auto-arrange`. The button :guilabel:`Add Modulator` opens the
menu of modulators (:ref:`modular-racks`). In the Tracks scope a sidebar
titled :guilabel:`Tracks` lists the tracks of the project, and a click
on a track selects it. The canvas fills the rest of the panel.

The status line under the canvas shows the scope title, the number of
nodes and the number of connections. The scope title is
:guilabel:`Global` in the Global scope and the name of the selected
track in the Tracks scope; an example of the line is :guilabel:`Global ·
4 nodes · 3 connections`. When an action has a message, such as a
refused connection, the message replaces the summary until it clears.
When the panel is wide enough, a legend at the right names
:guilabel:`Automatic (locked)` and :guilabel:`User connection`
(:ref:`modular-connections`).

Scopes
------

The scope tabs switch between the Tracks scope and the Global scope. The
Tracks scope shows the processors of the selected track: the Track
Processor node, one node for every plugin of the track, including the
modulators in its rack, and the Fader node. A track without processors,
such as a folder track, has no nodes of its own in this scope. The
modulators of the global rack appear in the Tracks scope as well, with
the type :guilabel:`Global` (:ref:`modular-racks`).

The Global scope shows the whole project: one collapsed node for every
track that has processors, one hardware node for :guilabel:`Audio input`,
one for each hardware MIDI input, one for :guilabel:`Monitor output`, and
the modulators of the global rack. A collapsed track node has the name
of the track, its input ports, and the output port of its channel,
labeled :guilabel:`Audio out` or :guilabel:`MIDI out`.

The track selection links the two scopes. Choosing a track in the
tracklist, in the :ref:`Mixer <mixer>` or in the :guilabel:`Tracks`
sidebar sets the track of the Tracks scope. In the Global scope the node
of that track, when it has one, is highlighted, and a click on a track
node selects the track.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Global scope: (1) a collapsed track node with its input ports,
   (2) the hardware nodes, (3) the modulators of the global rack, (4)
   the status line and the legend

Navigating the Canvas
---------------------

The canvas has a dot grid. Drag the empty canvas with the left or the
middle mouse button to move the view, and turn the mouse wheel to zoom
around the pointer. The zoom buttons change the zoom around the center
of the view, and the label between them shows the percentage.
:guilabel:`Fit` adjusts the view to show every node, and
:guilabel:`Auto-arrange` lays the nodes out from left to right along the
signal flow and then fits the view. The minimap at the bottom right of
the canvas shows the nodes and the visible part of the canvas; a click
or a drag in it moves the view there. It appears when the panel is
large enough.

A node is moved by its header. The positions of the nodes and the view
are saved with the project, and a node without a saved position gets a
place from the automatic layout. The scope, the linked track, the node
positions and the view of each track and of the Global scope are stored
with the project (:ref:`saving-projects`).

The :kbd:`F` key fits the content into the view, :kbd:`Esc` cancels a
pending connection and clears the selection, :kbd:`Delete` removes the
selected user connection, and :kbd:`Enter` or :kbd:`Space` activates a
focused port or connection. The Configuration chapter lists the
shortcuts (:doc:`/configuration/shortcuts`).

.. toctree::
   :maxdepth: 1

   racks-and-modulators
   connections
