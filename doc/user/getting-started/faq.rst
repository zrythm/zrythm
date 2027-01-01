.. SPDX-FileCopyrightText: © 2023-2024, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _faq:

Frequently Asked Questions
==========================

About
+++++

What is Zrythm?
---------------

Zrythm is software for composing, recording, editing, arranging,
mixing and mastering audio and MIDI data. Software of this kind is
called a digital audio workstation (DAW). Zrythm is free software,
written in C++ with Qt/QML and JUCE. Zrythm 2 is in alpha, and it does
not have every feature of Zrythm 1 yet.

How do I pronounce it?
----------------------

Zee-rhythm.

Is it free?
-----------

Zrythm is :term:`free software` under the GNU Affero General Public
License, version 3 or later, with additional trademark terms. The
source code is on `GitLab <https://gitlab.zrythm.org/zrythm/zrythm/>`_
and the source tarballs are on the `releases page
<https://www.zrythm.org/releases/>`_.

The v2 alpha builds on the `v2 alpha download page
<https://www.zrythm.org/en/download-v2-alpha.html>`_ are free test
builds. The `Download <https://www.zrythm.org/en/download.html>`_ page
offers the stable v1 releases: a free Basic installer limited to 25
tracks and paid plans. The project is funded by these purchases and by
`donations <https://www.zrythm.org/en/community.html#donate>`_.

When will v2 be released?
-------------------------

Zrythm 1.0.0 is the stable release. Zrythm 2 is in alpha; the current
test build is v2.0.0-alpha.10, and the alpha builds are for testing
only. No release date has been announced. The work on Zrythm 2 is
tracked in the milestones `v2.alpha
<https://gitlab.zrythm.org/zrythm/zrythm/-/milestones/3>`_ and `v2
<https://gitlab.zrythm.org/zrythm/zrythm/-/milestones/5>`_.

Usage
+++++

How do I add external plugins?
------------------------------

Zrythm loads plugins in the CLAP, VST3 and LV2 formats, LADSPA plugins
on GNU/Linux and Audio Unit plugins on macOS, and it includes built-in
plugins. A plugin in a default folder is found with the next start, and
other folders are added on the page Plugins of the :ref:`preferences`.
:ref:`scanning-plugins` describes the formats, the folders and the scan;
:ref:`plugin-browser` describes how a plugin is added to a track, and
:ref:`getting-plugins` lists places where plugins are found.

How do I import an audio/MIDI file?
-----------------------------------

Use :guilabel:`Import File…` in the File menu or in the Add track menu,
or drop the file into the project.
:ref:`plugins-files/audio-midi-files/file-browser:Importing Files`
describes both ways, and :doc:`/plugins-files/audio-midi-files/overview`
lists the supported audio and MIDI formats.

Can I use ASIO?
---------------

On Windows, Zrythm offers ASIO in its audio device types. The audio
part of Zrythm uses JUCE, and the Windows installers that the project
publishes are built with ASIO support. GNU/Linux uses ALSA and macOS
uses CoreAudio; Zrythm 2 has no JACK or RtAudio backend.
:doc:`/configuration/device-setup` describes the audio device types and
how a device is chosen.
