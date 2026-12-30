.. SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _timebase:

Timebase
========

The timebase of a clip decides how the clip reacts to a change of the
tempo map (:ref:`tempo-map`). Zrythm has two timebases, Musical and
Absolute.

A clip in the Musical timebase is placed in bars and beats. When the
tempo changes, the clip keeps its start and its length in bars and
beats, so it starts sooner or later in time. A MIDI clip then plays
faster or slower. An audio clip whose source has a tempo is stretched
where that tempo differs from the tempo of the project, so that it also
keeps its length in bars and beats.

A clip in the Absolute timebase keeps the speed of its source. This
holds for an audio clip whose source has a known tempo: the clip plays
at its original speed at every project tempo, and its end position in
bars and beats moves when the tempo changes.

An audio clip whose source has no tempo cannot be stretched, and a MIDI
clip has no tempo of its own. Both follow the project tempo without
stretching and keep their length in bars and beats, in either timebase.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   An audio clip before and after a tempo change from 120 to 140 BPM,
   in both timebases: (1) the clip in the Musical timebase, stretched
   to keep its length in bars, (2) the same clip in the Absolute
   timebase, shorter in bars and beats at the higher tempo

Defaults
--------

Every new track is in the Musical timebase, except an audio track,
which is in the Absolute timebase. A clip takes the timebase of its
track unless it has an override of its own.

Changing the Timebase
---------------------

The timebase of an audio track is changed in the :ref:`Track Inspector
<track-inspector>`, which shows the combo box :guilabel:`Timebase`
with :guilabel:`Musical` and :guilabel:`Absolute` for an audio track.
A change there is one entry in the undo history, named Change Timebase.

The timebase of single clips is changed in the :ref:`context menu of
the clip <clip-context-menu>`, whose sub-menu :guilabel:`Timebase`
offers :guilabel:`Inherit from Track`, :guilabel:`Musical` and
:guilabel:`Absolute`. The choice is one entry in the undo history,
named Set Timebase Override on N Clip(s) or Clear Timebase Override on
N Clip(s), with N the number of clips.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The two places of the timebase: (1) the combo box Timebase in the
   Track Inspector of an audio track, (2) the sub-menu Timebase of the
   context menu of a clip, with Inherit from Track, Musical and
   Absolute

Switching the timebase changes the length of the clip on the timeline
at once. The audio is rendered again when the new timebase needs a
stretch, which is the case in the Musical timebase when the tempo of
the source differs from the tempo of the project. That render runs in
the background, and the clip keeps playing its earlier render until
the new one is ready.

The Tempo Badge
---------------

The header of an audio clip in the Musical timebase whose source has a
tempo shows a badge with a note sign. When the clip is stretched, the
badge is highlighted and shows the tempo of the source, an arrow and
the tempo of the project at the start of the clip, for example
``♪ 120→140``. When tempo changes cross the clip, the project tempo is
shown as ``var``. A clip that is not stretched shows the note sign
alone.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The header of two audio clips: (1) a stretched clip with the badge
   ♪ 120→140, (2) a clip that is not stretched, with the note sign
   alone

The stretch algorithm is stored per clip, and Polyphonic is the
default. No part of the interface selects it yet.
