.. SPDX-FileCopyrightText: © 2019, 2026, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _plugins-files:

Plugins and Files
=================

Plugins process the signal of a track: instruments turn MIDI into
audio, effects shape the audio, MIDI effects change the notes and
modulators drive the parameters and CV inputs of other plugins
(:ref:`Modular panel <modular-panel>`). Audio and MIDI files
bring recorded or written material into the project, where each file
becomes clips on tracks. This chapter shows how Zrythm finds the
plugins on the system, how a plugin is added to a track and edited,
and how a file is read when it is imported.

.. toctree::
   :maxdepth: 1
   :caption: Plugins

   plugins/plugin-types
   plugins/scanning
   plugins/plugin-browser
   plugins/plugin-slots
   plugins/plugin-window
   plugins/inspector-page

.. toctree::
   :maxdepth: 1
   :caption: Audio and MIDI Files

   audio-midi-files/overview
   audio-midi-files/file-browser
