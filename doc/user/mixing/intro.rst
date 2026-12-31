.. SPDX-FileCopyrightText: © 2019-2020, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _mixing:

Mixing and Routing
==================

Mixing sets the level, the balance and the effects of the tracks of a
project. Routing decides where the signal of a track goes: to a group,
to the master, or to the input of an effect that another track sends
to. This chapter follows the signal from a track to the audio device.
The first page shows the stages it passes, the second the Mixer, whose
strips hold the controls of every channel, the third the direct output
of a track, and the last the Monitor Section, which sets what the audio
device plays.

.. toctree::
   :maxdepth: 1

   signal-flow
   mixer
   routing
   monitor-section
