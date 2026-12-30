.. SPDX-FileCopyrightText: © 2020, 2022, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _audio-editor:

Audio Editor
============

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The audio editor: (1) the Transform Stack panel at the left, (2) the
   waveform, (3) the ruler with the clip start and the loop brackets,
   (4) the Functions menu in the toolbar

The audio editor opens for an audio clip (:ref:`clip-editors`). It
shows the waveform of the whole audio source of the clip over the full
height, with the transform entries of the clip applied, and the
Transform Stack panel at the left. The waveform takes the color of the
clip or of its track. A line across the waveform shows the gain of the
clip in decibels; it is drawn only.

Changing the Gain
~~~~~~~~~~~~~~~~~

.. not-available::

   In Zrythm 1, the amplitude line of an audio clip was dragged up and
   down to change its gain. In Zrythm 2 the line shows the gain of the
   clip only; it cannot be dragged yet. The manual of Zrythm 1 describes
   it at
   https://manual.zrythm.org/en/stable/editing/audio-editor.html.

.. _audio-range:

Selecting a Range
-----------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A range selected in the audio editor: (1) the rectangle of the range
   with its accent border, (2) the playhead

With the Select tool, a drag on the waveform selects a range of the
audio, anywhere between the top and the bottom of the editor. The range
covers the whole audio source, from its start to its end, whatever the
bounds and the loop points of the clip are, and its edges snap to the
grid (:ref:`snap-grid`). A click without a drag clears the range. The
range is drawn as a rectangle in the accent color of the theme. It is
kept until the clip is changed; it is not saved and takes no undo step.
The audio functions apply to the selected range, or to the whole source
when no range is selected.

.. _audio-fades:

Fades
-----

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The fades of an audio clip in the editor: (1) the fade-in with its
   length handle at the top, (2) its curve handle below, (3) the
   fade-out at the end

The fade-in of the clip starts at the clip start, and the fade-out ends
at the clip end. Each is drawn as a curve with a shaded area under it.
A strip of 12 pixels at the top of a fade changes its length: a drag
with the horizontal resize cursor moves the end of the fade-in or the
start of the fade-out, and the release is one undo step named Resize
Objects. The upper half of a fade below that strip changes its shape: a
drag up or down bends the curve, and the release is one undo step named
Change Fade-in Curve or Change Fade-out Curve. Every audio clip also
has a built-in fade-in and fade-out of 10 frames, which are applied in
the playback and are not drawn.

Fade Algorithms
~~~~~~~~~~~~~~~

.. not-available::

   In Zrythm 1, a menu on a fade chose its algorithm, among Exponent,
   Superellipse, Vital and Pulse. In Zrythm 2 the two fades of the clip
   keep the algorithm they have; a curve can be chosen only for a Fade
   In or Fade Out entry of the Transform Stack (:ref:`transform-stack`).
   The manual of Zrythm 1 describes the algorithms at
   https://manual.zrythm.org/en/stable/editing/timeline.html.

.. _transform-stack:

The Transform Stack
-------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Transform Stack panel with one entry selected: (1) the count of
   the entries, (2) the bar in the color of the kind, (3) the bypass
   button, (4) the remove button, (5) the buttons that move the entry,
   (6) the Bake button, (7) the range of the entry drawn over the
   waveform

The Transform Stack holds the audio functions applied to the clip, one
entry per function, in the order of their application. The entries do
not change the audio file. Zrythm applies them whenever it plays or
draws the clip, and it skips the entries that are bypassed. An empty
stack shows the text :guilabel:`No transform entries. Add one from the
Functions menu.` An audio function (:ref:`audio-functions`) adds its
entry at the end of the stack.

A row shows the name of the function, a bar of 3 pixels in the color of
its kind at the left edge, a detail such as the gain of a normalization
or the curve of a fade, a bypass button and a remove button. A bypassed
row is dimmed. A click selects a row, and a click on the selected row
deselects it. The selected row shows two buttons that move the entry up
or down, and its range is drawn over the waveform in the color of its
kind. The order of the entries matters only when two enabled entries
cover the same range.

Each of these actions is one undo step: enabling or bypassing an entry
(Enable or Bypass and the name of the function), removing it (Remove
and the name of the function), and moving it (Reorder Transform
Entries). The parameters and the range of an entry cannot be edited
yet; to change them, the entry is removed and the function is applied
again.

.. _audio-functions:

Audio Functions
---------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Functions menu of an audio clip, and the dialog Apply Fade In
   next to it: (1) the six functions, (2) the parameter Curve, (3) the
   parameter Curviness

The Functions menu (:ref:`functions-menu`) holds six functions. Each
adds an entry to the Transform Stack that covers the selected range
(:ref:`audio-range`), or the whole audio source when no range is
selected, and each is one undo step named Apply and the name of the
function.

Invert Polarity
   Turns the waveform of the range upside down.
Reverse
   Plays the range backwards.
Normalize Peak
   Multiplies the range by the inverse of its peak, so that its loudest
   sample reaches the full scale.
Normalize RMS
   Multiplies the range by the inverse of its RMS level. The gain of
   both normalizations is computed once, when the entry is added, from
   the sound of the clip at that moment.
Fade In
   Fades the range in from silence, along the chosen curve. The
   parameters are Curve, Superellipse by default, and Curviness, from
   -1 to 1 and 0.5 by default.
Fade Out
   Fades the range out to silence, with the same two parameters.

Nudge
~~~~~

.. not-available::

   The audio functions of Zrythm 1 included Nudge, which shifted the
   audio of the range by one sample forward or backward. Zrythm 2 has no
   nudge yet. The manual of Zrythm 1 describes it at
   https://manual.zrythm.org/en/stable/editing/editor-toolbars.html.

External Program
~~~~~~~~~~~~~~~~

.. not-available::

   Zrythm 1 edited the selected audio in an external program such as
   Audacity: the program received the path of a temporary file, and its
   result replaced the range when the file kept its length. Zrythm 2 has
   no external program function yet. The manual of Zrythm 1 describes it
   at
   https://manual.zrythm.org/en/stable/editing/editor-toolbars.html.

.. _audio-bake:

Bake
----

The Bake button at the bottom of the Transform Stack renders every
enabled entry into the audio of the clip and empties the stack, so that
the sound stays the same. The button is shown only when
the stack has at least one entry, and the bake is refused when no entry
is enabled. It changes the audio source of the clip in the project, and
not the audio file on disk; the clip keeps its position, its bounds and
its loop points. The operation runs at once and shows no progress. Bake
is one undo step named Bake Transform Entries; undo points the clip
back at the original source and restores the entries.
