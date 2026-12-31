.. SPDX-FileCopyrightText: © 2019-2022, 2024, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

Audio/MIDI Setup
================

Zrythm plays and records through the audio device that is chosen in the
device selector, and it receives MIDI from the MIDI inputs that are
switched on there. The selector is a window of its own with the
controls of the audio library that Zrythm uses, so its labels are in
English. The choice is saved in the file :file:`device_setup.xml` of
the :ref:`Zrythm user path <configuration/preferences:Zrythm User
Path>` when the window is closed, and it is restored at the next start.

Opening the Device Selector
---------------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The startup window with the menu of its gear button open: (1) the
   gear button, (2) the entry Device Selector

Three places open the device selector. In the project window, the entry
:menuselection:`Devices --> Audio/MIDI Setup` opens it (:ref:`menus`).
In the startup window, the gear button at the top right has the entry
:guilabel:`Device Selector`. In the Monitor Section, the button
:guilabel:`Device Settings` opens it (:ref:`monitor-section`).

The window is titled :guilabel:`Device Selector`, whatever opened it.
It stays on top of the other windows, and the close button of its title
bar closes it.

Choosing the Devices
--------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Device Selector window: (1) the list Output, (2) the button
   Test, (3) the list Input with its level meter, (4) the list Active
   output channels, (5) the list Active input channels, (6) the button
   Show advanced settings..., (7) the list Active MIDI inputs, (8) the
   list MIDI Output

:guilabel:`Output:` chooses the device that plays the sound, and the
button :guilabel:`Test` next to it plays a test tone through it.
:guilabel:`Input:` chooses the device that records, and the meter next
to it shows the level of the input. A backend that combines input and
output in one device, such as ASIO, shows a single list labelled
:guilabel:`Device:` and no input list or meter. Zrythm opens a device
with at most two input channels and two output channels. The lists
:guilabel:`Active output channels:` and :guilabel:`Active input
channels:` show the channels of the device as stereo pairs, and a click
switches a pair on or off.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Device Selector window with the advanced settings shown and one
   MIDI input switched on: (1) the button Hide advanced settings...,
   (2) the list Sample rate, (3) the list Audio buffer size, (4) the
   button Control Panel, (5) the button Reset Device, (6) the MIDI
   input with its check mark

The button :guilabel:`Show advanced settings...` uncovers the list
:guilabel:`Sample rate:`, the list :guilabel:`Audio buffer size:` and
the buttons :guilabel:`Control Panel` and :guilabel:`Reset Device`.
The sample rate is the number of samples that the device plays in a
second, and the buffer size is the number of samples that Zrythm
processes at once. A smaller buffer makes the sound react sooner and
gives the processor more work. :guilabel:`Control Panel` opens the
settings window of the device itself, and :guilabel:`Reset Device`
closes the device and opens it again. Both buttons appear only for a
device that has such a control panel.

:guilabel:`Active MIDI inputs:` lists the MIDI inputs of the system,
each with a check mark that switches it on. :guilabel:`MIDI Output:`
has no effect in Zrythm, which sends no MIDI to a device.

Every change is applied at once, and a device that cannot be opened
with the new settings brings up the message :guilabel:`Error when
trying to open audio device!` with the reason.

Audio Backends
--------------

The audio backend is the software layer between Zrythm and the sound
hardware. The list :guilabel:`Audio device type:` at the top of the
window chooses it, and it appears only when the system offers more than
one backend. GNU/Linux offers ALSA alone, and macOS CoreAudio alone.
Windows offers WASAPI in its shared, exclusive and shared low latency
modes, DirectSound, and ASIO when Zrythm was built with it.

Zrythm has no JACK backend and exposes no ports to JACK or PipeWire. On
GNU/Linux it reaches PipeWire through ALSA.

MIDI Inputs
-----------

A MIDI input is switched on in the list :guilabel:`Active MIDI inputs:`
of the device selector, and only a switched-on input can be used. Each
track that takes MIDI, an instrument track, a MIDI track or the Chord
track, then picks one of them in the section :guilabel:`MIDI Input` of
the Track Inspector, together with the channel it listens to
(:ref:`track-inputs`). The choice is saved with the project.

When the Device Changes
-----------------------

Each change of device, sample rate, buffer size or channels makes
Zrythm close the device, open it with the new settings and build its
audio processing again, so the playback stops for a moment. A change
of the audio backend takes a little longer, because Zrythm waits
before it opens the devices of the new backend. The status bar shows
the sample rate and the buffer size that are in use.

When the chosen device disappears, for example because it was
unplugged, Zrythm closes it and tries the saved setup and then the
default devices of the system. An error that the device reports while
Zrythm runs is written to the log file only, without a message on the
screen.

When No Device Is Available
---------------------------

At startup Zrythm opens the saved setup, or the default devices of the
system when there is none. When that fails, it tries the ALSA device
named :guilabel:`PipeWire Sound Server`, then that device without
input channels, and last the default devices without input channels.
When every attempt fails, a dialog shows :guilabel:`Audio Device
Initialization Failed` and the reason, and Zrythm starts without a
device. A project cannot be opened or created in that state: the
dialog :guilabel:`Project Loading Failed` says :guilabel:`No audio
device is open. Select an audio device in the device settings and try
again.`

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The dialog over the startup window: (1) the message Audio Device
   Initialization Failed, (2) the reason of the first attempt, (3) the
   reason of the last attempt

A device without input channels posts the warning :guilabel:`No Audio
Inputs`, which says that the playback works and the recording is
disabled. Zrythm posts it before its window opens, so no toast appears
and the message is kept in the notification history. When the pages of
the first start are finished with :guilabel:`Get Started` and no device
is open, the toast :guilabel:`No Audio Device` offers the button
:guilabel:`Open Device Selector`.

Running Without a Device
------------------------

The option ``--dummy`` on the command line starts Zrythm without any
audio or MIDI device (:ref:`command-line`). A dummy device takes its
place, with 48000 Hz, a buffer of 256 samples and two channels in each
direction, so that Zrythm runs on a machine without sound hardware.
The device selector is disabled in that mode, and so are the entries
that open it.

MIDI Bindings
-------------

.. not-available::

   In Zrythm 1, a control of a MIDI device was mapped to a fader or a
   knob with :guilabel:`MIDI learn`, and the mappings were listed in a
   :guilabel:`Bindings` tab, where they could be switched off and
   deleted. Zrythm 2 has no MIDI learn and no list of bindings. The
   entry :guilabel:`Bind MIDI CC` in the context menus of faders and
   knobs has no function yet. The manual of Zrythm 1 describes the
   bindings at
   https://manual.zrythm.org/en/stable/configuration/device-setup.html.
