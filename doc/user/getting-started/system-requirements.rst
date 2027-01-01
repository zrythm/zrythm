.. SPDX-FileCopyrightText: © 2019-2020, 2024, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _system-requirements:

System Requirements
===================

Zrythm runs on GNU/Linux, macOS and Windows. The table lists the
systems and processors that the published builds cover, with the
minimum version of each system.

.. list-table:: The supported systems
   :header-rows: 1
   :widths: 15 20 65

   * - System
     - Processor
     - Minimum
   * - GNU/Linux
     - x86_64, aarch64
     - glibc 2.35 or newer (Ubuntu 22.04, Debian 12 and Fedora 36 or
       newer), X11 or XWayland; x86_64 requires AVX2
   * - macOS
     - Apple Silicon, Intel
     - macOS 14.4 (Sonoma) or newer
   * - Windows
     - x64, ARM64EC (experimental)
     - Windows 10 (October 2018 update or newer) or Windows 11; x64
       requires AVX2

These requirements are those of the published builds. A build from
source needs the toolchain and build tools that :file:`README.md` lists
(:ref:`installation`).

Audio and MIDI
--------------

Zrythm uses the audio and MIDI interfaces of JUCE, the audio library it
is built on. The table lists the interfaces that the builds offer on
each system (:doc:`/configuration/device-setup`).

.. list-table:: The audio and MIDI interfaces
   :header-rows: 1
   :widths: 15 50 35

   * - System
     - Audio
     - MIDI input
   * - GNU/Linux
     - ALSA (PipeWire through ALSA)
     - ALSA sequencer
   * - macOS
     - CoreAudio
     - CoreMIDI
   * - Windows
     - WASAPI in its shared, exclusive and shared low latency modes,
       DirectSound, ASIO
     - WinMM

The published Windows installers are built with ASIO support.

Realtime Scheduling
-------------------

The engine asks the system for a realtime priority for the threads
that process audio. When the system refuses, Zrythm starts the threads
with normal priority and runs as usual. Realtime privileges are
optional; granting them reduces the chance of dropouts when the system
is busy. On GNU/Linux the request is for a round-robin realtime thread.

Recommendations
---------------

The following items are recommendations, not requirements.

CPU
  A processor with at least 2 GHz and 4 cores keeps larger projects
  running smoothly.
Monitor
  A monitor of at least 16 inches gives enough space for the panels of
  the project window.
Audio interface
  An audio interface offers lower latency and better sound quality
  than the sound card of the computer, in particular for recording.
MIDI keyboard
  A MIDI keyboard is useful for playing melodies, recording notes and
  controlling knobs and buttons.
