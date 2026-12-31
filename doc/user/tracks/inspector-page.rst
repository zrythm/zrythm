.. SPDX-FileCopyrightText: © 2019-2022, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _track-inspector:

Track Inspector
===============

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Track Inspector of an instrument track: (1) Track Properties,
   (2) MIDI Input, (3) MIDI FX, (4) Instrument, (5) Inserts, (6) Sends,
   (7) Fader

The Track Inspector sits in the left panel and shows the selected track.
When the selection becomes empty, it keeps showing the track that was
selected last. It is a column of sections that can be folded by their
headers, and which sections a track has depends on
its type. A click on a plugin slot shows that plugin in the
:ref:`Plugin Inspector <plugin-inspector-page>`, where its parameters
are.

.. list-table:: The sections of the Track Inspector by track type
   :header-rows: 1
   :widths: 26 10 10 10 8 11 8 7 7

   * - Track type
     - Track Properties
     - Device Input
     - MIDI Input
     - MIDI FX
     - Instrument
     - Inserts
     - Sends
     - Fader
   * - Instrument
     - yes
     -
     - yes
     - yes
     - yes
     - yes
     - yes
     - yes
   * - Audio
     - yes
     - yes
     -
     -
     -
     - yes
     - yes
     - yes
   * - MIDI
     - yes
     -
     - yes
     - yes
     -
     - yes
     - yes
     - yes
   * - Chord
     - yes
     -
     - yes
     -
     -
     - yes
     - yes
     - yes
   * - Audio FX, Audio Group, MIDI FX, MIDI Group
     - yes
     -
     -
     -
     -
     - yes
     - yes
     - yes
   * - Master
     - yes
     -
     -
     -
     -
     - yes
     -
     - yes
   * - Folder, Marker
     - yes
     -
     -
     -
     -
     -
     -
     -

.. _track-properties:

Track Properties
----------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Track Properties section of an audio track: (1) Name, (2) Color,
   (3) Notes, (4) Timebase

Every track has this section. The field :guilabel:`Name` is edited with
a double click. :kbd:`Enter` applies the new name, :kbd:`Esc` puts the
old one back, and a click elsewhere discards the edit.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The color picker under the field Color: (1) the default color cell,
   marked by a slash, (2) the colors of the track types, (3) the custom
   color cell with its grid of colors

The field :guilabel:`Color` shows the color of the track as a swatch. A
click opens a picker with a cell marked by a slash for the default
color, the colors of the track types, and a cell with a grid of colors
that opens the color dialog of the system. Choosing the color of the
track's own type, or the slash cell, returns the track to that color.
The field :guilabel:`Notes` takes a note over several lines and stores
it when the field is left.

Audio tracks have the field :guilabel:`Timebase` in addition, with the
choices :guilabel:`Musical` and :guilabel:`Absolute`. With
:guilabel:`Musical`, the clips of the track keep their bar position when
the tempo changes. With :guilabel:`Absolute`, they keep their position
in time. Renaming, coloring and the note are each one undo step.

Direct Out
~~~~~~~~~~

.. not-available::

   The inspector of Zrythm 1 had the field Direct Out, which set the
   track that this track routes to. The Track Inspector of Zrythm 2 has
   no routing control yet. The direct output is set in the strip of the
   track in the Mixer, which :ref:`mixing` describes. The manual of
   Zrythm 1 describes the field at
   https://manual.zrythm.org/en/stable/tracks/inspector-page.html.

.. _track-inputs:

Inputs
------

The inputs of a track are chosen in two sections of the inspector. The
choices are not undo steps.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The MIDI Input section: (1) Device, (2) Channel

The section :guilabel:`MIDI Input` stands on instrument, MIDI and chord
tracks. The combo box :guilabel:`Device` lists the MIDI inputs of the
system, with :guilabel:`None` at the top. The combo box
:guilabel:`Channel` takes :guilabel:`All` or one of the sixteen MIDI
channels.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Device Input section of an audio track: (1) Audio Input, (2)
   Monitoring

The section :guilabel:`Device Input` stands on audio tracks. The combo
box :guilabel:`Audio Input` lists the inputs of the audio device as mono
inputs and stereo pairs, with :guilabel:`None` at the top. The combo box
:guilabel:`Monitoring` sets when the input is heard through the track:
:guilabel:`Off` never, :guilabel:`On` always, and :guilabel:`Auto` while
the track is armed for recording.

.. not-available::

   The audio inputs of Zrythm 1 had a switch that fed the left input to
   both channels and a knob for the gain of the input. The Device Input
   section of Zrythm 2 has neither yet. The manual of Zrythm 1
   describes them at
   https://manual.zrythm.org/en/stable/tracks/inspector-page.html.

MIDI FX, Instrument and Inserts
-------------------------------

The sections :guilabel:`MIDI FX`, :guilabel:`Instrument` and
:guilabel:`Inserts` list the plugins of the track in the order in which
the signal passes through them: the MIDI effects first, then the
instrument, then the audio effects. The table above shows which of them
a track has. A click on a slot shows the plugin in the :ref:`Plugin
Inspector <plugin-inspector-page>`, which is the other tab of the left
panel and has to be clicked to be seen; a click on a slot in the
Mixer brings that tab to the front (:ref:`plugin-slots`). Its switch
:guilabel:`Show UI` opens the window of the plugin. Plugins are placed
in the slots from the :ref:`Plugin Browser <plugin-browser>`.

Sends
-----

The section :guilabel:`Sends` is shared with the mixer strip and has a
page of its own: :ref:`track-sends`.

Fader
-----

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Fader section: (1) the balance knob between L and R, (2) the
   buttons for mute, solo, record and listen, (3) the buttons for mono,
   phase, monitor and channel settings, (4) the fader with its scale,
   (5) the readouts with the peak, (6) the meters

The section :guilabel:`Fader` holds the controls of the channel of the
track. The knob between the labels :guilabel:`L` and :guilabel:`R` sets
the balance. It reads :guilabel:`C` in the middle, and otherwise the
side and the amount, as in :guilabel:`L40`. The fader sets the volume
from :guilabel:`+6` decibels down to silence, with :guilabel:`0` marked
in the accent color, and the readout next to it shows the value in
decibels. The meters show the level of the left and the right channel,
and a small box holds the peak. The peak takes the error color above 0
dBFS, and a click on the box resets it.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The readouts of the Fader section, enlarged: the value in decibels
   and the peak in the error color above 0 dBFS

The row of buttons under the knob holds :guilabel:`M` (mute),
:guilabel:`S` (solo) and :guilabel:`L` (listen), and on the tracks that
can record :guilabel:`●` (record).
Listen dims the other tracks instead of muting them, which the
:ref:`Monitor Section <mixing/monitor-section:Monitor Section>`
describes. The second row holds a button for mono
compatibility and a button that swaps the phase, both on tracks with an
audio channel, and on audio tracks the monitor button, which steps
through Off, On and Auto with each click. The button
:guilabel:`Channel settings` has no function yet.

The fader and the balance are changed by dragging them. The movement is
reduced to a tenth with :kbd:`Shift` held, and the mouse wheel moves the
value by 5 % of its range per notch, or by 1 % with :kbd:`Ctrl` held. A
double click puts a control back to its default, and a right click opens
a menu with the entry :guilabel:`Reset`. The entry :guilabel:`Bind MIDI
CC` of that menu has no function in the inspector yet.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The menu of a right click on the fader, with the entries Reset and
   Bind MIDI CC

A drag on the fader, on the balance or on a send is one undo step. Mute,
solo, record, listen, mono, phase and the monitor button are live
settings, which the undo history leaves alone. The path of the signal
through a track is shown in the chapter :ref:`mixing`.
