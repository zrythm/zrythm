.. SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _modular-connections:

Connections
===========

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A CV connection into a parameter: (1) the :guilabel:`CV Out` port of
   an LFO, (2) the solid cable, (3) the parameter chooser, (4) the
   parameter slot with its amount knob

The canvas draws the connections of the processing graph as cables.
Zrythm builds some connections from the project itself, such as the
chain from the Track Processor through the plugins of a track to the
Fader. These automatic connections are dashed and grey. Connections made
by hand are solid and take the color of their signal: green for audio,
blue for MIDI, yellow for CV, and the accent color for a parameter. When
the panel is wide enough, the legend at the right of the status line
shows a dashed sample line for :guilabel:`Automatic (locked)` and a
solid sample line for :guilabel:`User connection`.

Creating a Connection
---------------------

To connect two ports, drag from one port to the other, or click one port
and then click the other. The connection goes from an output port to an
input port of the same signal type, on another node. A parameter slot
takes only CV. The panel refuses a connection in the same direction,
between different signal types, between ports of the same node, and a
connection that would close a loop; the status line shows the reason. A
connection that already exists is not made again. While a connection is
pending, the ports that accept the signal are highlighted, and a click
on the empty canvas or :kbd:`Esc` cancels it.

To modulate a parameter, drag a CV output onto the node that owns the
parameter and choose the parameter from the list that opens. On a
collapsed track node in the Global scope, the processor name stands in
front of the parameter name in the list. Dropping the output on the
:guilabel:`Parameter…` row that appears on the node opens the same list.
To add another source to a parameter that already has a connection, drop
the CV output on its parameter slot. A parameter with no connection has
no slot on its node.

Modulation Amount
-----------------

Each connection into a parameter has an amount knob in the parameter's
slot. The knob goes from -100 percent to 100 percent, and a new
connection starts at 100 percent. The amount scales the signal from the
source and adds it to the value of the parameter; a negative amount
inverts the modulation. A slot with more than one source shows one knob
for each source. A tooltip on the knob names the source and shows the
amount, and the cable of the source is highlighted while the pointer is
on the knob. A locked connection disables its knob.

Creating a connection, changing an amount and removing a connection are
undo steps.

Removing a Connection
---------------------

To remove a connection, click its cable to select it and press
:kbd:`Delete`, or right-click the cable and choose :guilabel:`Disconnect`.
The :guilabel:`×` button that appears on the cable on hover does the
same. Automatic connections cannot be removed, and a connection that is
locked cannot be removed either; the status line says why. Undo
restores a removed connection.

When the last connection into a parameter is removed, the parameter slot
disappears from the node and the parameter stops taking modulation.

Automatic and Locked Connections
--------------------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Automatic and user connections: (1) a dashed automatic connection,
   (2) a solid user connection, (3) a selected connection with its
   :guilabel:`×` button, (4) the legend

Automatic connections show the routing that Zrythm builds from the
project, and they change with it. A click on an automatic connection
selects it and the status line reads :guilabel:`Automatic serial routing
is read-only.`.

A connection in a project can be locked. A locked connection is drawn
solid in its signal color, and a padlock appears on it when it is
selected or hovered. It cannot be removed; the status line reads
:guilabel:`This connection is locked and cannot be removed.`.

Limitations
-----------

The panel has no control to enable or disable a connection. Only
connections into a parameter have amount knobs, so the strength of an
audio connection cannot be set in the panel. No keyboard shortcut opens
the Modular panel or adds a modulator.
