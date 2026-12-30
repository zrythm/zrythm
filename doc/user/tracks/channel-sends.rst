.. SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _track-sends:

Channel Sends
=============

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Sends section with two sends: (1) Add a send, (2) the dot that
   switches a send on or off, (3) the amount bar with the name of the
   destination, (4) the chip for the tap point, (5) the button that
   removes the send

A send feeds a copy of the signal of a track to another destination,
while the original signal goes on to the output of the track. The usual
destinations are an :ref:`audio FX track <audio-fx-track>` with an effect
such as a reverb, which several tracks then share, or a sidechain input
of a plugin, which makes the effect react to the signal of the sending
track. Every track with a channel has sends, except the :ref:`Master
track <master-track>`.

The sends of a track are in the section :guilabel:`Sends` of the
:ref:`Track Inspector <track-inspector>` and in its strip in the
:ref:`Mixer <mixer>`, and both show the same controls. The button
:guilabel:`Add a send` in the header of the section adds a send, and
there is room for any number of sends. In the mixer strip, the same
button has the tooltip :guilabel:`Add a post-fader send to this
channel`.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Sends section in the strip of the Mixer, with the same rows and
   controls as in the Track Inspector

Each send is one row. The dot at its left shows the color of the
destination while the send is on and stays hollow while it is off. A
click on the dot switches the send, and its tooltip is :guilabel:`Send
enabled`. The bar next to the dot shows the amount: it is filled from
the left in the color of the destination and carries the name of the
destination. It is dragged sideways, or turned with the mouse wheel, to
change the amount, and the value in decibels appears on it while it is
dragged. A tap on the bar without dragging opens the menu of the
destinations. The chip with the fader icon sets where the send taps the
signal, and its tooltip is :guilabel:`Fader tap point (lit = post-fader)`. The cross at the
right end of the row removes the send, and its tooltip is
:guilabel:`Remove this send`.

Choosing a Destination
----------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The destination menu of a send: (1) Reset, (2) None, (3) a track that
   can receive the send, (4) the sidechain input of a plugin on the
   track above it

The menu of the amount bar starts with :guilabel:`Reset`, which puts the
amount back to its default, and with :guilabel:`None`, which clears the
destination. Under them, it lists every track that can receive a send:
:ref:`audio group <audio-group-track>`, :ref:`MIDI group
<midi-group-track>`, :ref:`instrument <instrument-track>`, :ref:`audio
FX <audio-fx-track>` and :ref:`MIDI FX <midi-fx-track>` tracks, and the
Master track, limited to those that carry the same kind of signal, audio
or MIDI. Each of these tracks is followed by the sidechain inputs of
the plugins on it, in the form :guilabel:`Compressor (sidechain) —
Drums`, with the name of the plugin and the name of the track it is on.
A track cannot
send to itself or to its own plugins, and the Master track sends to
nothing.

Pre-Fader and Post-Fader
------------------------

A send taps the signal either before or after the fader of its track. A
send after the fader follows the fader, so pulling the fader down also
lowers what the destination receives. A send before the fader keeps its
level while the fader moves. A new send is a send after the fader, and
the chip with the fader icon switches between the two: it is lit for a
send after the fader and dim for a send before it.

Undo
----

Adding and removing a send, its destination, its tap point and the dot
that switches it on or off are undo steps. The amount is one undo step
per drag.
