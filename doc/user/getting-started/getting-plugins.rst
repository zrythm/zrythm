.. SPDX-FileCopyrightText: © 2019-2020, 2024, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _getting-plugins:

Getting Plugins, Instruments and Samples
========================================

Zrythm hosts plugins in the CLAP, VST3 and LV2 formats, in the LADSPA
format on GNU/Linux and in the Audio Unit format on macOS, and it comes
with built-in plugins. Plugins of these formats are installed with the
usual tools of the system or from the download of the plugin, and
Zrythm finds them with the plugin scan (:ref:`scanning-plugins`).

Plugins
-------

The built-in plugins are compiled into Zrythm. They cover effects, the
instrument Triple Synth and modulators; :ref:`scanning-plugins` lists
them. Zrythm scans the default plugin folders and the folders added on
the page Plugins of the :ref:`preferences` at every start. The pages
:ref:`scanning-plugins` and :ref:`plugin-browser` describe the folders,
the scan and how a plugin is added to a track.

The installed plugin must be in one of the supported formats. VST2 and
DSSI plugins are not supported.

Many plugins are available as free software. The projects below are
examples. A project can change the formats of a release, so check the
format of a download before installing it.

The `OpenAudio <https://github.com/webprofusion/OpenAudio>`_ collection
indexes free audio plugins.

On Debian-based distributions such as Ubuntu and Linux Mint, the
`KXStudio repositories <https://kx.studio/>`_ offer many plugins
through apt. On Arch Linux, the `pro-audio group`_ collects plugins in
the repositories.

.. _pro-audio group: https://archlinux.org/groups/x86_64/pro-audio/

Recommended Plugin Bundles
~~~~~~~~~~~~~~~~~~~~~~~~~~

`DISTRHO Ports`_ provides a variety of synths and effects.

`ZAM Plugins <https://github.com/zamaudio/zam-plugins>`_ is an effects
pack with plugins for delay, reverb, compression, EQ and saturation.

The `LSP Project <https://lsp-plug.in/>`_ has a wide variety of effect
plugins.

`X42 Plugins <http://x42-plugins.com/x42/>`_ is a collection of audio
effect and meter plugins, with MIDI tools as well.

Synths
~~~~~~

`Helm <https://tytel.org/helm/>`_ is a subtractive synthesizer with a
simple interface.

Vitalium from `DISTRHO Ports`_ is a wavetable synthesizer.

`Surge <https://surge-synth-team.org/surge-xt/>`_ is a subtractive hybrid
synthesizer with a unique interface.

`Dexed <http://asb2m10.github.io/dexed/>`_ is an FM synthesizer closely
modeled on the Yamaha DX7.

`ZynFusion <https://zynaddsubfx.sourceforge.io/zyn-fusion.html>`_ is an
additive and subtractive synthesizer that can produce a wide variety of
sounds.

Percussion Generators
~~~~~~~~~~~~~~~~~~~~~

`GeonKick <https://gitlab.com/iurie-sw/geonkick>`_ is a kick drum
synthesizer that also synthesizes other percussion.

Presets
-------

The presets of a plugin are chosen in its plugin window, from the preset
list of the plugin's format. :ref:`plugin-window` describes the preset
selector, and Zrythm does not save presets.

SFZ/SF2 Instruments
-------------------

.. not-available::

   Zrythm 1 loaded instruments in the SFZ and SF2 formats. Zrythm 2
   does not scan or load them. The manual of Zrythm 1 describes the
   formats at
   https://manual.zrythm.org/en/stable/getting-started/getting-plugins.html.

Samples
-------

`Freesound`_ holds samples under Creative Commons licenses.

Zrythm reads WAV, AIFF, FLAC, Ogg Vorbis, Opus and MP3 on every
platform, and additionally the formats of Core Audio on macOS and of
Windows Media on Windows. On import the audio is converted to the
sample rate of the project, and a mono file becomes stereo
(:doc:`/plugins-files/audio-midi-files/overview`).

A sample is imported with :guilabel:`Import File…` in the File menu or
in the Add track menu, or by dropping the file into the project
(:ref:`plugins-files/audio-midi-files/file-browser:Importing Files`).

.. _Freesound: https://freesound.org
.. _DISTRHO Ports: https://github.com/DISTRHO/DISTRHO-Ports
