.. SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _signal-flow:

Signal Flow
===========

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The stages of a track from top to bottom, as a diagram: (1) the
   input, (2) the MIDI effects, (3) the instrument, (4) the inserts,
   (5) the sends before the fader branching off, (6) the fader, (7) the
   sends after the fader branching off, (8) the direct output

Every track with a channel passes its signal through the same stages in
the same order. Most of these stages have their controls in the
:ref:`Track Inspector <track-inspector>` and in the :ref:`Mixer
<mixer>`, and a control in one of them acts on the signal for both.

The signal begins at the input of the track, where the track gathers
what it plays: the clips of the track in the timeline and the live
input. The live input is the audio input of an audio track when
:guilabel:`Monitoring` lets it through, and the events of the chosen
MIDI input on a track with one (:ref:`track-inputs`). From there the
signal runs through the plugins of the channel, in the order of the
inspector: the MIDI effects first, then the instrument, then the
inserts (:ref:`plugin-browser`). A :ref:`send <track-sends>` with its
tap point before the fader takes its copy of the signal after the
inserts.

The fader comes last. On an audio channel, its gain, its balance, its
mono setting and its phase swap act on the signal (:ref:`Fader
<tracks/inspector-page:Fader>`), mute silences it, and solo silences the
other tracks (:ref:`monitor-section`). A send with its tap point after
the fader takes its copy at the output of the fader. What leaves the
fader is the output of the track.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The path from the tracks to the audio device, as a diagram: (1) two
   tracks routed to a group, (2) the group, (3) the master, (4) the
   metronome joining the output of the master, (5) the monitor fader of
   the Monitor Section, (6) the first two outputs of the audio device

The direct output of a track (:ref:`routing`) leads to the input of
another track, where the signal is summed with what the sends of other
tracks bring. An :ref:`audio group track <audio-group-track>` passes the
sum through its own inserts and fader, so its fader sets the level of
everything routed to it. The :ref:`Master track <master-track>` does
the same with what is routed to it, and its fader clips the signal at
+6 dBFS. The output of the master and the :ref:`metronome
<playback-and-recording/transport-controls:Metronome>` feed the monitor
fader, which the :ref:`Monitor Section <monitor-section>` controls. The
audio engine copies the two channels of the monitor fader to the first
two outputs of the audio device, and nothing else reaches the device.
The export of a project takes the output of the master, before the
Monitor Section.

MIDI Channels
-------------

A track with a MIDI channel, such as a :ref:`MIDI track <midi-track>`
or a :ref:`MIDI group track <midi-group-track>`, has the same stages
up to the fader, and its fader works on events: the gain scales the
velocity of the notes, and mute drops every event. The balance knob and
the Listen button have no effect on a MIDI channel yet.

Muted Tracks
------------

Mute and solo act in the fader, and the stages before it keep running.
The sends before the fader of a muted track, or of a track that the
solo of another track silences, still carry its signal to their
destinations. Its sends after the fader and its direct output receive
silence.
