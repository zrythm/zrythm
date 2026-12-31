.. SPDX-FileCopyrightText: © 2020, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _piano-roll:

Piano Roll
==========

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The piano roll: (1) the keys at the left, (2) the note grid with
   notes, (3) the ruler with the clip start and the loop brackets,
   (4) the velocity lane below the grid, with the label Velocity

The piano roll opens for a MIDI clip (:ref:`clip-editors`). It shows the
notes of the clip as bars in a grid, with a keyboard at the left and a
lane for the velocities below the grid. The note grid and the velocity
lane divide the height below the ruler in equal parts, and there is no
divider to move. The keys are 48 pixels wide and scroll with the grid.
The view starts scrolled to the middle of the key range, and the scroll
position and the zoom level are not saved with the project yet. Zooming
and panning work as in every editor (:ref:`clip-editors`).

A row of buttons sits above the keys: Drum Notation, Listen Notes and
Show Automation Values. None of the three has a function yet, and the
same goes for the Zoom In button at the right end of the ruler.

.. _piano-roll-keys:

The Keys
--------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The keys of the piano roll with Scale + Chord highlighting: (1) the
   label C4 on middle C, (2) a key of the scale, (3) a key of the chord,
   (4) a key pressed, tinted in the highlight color

The keyboard lists all 128 MIDI notes, from C-1 at the bottom to G9 at
the top, with 16 pixels per key. Only the C keys carry a label, so
middle C reads C4. A key lights up in the highlight color of the theme
while the track plays that note.

Listening to Notes
~~~~~~~~~~~~~~~~~~

.. not-available::

   In Zrythm 1, a click on a key played it, and the switch Listen to
   notes played each note while it was dragged. Zrythm 2 has neither
   yet; the button Listen Notes above the keys has no function. The
   manual of Zrythm 1 describes both at
   https://manual.zrythm.org/en/stable/editing/piano-roll.html.

Vertical Zoom
~~~~~~~~~~~~~

.. not-available::

   In Zrythm 1, :kbd:`Ctrl+Shift` and the mouse wheel changed the height
   of the keys. In Zrythm 2 every key is 16 pixels high. The manual of
   Zrythm 1 describes the zoom at
   https://manual.zrythm.org/en/stable/editing/piano-roll.html.

Drum View
~~~~~~~~~

.. not-available::

   Zrythm 1 had a drum view of the piano roll, in which each note was a
   diamond and the keys carried the names of the drums. Zrythm 2 has no
   drum view yet; the button Drum Notation above the keys has no
   function. The manual of Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/editing/piano-roll.html.

.. _chord-scale-highlighting:

Chord and Scale Highlighting
----------------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Notes highlighted in the piano roll: (1) a note in the scale, (2) a
   note in the chord, (3) a note in both, (4) the Highlight combo box
   with Scale + Chord selected

The Highlight combo box of the toolbar tints the keys and the notes that
belong to the harmony of the project, as the Chord track defines it
(:ref:`chords-scales`). The choice is kept in the application settings
and is Scale + Chord by default; Chord and Scale tint one of the two,
and No Highlight tints nothing. The keys take the chord and the scale
that are active at the playhead, and each note the ones active at its
own position. When the project has no Chord track, nothing is tinted.

With Scale + Chord, a note gets one of four tints. The bass note of the
chord has its own tint, which is the root note when the chord has no
bass note, and so has a note that lies in the chord and in the scale, a
note of the scale and a note of the chord. Where no chord is active,
the notes of the scale alone are tinted, and where no scale is active,
the notes of the chord alone. Chord tints the notes of the chord only,
and Scale the notes of the scale only. The tints are derived from the
highlight color of the theme by turning its hue.

.. _piano-roll-notes:

Notes
-----

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A note being created with the Pencil tool: (1) the note under the
   pointer, (2) its right edge dragged to set the length, (3) its
   velocity bar in the lane below

A note is created like a clip (:ref:`creating-clips`): a double click
with the Select tool or a single press with the Pencil tool on empty
grid space. The note takes the pitch of the key under the pointer, the
snapped position under the pointer (:ref:`snap-grid`), a velocity of 90
and a length of 480 ticks, an eighth, until its end is dragged. The new
note is selected alone, and while the button is held, dragging to the
right sets its end and dragging up or down changes its pitch. The
creation is one undo step with the Pencil tool. With the Select tool,
the drag that follows is not part of that step yet: snapping the new
note onto the grid adds a step named Move Objects, and dragging up or
down adds the change of pitch as a step of its own.
:kbd:`Ctrl` and a drag with the Pencil tool paints one note into every
snap slot while snapping is on (:ref:`edit-tools`).

Selecting, moving, copying, resizing, cutting and deleting follow the
common operations (:ref:`common-operations`, :ref:`clip-operations`). A
drag moves a note in time and in pitch: the pitch follows the key under
the pointer, and on release the selected notes are transposed by the
number of keys crossed, in the same undo step as the move in time. A
transpose that would take a note below C-1 or above G9 is refused as a
whole. A double click on a note does nothing. :kbd:`Shift+M` and Toggle
Mute in the context menu mute notes, and a muted note is drawn without
color. Paste puts the copied notes into the open clip at the playhead
and selects them. Quantize, which moves notes onto the grid, is not
ported yet (:ref:`common-operations`).

Ghost Notes
~~~~~~~~~~~

.. not-available::

   Zrythm 1 showed the notes of the other MIDI clips of the track as
   ghost notes, in a fainter color, and a click on a ghost note opened
   its clip. Zrythm 2 shows the notes of the open clip only. The manual
   of Zrythm 1 describes the ghost notes at
   https://manual.zrythm.org/en/stable/editing/editor-toolbars.html.

.. _velocity-editor:

The Velocity Editor
-------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The velocity lane: (1) the bars at the left edges of the notes, (2)
   the value shown over a bar while it is dragged, (3) the label
   Velocity

The velocity lane shows one bar per note of the clip, 6 pixels wide, at
the left edge of the note. The height of the bar is the velocity; a
note at 127 fills the lane. The bar shows its value while it is hovered
or dragged. A press on a bar selects its note like a click on the note
itself, and a drag up or down changes the velocity of every selected
note by the same amount; a velocity stops at 0 and at 127. The release
is one undo step named Move Objects. A drag in the note grid never
changes a velocity.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Ramp tool in the velocity lane: (1) the line from the press to
   the pointer, (2) the bars set along the line

With the Ramp tool (:ref:`ramp-tool`), a drag in the lane draws a line,
and on release every selected note takes the velocity of the line at
its position. When no note is selected, the notes whose start lies
between the two ends of the line take part. Notes outside the line take
the value of the nearer end. The ramp is one undo step named Ramp
Velocities.

.. _midi-functions:

MIDI Functions
--------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The dialog Apply Crescendo: (1) Start Velocity, (2) End Velocity,
   (3) Curve, (4) Curviness, (5) the Ok and Cancel buttons

The Functions menu (:ref:`functions-menu`) holds eight functions for the
selected notes. Legato and Portato need two notes; the others need one.

Crescendo
   Sets the velocities of the notes in the order of their starts, from
   Start Velocity to End Velocity, along the chosen curve. The
   parameters are Start Velocity (1 to 127, 1 by default), End Velocity
   (1 to 127, 127 by default), Curve and Curviness.
Flam
   Adds a grace note at the pitch of each selected note, Time
   milliseconds after it or before it, with the given Velocity. A grace
   note after the note shortens the note to the start of the grace note.
   The parameters are Time (ms), from -100 to 100 and 10 by default,
   and Velocity, 127 by default.
Flip Horizontal
   Reverses the order of the notes in time: each note takes the start
   of the note at the opposite end of the selection and keeps its
   length.
Flip Vertical
   Mirrors the pitches between the lowest and the highest selected
   note.
Legato
   Ends each note where the next note with a different start begins.
   Notes that start together sustain together, and the last notes keep
   their length.
Portato
   Like Legato, with a gap of 48 ticks before the next note.
Staccato
   Gives every note the length of 48 ticks, a 20th of a quarter note.
Strum
   Moves every selected note to the start of the earliest one, then
   offsets them in the order of their pitch along the chosen curve over
   the Total Time, so that they sound one after another. Ascending puts
   the lowest note first. The parameters are Ascending, on by default,
   Curve, Curviness and Total Time (ms), from 1 to 200 and 50 by
   default.
