.. SPDX-FileCopyrightText: © 2020, 2022, 2026, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _plugin-types:

Plugin Types
============

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Four rows of the Plugin Browser: (1) an instrument, (2) a MIDI
   effect, (3) an effect, (4) a modulator

Zrythm sorts every plugin into one of four types: instrument, effect,
MIDI effect and modulator. The type decides where the plugin can be
placed and which track it brings along when it is added to the
project. Every plugin has a format as well, which is the standard it
was built for (:ref:`scanning-plugins`).

How Zrythm Decides the Type
---------------------------

Each format reports a category for its plugins: CLAP from the feature
strings of the plugin, VST3 from its subcategory, LV2 from its class
and the built-in plugins from the list they are built from. A plugin
whose category is an instrument is an instrument, and a plugin with
any other category except MIDI is an effect.

A plugin without a category is sorted by its ports. A plugin with
audio input and audio output is an effect, and a plugin with MIDI
input, audio output and no audio input is an instrument.

Two types are decided by the ports alone, whatever the category says:
a plugin with at least one MIDI output is a MIDI effect, and a plugin
with at least one :term:`CV` output is a modulator. A plugin that
matches several types is placed by the first one in this order:
instrument, MIDI effect, modulator, effect.

The Types
---------

Instrument
  It turns MIDI into audio. It goes into the :guilabel:`Instrument`
  section of an :ref:`instrument track <instrument-track>`, which
  holds one instrument. Adding it to the project creates an instrument
  track.

Effect
  It processes audio. It goes into :guilabel:`Inserts` of any track
  with an audio channel. Adding it creates an :ref:`audio FX track
  <audio-fx-track>`.

MIDI effect
  It changes MIDI events. It goes into :guilabel:`MIDI FX` of a track
  whose channel takes MIDI: :ref:`MIDI <midi-track>`,
  :ref:`instrument <instrument-track>`, :ref:`MIDI FX
  <midi-fx-track>`, :ref:`MIDI group <midi-group-track>` and
  :ref:`Chord <chord-track>` tracks. Adding it creates a MIDI FX
  track.

Modulator
  It outputs a control signal for the parameters and CV inputs of other
  plugins. It goes into the modulator rack of a track or into the global
  rack, which the :ref:`Modular panel <modular-panel>` shows. Adding it
  creates no track.

A plugin has parameters and audio, MIDI and CV ports. The Plugin
Inspector shows the parameters of the selected plugin
(:ref:`plugin-inspector-page`), and the Modular panel shows the ports
and the connections between them.
