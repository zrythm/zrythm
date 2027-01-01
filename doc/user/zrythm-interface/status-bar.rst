.. SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _status-bar:

Status Bar
==========

.. figure:: /_static/img/interface-status-bar-rec.png
   :align: center

   The status bar, with the REC label shown while a recording runs

The status bar at the bottom edge of the window keeps a few facts about
the project in view: the sample rate of the audio engine and its buffer
size, for example ``48,000 Hz · 256 samples``, and the number of tracks
in the project. While a recording runs, a ``REC`` label in the record
color blinks next to them. With the preference :guilabel:`Show Cache
Activity` turned on,
the right side of the bar also shows how many jobs of the playback cache
are pending and how many are complete.
