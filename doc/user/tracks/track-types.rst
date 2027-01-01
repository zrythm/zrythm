.. SPDX-FileCopyrightText: © 2019, 2022, 2024, 2026, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

Track Types
===========

Zrythm has eleven types of tracks. The table shows what each type takes
in, what it puts out, whether it records, and what it holds.

.. list-table:: The track types
   :header-rows: 1
   :widths: 22 22 12 24 10 10

   * - Type
     - Signal
     - Records
     - Holds
     - Lanes
     - Automation
   * - :ref:`Instrument <instrument-track>`
     - MIDI in, audio out
     - yes
     - MIDI clips
     - yes
     - yes
   * - :ref:`Audio <audio-track>`
     - audio in, audio out
     - yes
     - audio clips
     - yes
     - yes
   * - :ref:`MIDI <midi-track>`
     - MIDI in, MIDI out
     - yes
     - MIDI clips
     - yes
     - yes
   * - :ref:`Audio FX <audio-fx-track>`
     - audio in, audio out
     - no
     - nothing
     - no
     - yes
   * - :ref:`MIDI FX <midi-fx-track>`
     - MIDI in, MIDI out
     - no
     - nothing
     - no
     - yes
   * - :ref:`Audio Group <audio-group-track>`
     - audio in, audio out
     - no
     - nothing
     - no
     - yes
   * - :ref:`MIDI Group <midi-group-track>`
     - MIDI in, MIDI out
     - no
     - nothing
     - no
     - yes
   * - :ref:`Folder <folder-track>`
     - none
     - no
     - nothing
     - no
     - no
   * - :ref:`Master <master-track>`
     - audio in, audio out
     - no
     - nothing
     - no
     - yes
   * - :ref:`Chord <chord-track>`
     - MIDI in, MIDI out
     - yes
     - chord clips, scales
     - no
     - yes
   * - :ref:`Marker <marker-track>`
     - none
     - no
     - markers
     - no
     - no

Every track type except the folder track and the marker track has a
modulator rack (:ref:`modular-panel`).

.. _instrument-track:

Instrument Track
----------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   An instrument track with a MIDI clip in the timeline, and its
   sections in the Track Inspector

An instrument track plays MIDI clips through an instrument plugin, such
as a synthesizer, and puts out audio. Its channel has three slot lists
in the :ref:`Track Inspector <track-inspector>`: :guilabel:`MIDI FX`,
which process the MIDI events of the clips and of the MIDI input,
:guilabel:`Instrument`, which holds the instrument, and
:guilabel:`Inserts`, which process the audio that the instrument
produces. The track has :ref:`lanes <track-lanes>`, automation and a
:ref:`piano roll <piano-roll>`, and it takes its notes from a MIDI
device (:ref:`track-inputs`).

An instrument track is created together with its instrument. Activating
an instrument plugin in the :ref:`Plugin Browser <plugin-browser>` adds
a track for it (:ref:`creating-tracks`).

Show/Hide Plugin UI
~~~~~~~~~~~~~~~~~~~

.. not-available::

   The instrument track of Zrythm 1 had a button that showed or hid the
   window of its instrument. The track header of Zrythm 2 has no such
   button yet. A click on the :guilabel:`Instrument` slot in the Track
   Inspector opens the plugin in the :ref:`Plugin Inspector
   <plugin-inspector-page>`, whose switch :guilabel:`Show UI` opens the
   window. The manual of Zrythm 1 describes the button at
   https://manual.zrythm.org/en/stable/tracks/track-types.html.

.. _audio-track:

Audio Track
-----------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   An audio track with a recorded clip in the timeline, and its Device
   Input section in the Track Inspector

An audio track records audio and plays audio clips. The inputs it
records from are chosen in its section :ref:`Device Input
<track-inputs>`, and the track also has the field :guilabel:`Timebase`,
which sets whether its clips follow the tempo map
(:ref:`track-properties`). It has :ref:`lanes <track-lanes>` and
automation.

.. _midi-track:

MIDI Track
----------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A MIDI track with a MIDI clip, a MIDI effect in its MIDI FX section
   and no meters

A MIDI track holds MIDI clips and puts out MIDI. Its channel takes MIDI
effects only, so it is the place for MIDI plugins such as an
arpeggiator. Its output can be routed to an :ref:`instrument track
<instrument-track>` or to a :ref:`MIDI group track <midi-group-track>`;
:ref:`mixing` describes routing. The track has :ref:`lanes
<track-lanes>`, a :ref:`piano roll <piano-roll>` and automation.

.. _audio-fx-track:

Audio FX Track
--------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   An audio FX track with a reverb in its Inserts, receiving a send from
   the track above it

An audio FX track receives audio from other tracks through
:ref:`channel sends <track-sends>` and runs its inserts on it. A common
use is one track with a reverb that several tracks send to, so that the
reverb is one signal that is mixed on its own.

.. _midi-fx-track:

MIDI FX Track
-------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A MIDI FX track receiving a send from the track above it, and its
   strip in the Mixer with a MIDI effect

A MIDI FX track does the same with MIDI. Other tracks send MIDI to it
through :ref:`channel sends <track-sends>`, and the MIDI effects on its
channel process the events. Its strip in the :ref:`Mixer <mixer>` lists
them.

.. _audio-group-track:

Audio Group Track
-----------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   An audio group track named Drums with three drum tracks routed to it,
   and its arrow for folding

Tracks route their audio to an audio group track directly, and the
inserts and the fader of the group act on the summed signal. The drum
tracks of a project can all route to one group named Drums, for example.
Audio group tracks are foldable: their arrow hides or shows the tracks
inside them, in the same way as a :ref:`folder track <folder-track>`.

.. _midi-group-track:

MIDI Group Track
----------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A MIDI group track with two MIDI tracks routed to it

A MIDI group track does the same for MIDI signals. Tracks route their
MIDI to it, and it is foldable like an audio group track.

.. _folder-track:

Folder Track
------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   A folder track with three tracks inside it, shown indented, next to a
   collapsed folder track

A folder track groups other tracks and carries no signal. It has no
channel, so it has no mute, solo, fader, inserts or sends, and it serves
to bring order into the tracklist. Tracks that are dropped on the middle
of a folder become its children and are shown indented under it
(:ref:`track-operations`), and the arrow of the folder hides or shows
them. Moving a folder moves its children, deleting one deletes them, and
duplicating one copies them.

.. _master-track:

Master Track
------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Master track in the tracklist, and its Fader section in the Track
   Inspector, which has no Sends section

Every track that puts out audio is routed to the master track when it is
added, and the master hands the summed audio to the
:ref:`Monitor Section <monitor-section>`, which sends it to the audio
device. Every project has one,
below the pinned tracks, and it cannot be added, deleted, copied or cut;
the context menu entries for those actions are disabled when it is
selected. It can be dragged to another position like any other track.
The master has a fader with mute and solo, inserts, automation and a
modulator rack, and it has no sends.

.. _chord-track:

Chord Track
-----------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The chord track with a chord clip and a scale in the timeline, and
   the label Scales in its header

The chord track holds the chords and the scales of the project. The
label :guilabel:`Scales` in its header marks the row of the scales in
the timeline. Every project has one chord track, named Chords and
pinned, and it cannot be deleted. Its output is MIDI and can be routed
to an :ref:`instrument track <instrument-track>` or a :ref:`MIDI group
track <midi-group-track>`; an instrument track then plays the chords.
:ref:`chords-scales` describes the chords and scales, and
:ref:`chord-editor` their editing.

.. _marker-track:

Marker Track
------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The marker track with its Start and End markers and a custom marker
   named Chorus

The marker track holds the markers of the project, which name positions
such as a verse or a chorus and can be jumped to. Every project has one
marker track, named Markers and pinned, with a marker named Start at the
beginning and a marker named End at bar 129. It cannot be deleted.
:ref:`loop-points-and-markers` describes the markers.
