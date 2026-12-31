.. SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _harmony:

The Chord Track
===============

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Chord track in the timeline: (1) the track Chords with its
   label Scales, (2) a chord clip with the names of its chords, (3)
   the strip with a scale object named A Aeolian

The :ref:`Chord track <chord-track>` holds the harmony of a project.
Every project has the track, pinned at the top of the tracklist and
named Chords. It holds two kinds of objects: chord clips with the
chords, and scale objects with the scales. A new project starts with
one scale object, A Aeolian, at the beginning of the timeline.

Chords
------

The chords lie in chord clips on the track. A clip holds chord
objects, and each chord object lasts until the next one begins. A
chord is described by a root note, a chord type, an accent, an
optional bass note and an inversion, and its name is built from these
parts: Amin is A minor, CMaj 7 adds a seventh, CMaj/G has G as its
bass note, and CMaj i1 is C major in its first inversion. Chords are
added, changed and moved in the :ref:`Chord Editor <chord-editor>`.

Hearing the Chords
------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The route control of the Chords track in the Mixer with its list
   open: (1) the control, (2) the instrument tracks and the MIDI group
   tracks of the project in the list, (3) the chosen instrument track

The Chord track sends the notes of its chords to its output as MIDI,
each chord from its position until the next one begins. A bass note
sounds one octave below the other notes, and a muted chord object is
left out. The output carries no sound of its own. A new project has
no route for the track, so the chords are heard only after the Chord
track is routed to an :ref:`instrument track <instrument-track>`
(:ref:`routing`), whose instrument then plays them.

Scales
------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The strip at the bottom of the Chord track with two scale objects:
   (1) the label Scales in the track header, (2) a scale object named
   A Aeolian at the beginning, (3) a scale object named F Lydian at a
   later bar

A scale is a root note and a scale type, such as A Aeolian. It lies in
the strip at the bottom of the Chord track, which the label
:guilabel:`Scales` in the track header marks. A scale object has no
length. The scale at a position is the scale object that was created
last among those at or before that position, and no scale applies
before the first scale object. A scale object is created like a clip
(:ref:`timeline-markers`), and a new one is A Aeolian until it is
changed.

Changing a Scale
----------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The dialog Edit Scale: (1) the twelve buttons under Root Key:, (2)
   the combo box under Scale:, (3) the group Exotic Scales with its
   combo box, (4) the twelve dots under Notes in Scale:, (5) the
   buttons OK and Cancel

A double click on a scale object opens the dialog
:guilabel:`Edit Scale`. The twelve buttons under :guilabel:`Root Key:`
choose the root note. The combo box under :guilabel:`Scale:` lists the
seventeen common scales, from Chromatic and Major to the two Octatonic
scales, and the combo box in the group :guilabel:`Exotic Scales` lists
forty-four more, from Acoustic to Japanese 2; choosing from one combo
box clears the other. The twelve dots under :guilabel:`Notes in
Scale:` show the result, and a dot takes the highlight color when its
note is in the chosen scale. :guilabel:`OK` changes the scale object in
one undo step, and :guilabel:`Cancel` closes the dialog without a
change.

Where the Scale Is Used
-----------------------

Several parts of Zrythm read the scale at a position. The piano roll
tints the keys and the notes that belong to the scale and to the chord
(:ref:`chord-scale-highlighting`). The :ref:`Chord Selector
<chord-selector>` lists the diatonic chords of the scale on its tab
:guilabel:`Diatonic`, and its check box limits the choices to the
notes of the scale. The :ref:`Chord Pad <chord-pad-panel>` fills its
pads with the triads of a chosen scale and suggests chords that fit
the scale at the playhead.
