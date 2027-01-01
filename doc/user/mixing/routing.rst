.. SPDX-FileCopyrightText: © 2020, 2022, 2026, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _routing:

Routing
=======

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The bottom of three strips: (1) the route control of an audio track
   with the entry Master, (2) the route control of a MIDI track with
   the entry of an instrument track, (3) the label Prerouted on the
   master strip

The direct output of a track is the track whose input receives the
output of the track (:ref:`signal-flow`). It is set in the route
control at the bottom of the strip in the :ref:`Mixer <mixer>`. The
control is a combo box that lists the tracks the track can be routed
to, by name and in the order of the tracklist, and it shows the current
destination. The Track Inspector has no routing control
(:ref:`track-inspector`).

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The open route control of an audio track: (1) the audio group tracks
   and the Master in the list, (2) the tracks that the list leaves out

Which tracks the list holds depends on the signal the track puts out.
A track with an audio output, such as an :ref:`audio track
<audio-track>`, an :ref:`instrument track <instrument-track>` or an
:ref:`audio FX track <audio-fx-track>`, can be routed to the
:ref:`Master track <master-track>` or to an :ref:`audio group track
<audio-group-track>`. A track with a MIDI output, which is a
:ref:`MIDI track <midi-track>`, a :ref:`MIDI FX track <midi-fx-track>`,
a :ref:`MIDI group track <midi-group-track>` or the :ref:`Chord track
<chord-track>`, can be routed to an instrument track or to a MIDI group
track. Audio and MIDI cannot be routed to each other, and an audio FX
or a MIDI FX track is never a direct output; these tracks receive sends
(:ref:`track-sends`).

A track with an audio output is routed to the master when it is added.
A track with a MIDI output is added unrouted, and its route control
then shows no entry. Choosing an entry routes the track, and the entry
:guilabel:`Unroute` in the menu of a right click on the control removes
the route. Both changes are one undo step named Route Track, and a
change of the direct output leaves the sends of the track as they are.

Zrythm refuses some routes. A track cannot be routed to itself, and the
master track cannot be routed at all. A route that would close a loop,
such as a group routed to a track that feeds it, is refused as well.

Groups
------

An :ref:`audio group track <audio-group-track>` sums every track
routed to it, together with what the sends to it bring, and its inserts
and its fader act on the sum. The drum tracks of a project can all be
routed to one group named Drums, so that one fader sets their level and
one compressor sits on the group. A :ref:`MIDI group track
<midi-group-track>` sums the events of the tracks routed to it in the
same way; its MIDI effects process them, and its fader scales their
velocity. Audio groups can be nested: an audio group can be routed to
another audio group, and from there to the master.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Routing with a group and an FX track: (1) three drum tracks routed
   to the group Drums, (2) the group routed to the master, (3) a send
   from the group to an audio FX track with a reverb, (4) the audio FX
   track routed to the master

Zrythm calls a track that sums the direct outputs of other tracks a
group. A track that receives sends only, never a direct output, is
called an FX track; sends can also go to a group, to an instrument
track and to the master (:ref:`track-sends`). Some other digital audio
workstations call a group a bus.

FX Tracks and Sends
-------------------

An :ref:`audio FX track <audio-fx-track>` receives its signal through
:ref:`channel sends <track-sends>` and runs its inserts on it. A send
and a direct route arrive at the same input of the destination track,
where they are summed. A send cannot go to a :ref:`folder track
<folder-track>`, and a send that would close a signal loop, for example
from a group back to a track routed to that group, is refused when its
destination is chosen. A :ref:`MIDI FX track <midi-fx-track>` receives
MIDI events through sends, and its MIDI effects process them.
Sidechaining works through sends too: a track sends its signal to the
sidechain input of a plugin on another track (:ref:`track-sends`).

Folder Tracks
-------------

A :ref:`folder track <folder-track>` carries no signal and has no
strip. It brings order into the tracklist only: moving a track into a
folder changes nothing in its routing.

Deleting a Track
----------------

Deleting a track removes the routes that lead to it and the sends that
point at it, in the same undo step as the deletion. Undo restores them.

Direct Connections
------------------

Zrythm makes direct connections between ports in the :ref:`Modular
panel <modular-panel>`, which draws the processing graph as nodes and
cables. That chapter describes the connections; this chapter covers the
routing of tracks.
