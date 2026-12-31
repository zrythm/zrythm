.. SPDX-FileCopyrightText: © 2020, 2022, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _monitor-section:

Monitor Section
===============

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Monitor Section: (1) the group Output level with the Volume
   slider, the meters L and R and the buttons Mono, Dim and Mute, (2)
   the group Track states with the rows Solo, Mute and Listen and their
   Reset buttons, (3) the expander Advanced levels, (4) the button
   Device Settings

The Monitor Section is a panel of the right panel (:ref:`panels`). It
sets what the audio device plays. The output of the
:ref:`master track <master-track>` and the metronome feed the monitor
fader, the Monitor Section controls that fader, and the audio engine
copies the output of the fader to the first two outputs of the device
(:ref:`signal-flow`).

Output Level
------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The group Output level, enlarged: (1) the Volume slider, (2) the
   readout in decibels, (3) the reset button, (4) the meters L and R,
   (5) the buttons Mono, Dim and Mute

The group :guilabel:`Output level`, subtitled :guilabel:`Main monitor
volume`, holds the volume of the monitor. The slider
:guilabel:`Volume` sets it from silence to +6 decibels, with 0 decibels
as the default; the readout next to it shows the value in decibels, and
the button with the tooltip :guilabel:`Reset to unity` puts it back to
0 decibels. Under the slider, the meters :guilabel:`L` and
:guilabel:`R` show the level of the monitor output with digital peak
meters of 22 segments.

Three buttons stand under the meters. :guilabel:`Mono` averages the
left and the right channel. :guilabel:`Dim` lowers the output by the
level :guilabel:`Dim`. :guilabel:`Mute` lowers the output to the level
:guilabel:`Muted track`, which is silence by default.

Track States
------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The group Track states, enlarged: (1) the row Solo with its count
   and its Reset button, (2) the row Mute, (3) the row Listen

The group :guilabel:`Track states` counts the tracks that are soloed,
muted and listened, with the master track among them, as in
:guilabel:`1 track soloed` and :guilabel:`3 tracks muted`. The button
:guilabel:`Reset` of a row clears that state on every track at once,
as one undo step named Unsolo All Tracks, Unmute All Tracks or Unlisten
All Tracks. The mute, solo and listen buttons of the tracks themselves
are live settings, which the undo history leaves alone.

Advanced Levels
---------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The expander Advanced levels, opened: (1) the level Muted track, (2)
   the level Listen, (3) the level Dim, each with its slider and its
   readout in decibels

The expander :guilabel:`Advanced levels` is closed by default. It holds
three levels, each with a slider and a readout in decibels.

:guilabel:`Muted track`
   The level of the output while the button :guilabel:`Mute` of the
   Monitor Section is on. The subtitle reads :guilabel:`Applied while
   mute is active`; in the current build the level applies to that
   button only, and a muted track is silent.

:guilabel:`Listen`
   The level of a listened track, 0 decibels by default.

:guilabel:`Dim`
   The level of the output while :guilabel:`Dim` is on, and of the
   other tracks while a track is listened, -20 decibels by default.

The button :guilabel:`Device Settings` under the expander opens the
audio device selector, where the audio device and its channels are
chosen. It is disabled only when Zrythm runs with the dummy audio
engine.

Solo, Mute and Listen
---------------------

The three states act at different places. Solo silences every other
track except the master; several tracks can be soloed at once, and solo
does not override a mute of the same track. Mute silences the track,
and with it the sends after its fader and the track that receives its
direct output; a send before the fader still carries the signal
(:ref:`signal-flow`). The same holds for a track that solo silences.
Listen leaves the other tracks in the mix: it
lowers the whole monitor output by the level :guilabel:`Dim` and adds
the listened track at the level :guilabel:`Listen`. Several tracks can
be listened at once, the metronome is lowered with the rest, and a
track with a MIDI channel gets no audible effect yet. The
:guilabel:`Monitor` button of an audio track is a different control; it
sets when the live input is heard (:ref:`Monitoring the Input
<playback-and-recording/recording:Monitoring the Input>`).

The Monitor Section is saved with the settings of Zrythm, not with the
project, and its changes are live settings, which the undo history
leaves alone. The export of a project takes the output of the master
before the Monitor Section, so the monitor volume, mono, dim, mute and
listen are not in the exported file.

.. not-available::

   Zrythm 1 had controls in the Monitor Section that routed the output
   to one or more devices of JACK. Zrythm 2 sends the output to the
   first two outputs of the audio device only, and the button
   :guilabel:`Device Settings` opens the device selector instead. The
   manual of Zrythm 1 describes the controls at
   https://manual.zrythm.org/en/stable/routing/monitor-section.html.
