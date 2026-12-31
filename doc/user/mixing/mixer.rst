.. SPDX-FileCopyrightText: © 2020, 2022, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _mixing-overview:
.. _mixer:

Mixer
=====

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Mixer with six strips and the master strip: (1) the tab of the
   bottom panel, (2) the strips, (3) the master strip at the right, (4)
   the scroll bar

The Mixer is a tab of the bottom panel (:ref:`panels`). The entry
:guilabel:`Mixer` of the submenu :guilabel:`Panels` in the View menu
shows it, and the toolbar button with the tooltip :guilabel:`Toggle
Bottom Panel` shows or hides the panel (:ref:`main-toolbar`). No
keyboard shortcut exists for it.

The Mixer shows one strip for each track that has a channel and is
visible in the tracklist (:ref:`tracklist`). That is every type of
track except the :ref:`folder track <folder-track>` and the
:ref:`Marker track <marker-track>`. The strips stand in the order of
the tracklist and scroll sideways; the strip of the :ref:`Master track
<master-track>` stands apart at the right and stays in place while the
others scroll. A hidden track has no strip, and a track inside a
collapsed folder has none.

The Strip from Top to Bottom
----------------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   One strip, enlarged: (1) the color bar and the name, (2) the section
   MIDI FX, (3) the section Inserts, (4) the section Sends, (5) the
   balance, (6) the fader with its scale and the meters, (7) the
   readouts, (8) the buttons, (9) the route control

Every strip has the same build. At the top stand the color bar of the
track, its icon and its name; the name is dimmed while the track is
muted. Under them come three sections that hold plugins and sends:
:guilabel:`MIDI FX` on tracks with a MIDI output, which are
:ref:`MIDI <midi-track>`, :ref:`MIDI FX <midi-fx-track>`,
:ref:`MIDI group <midi-group-track>` and :ref:`Chord <chord-track>`
tracks, then :guilabel:`Inserts`, then :guilabel:`Sends`
(:ref:`track-sends`). The MIDI effects of an :ref:`instrument track
<instrument-track>` are in the Track Inspector only, and the strip has
no section for the instrument at all. The section :guilabel:`Sends` is
hidden on the master strip.

A click on the header of one of these sections folds it, and the fold
applies to every strip at once, so the sections stay aligned. The
sections hold the same slot lists as the inspector
(:ref:`plugin-browser`): a click on a slot shows the plugin in the
:ref:`Plugin Inspector <plugin-inspector-page>`, a double click opens
its window, and plugins are dragged from the Plugin Browser onto a slot
or onto the footer of a list. An empty list shows the text
:guilabel:`Drop or Paste Plugins Here`, or the button
:guilabel:`Paste Plugins` when the clipboard holds plugins; a list
with plugins ends with an empty slot marked with a plus, and while a
plugin is dragged over a footer, it reads :guilabel:`Drop plugins
here`. Nothing else in the Mixer accepts a drop.

Under the sections come the controls of the channel, which the Track
Inspector shows in its section :guilabel:`Fader` as well
(:ref:`Fader <tracks/inspector-page:Fader>`): the balance, the fader
with its scale, the meters, the readouts and the buttons for mute,
solo, record, listen, mono, phase and monitoring. The scales in
decibels appear when the fader is at least 100 pixels tall. At the
bottom of the strip stands the route control, which sets the direct
output (:ref:`routing`); on the master strip it reads
:guilabel:`Prerouted`.

Selecting a Track
-----------------

A click on a strip selects its track, with :kbd:`Ctrl` and :kbd:`Shift`
as in the tracklist (:ref:`tracklist`). A right click on the background
or the header of a strip selects the track too and opens no menu of the
strip; the controls of the strip have their own menus, as in the Track
Inspector. The name of a strip is changed in the field
:guilabel:`Name` of the Track Inspector (:ref:`track-properties`).

Meters and Readouts
-------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The meters and readouts of a strip, enlarged: (1) the scale of the
   fader with the stop 0, (2) the two meters with the scale of the
   meter, (3) the peak marker, (4) the value of the fader, (5) the peak
   in the error color above 0 dBFS

The meters sit next to the fader and show what leaves it, after the
inserts and the fader (:ref:`signal-flow`). A strip with an audio
channel has two meters, one for the left and one for the right channel,
both with the scale of the stops 0, -6, -12, -24 and -48; the master
strip has the same meters in the K system with 22 segments. A strip with
a MIDI channel has one meter for the events. The bar of a meter falls
at 13.3 decibels per second. On an audio meter, a thin marker holds the
peak for 1.5 seconds before it falls at 5 decibels per second, and the
marker takes the error color when the peak is above 0 dBFS. The marker
of a MIDI meter jumps up with each event and falls with the bar.

The readouts under the meters show the value of the fader in decibels
and the highest peak since the last reset. The peak takes the error
color above 0 dBFS, and a click on the box resets it; its tooltip is
:guilabel:`Click to reset the peak reading`. A strip with a MIDI
channel has no peak box. While the gain of the fader follows an
automation, a thin marker at the fader shows the automated value
(:ref:`automation`).

The Master Strip
----------------

The master strip holds the :ref:`Master track <master-track>`: its
inserts, the balance, the fader, the readouts and the buttons for mute,
solo, listen, mono and phase. It has no section for MIDI effects and
none for sends, no record button and no monitoring button, and in place
of the route control it shows :guilabel:`Prerouted`. Its fader clips
the output at +6 dBFS (:ref:`signal-flow`).

.. not-available::

   Zrythm 1 reserved empty space at the end of the Mixer for dropping
   plugins or files. Zrythm 2 accepts plugins on the slots and on the
   footers of the lists only, and a file cannot be dropped into the
   Mixer yet. The manual of Zrythm 1 describes the space at
   https://manual.zrythm.org/en/stable/mixing/overview.html.
