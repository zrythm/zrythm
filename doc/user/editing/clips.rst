.. SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _clips:

Clips
=====

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Four clips in the timeline: (1) a MIDI clip with its notes, (2) an
   audio clip with its waveform and its tempo badge, (3) a chord clip
   with the names of its chords, (4) an automation clip with its curve

A clip is a stretch of material on a track, with a start and an end. Its
body is a rounded rectangle in the color of the clip or, when the clip
has no color of its own, in the color of the track. A darker band at the
top holds the name. A selected clip is brighter, has a thin outline and
shows its name in bold. A muted clip is drawn without color and half
transparent. A clip that repeats its loop shows the sign ⭯ in its top
right corner and dashed lines at its loop points. When a clip is narrow,
the band drops its decorations one by one and keeps as much of the name
as fits.

Each type of clip has its own look. A MIDI clip shows its notes as small
bars below the band. An audio clip shows its waveform. An audio clip
that follows the tempo of the project also shows a tempo badge in its
band, for example ♪ 120→121: the tempo of the source file, an arrow, and
the tempo of the project at the start of the clip, or the text var when
the tempo changes inside the clip. A chord clip shows the names of its
chords, and an automation clip shows the curve through its points.

.. _creating-clips:

Creating Clips
--------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A MIDI clip being created with the Select tool: (1) the double click
   on an empty lane, (2) the right edge that is dragged to set the
   length

Clips are drawn into empty space. With the Select tool, a double click
on empty space starts a clip at the position under the pointer, and the
drag that follows sets its right end; with the Pencil tool, a single
press does the same (:ref:`edit-tools`). The start snaps to the grid
(:ref:`snap-grid`), and the end snaps to it as well and never moves left
of the start. The creation and its drag are one undo step, named Create
Clip.

Where a clip can be created depends on the track. On a MIDI track or an
instrument track, a MIDI clip goes to the lane under the pointer, or to
the first lane when the lanes are not shown (:ref:`track-lanes`). On the
Chord track, a chord clip is created. On any track, an automation clip
is created on the automation row under the pointer (:ref:`automation`).
An audio clip is not drawn: audio comes into the timeline by recording,
by importing and by dropping files.

A new clip takes the name of its track. Its length is 3840 ticks, one
bar in 4/4, until the drag changes it; the default object length of the
snap grid does not apply to a clip created by a click yet
(:ref:`default-object-length`). With the
Pencil tool, :kbd:`Ctrl` and a drag paint one clip into every snap slot
the pointer crosses, each as long as the default object length, and the
whole drag is one undo step named Paint Objects. Painting needs snapping
to be switched on.

.. _clip-context-menu:

The Context Menu
----------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The context menu of a selected clip, with the Timebase submenu open

A right click on a clip selects it and opens its context menu; a drag
with the right button deletes instead (:ref:`edit-tools`). The menu holds
:guilabel:`Cut`, :guilabel:`Copy`, :guilabel:`Paste`,
:guilabel:`Duplicate` and :guilabel:`Delete`, which act as described
under :ref:`common-operations`, and three entries of its own.

:guilabel:`Toggle Mute` mutes or unmutes every selected object that can
be muted, to the opposite of the state of the first of them. The same
switch is on :kbd:`Shift+M` while the timeline has the keyboard focus.

:guilabel:`Color…` opens the color picker for the selected clips. The
color of the clip's track type in the picker, and the unset request of
the picker, give the clips back the color of their track.

:guilabel:`Timebase` is shown for clips only and decides how an audio
clip relates to the tempo of the project. :guilabel:`Inherit from Track`
takes the timebase of the track, :guilabel:`Musical` makes the clip
follow the tempo of the project, and :guilabel:`Absolute` keeps it at
the tempo of its source when the source has one. Each choice is one undo
step.

Renaming
~~~~~~~~

.. not-available::

   In Zrythm 1, a selected clip was renamed with :kbd:`F2`. Zrythm 2 has
   no way to rename a clip in the timeline yet. The manual of Zrythm 1
   describes the renaming at
   https://manual.zrythm.org/en/stable/editing/timeline.html.

Fades
~~~~~

.. not-available::

   Zrythm 1 changed the fades of an audio clip in the timeline by
   dragging its top corners, and a menu on the fade set the fade
   algorithm. In Zrythm 2 the fades of a clip are edited in the audio
   editor (:ref:`audio-editor`). The manual of Zrythm 1 describes the
   fades at
   https://manual.zrythm.org/en/stable/editing/timeline.html.

Automation Clips
----------------

An automation clip holds the automation points of one parameter of its
track. It is created on a visible automation row (:ref:`automation`) and
shows its curve in the timeline. The points themselves are created and
moved in the automation editor (:ref:`automation-editor`), which opens
with a click on the clip.

.. _timeline-file-drops:

Dropping Files
--------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A file dragged over the timeline: (1) the drop line, (2) the ghost
   clip with the name of the file

A file dropped on the timeline is imported at the position of the drop,
snapped to the grid. An audio file is accepted over an audio track and a
MIDI file over a MIDI track or an instrument track, and any importable
file dropped below the last track creates its tracks there
(:ref:`creating-tracks`). During the drag, the timeline shows a drop
line and a ghost clip with the name of the file, colored to show whether
the drop is accepted. :ref:`file-browser` describes the import.
