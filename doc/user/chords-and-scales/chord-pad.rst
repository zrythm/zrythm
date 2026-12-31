.. SPDX-FileCopyrightText: © 2019, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _chord-pad-panel:

Chord Pad
=========

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Chord Pad panel: (1) the button Presets, (2) the label
   Transpose with its two buttons, (3) the suggestion row, (4) the
   pads with the names of their chords and the strips of the
   suggestions, (5) the pad with a plus sign

The Chord Pad is a panel of the :ref:`bottom panel <panels>`, in the
tab :guilabel:`Chord Pad` next to the Editor and the Mixer. It holds
pads, and each pad plays one chord while it is pressed. A new project
has seven pads, the triads of A Aeolian: Amin, Bdim, CMaj, Dmin, Emin,
FMaj and GMaj. The pads are saved with the project.

Playing a Pad
-------------

A pad plays its chord from the press to the release, also during
playback. The sound leaves the Chord track as MIDI, like the chords of
the chord clips, so the pads are heard only after the Chord track is
routed to an instrument track (:ref:`harmony` describes it). The pads
have no shortcut.

Editing a Pad
-------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The menu of a pad: (1) the ⋯ button at the top right of the pad
   under the pointer, (2) the menu with Edit…, Remove, Invert
   Backward, Invert Forward, Transpose Up and Transpose Down

A pointer on a pad shows a small button with :guilabel:`⋯` at its top
right, and the button opens the menu of the pad. A right click on the
pad opens the same menu. :guilabel:`Edit…` opens the
:ref:`Chord Selector <chord-selector>` with the chord of the pad, and
:guilabel:`OK` changes the pad. :guilabel:`Remove` deletes the pad.
:guilabel:`Invert Forward` and :guilabel:`Invert Backward` turn the
chord by one inversion: a step forward moves the lowest of the other
notes up by one octave, and a step backward moves the highest of them
down by one octave. A bass note stays where it is. The entries are
disabled at the last inversion, which is two steps in each direction
for a chord without an accent and three or four for a chord with one.
:guilabel:`Transpose Up` and :guilabel:`Transpose Down` raise or lower
the root note of the pad by one semitone. The pad with a plus sign at
the end of the row adds a pad with CMaj. Every change is one undo step.
The order of the pads cannot be changed yet.

Transposing All Pads
--------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The toolbar of the panel: (1) the label Transpose, (2) the button
   with the tooltip Transpose Up, (3) the button with the tooltip
   Transpose Down

The two buttons next to :guilabel:`Transpose` in the toolbar move
every pad up or down by one semitone. Their tooltips are
:guilabel:`Transpose Up` and :guilabel:`Transpose Down`. The root note
and the bass note of each chord move, and B up becomes C. The
transposition is one undo step.

Presets
-------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The open Presets menu: (1) the entry From Scale with the submenu of
   its scales, (2) the twelve root notes under one scale, (3) the
   separator, (4) the nine categories, one of them open with its
   presets

The button :guilabel:`Presets` opens a menu, and each of its entries
replaces every pad. The submenu :guilabel:`From Scale` lists the eleven
scale types that have diatonic triads, and under each of them the
twelve root notes. A root note fills the pads with the seven triads of
that scale, in the order of the scale notes; A Aeolian gives the seven
pads of a new project. Below the separator, a submenu per category
holds the built-in presets.

.. list-table:: The built-in chord presets
   :header-rows: 1
   :widths: 22 78

   * - Category
     - Presets
   * - Pop
     - 4-Chord Pop, Canon Progression, Love Progression, Pop Chords 1,
       Common Pop Chords
   * - J-Pop
     - J-Pop Uplifting, J-Pop Modulating, Royal Road (IV-V-iii-vi)
   * - K-Pop
     - K-Pop Bright
   * - Anime Ballad
     - Ballad — Bright Modulation, Ballad — Chromatic, Ballad —
       Nostalgic
   * - Eurodance
     - Eurodance Anthem, Eurodance Minor
   * - Eurobeat
     - Eurobeat — Chromatic Minor, Eurobeat — Long Modulation,
       Eurobeat — Modal Minor, Eurobeat — Minor Anthem, Eurobeat —
       Uplifting Major, Eurobeat — Minor Groove
   * - Trance
     - Uplifting Trance
   * - Rock
     - Overdrive, Rock Ballad
   * - J-Rock
     - J-Rock — Modal Mix, J-Rock — Cinematic, J-Rock — Diatonic Run

A preset replaces every pad with its chords, including their accents
and inversions, so the number of pads becomes the number of chords in
the preset. Applying a preset or a scale that changes the pads is one
undo step, and Undo brings the previous pads back.

Saving Presets
--------------

.. not-available::

   Saving the current pads as a preset and keeping own preset packs,
   which Zrythm 1 offered, are not available yet. The presets of the
   :guilabel:`Presets` menu are the ones that come with Zrythm. The
   manual of Zrythm 1 describes saving presets and preset packs at
   https://manual.zrythm.org/en/stable/chords-and-scales/chord-pad.html.

Recording Chords from a MIDI Keyboard
-------------------------------------

When the Chord track records (:ref:`recording`), each note of the
keyboard in the range C4 to B4 adds a chord object with the chord of
its pad at the position where the note starts: C4 the first pad, up to
B4 the twelfth. A note whose pad does not exist adds nothing, so the
seven pads of a new project answer to C4 up to F♯4. The section
:ref:`MIDI Input <track-inputs>` of the Track Inspector chooses the
device. Notes of the keyboard that are played without recording do not
trigger the pads.

Chord Suggestions
-----------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A pad pressed while the playhead stands on a scale: (1) the
   pressed pad, (2) the row with Suggestions: and five chord names,
   (3) the strips under the pads, wide and green for a high score,
   short and red for a low one

Pressing a pad asks for chords that may follow it. The suggestions
come from the scale at the playhead, and the row above the pads then
shows :guilabel:`Suggestions:` with up to five chord names, the best
first. Each pad whose chord is among the suggestions gets a strip whose
width grows with the score of its chord and whose color runs from red
for a low score to green for a high one; the pressed pad and the pads
that are not suggested get no strip. The score weighs how well the
chord follows the pressed chord in the scale, the step from the root of
the pressed chord to its root, how few notes move between the two
chords, and how many notes of the chord lie in the scale. When the
pressed chord is a dominant seventh or the leading-tone chord of a
minor scale, a chord that resolves it gets a bonus. The candidates are
the diatonic triads of the scale and, in a minor scale, the diminished
chord on the leading tone. The suggestions disappear three seconds
after the pad is released.

The scale needs exactly seven notes for suggestions; a pentatonic scale
gives none. Without a scale at the playhead, the row reads
:guilabel:`Add a scale to the chord track to see chord suggestions`,
and with a scale and no pad pressed, the row reads
:guilabel:`Press a chord for suggestions`.

Dragging a Pad into the Chord Editor
------------------------------------

A pad can be dragged into the arranger of the :ref:`Chord Editor
<chord-editor>`. The drop creates a chord object with the chord of the
pad at the position of the drop (:ref:`creating-chords`). A drop on
the timeline or on a track has no effect yet.
