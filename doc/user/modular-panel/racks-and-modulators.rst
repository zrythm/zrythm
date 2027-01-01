.. SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _modular-racks:

Racks and Modulators
====================

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The nodes of an instrument track in the Tracks scope: (1) the Track
   Processor node, (2) an instrument node, (3) a modulator in the rack
   of the track, (4) the Fader node, (5) a modulator of the global rack

The Modular panel groups modulators in racks. Every track except the
:ref:`folder track <folder-track>` and the :ref:`Marker track
<marker-track>` has a modulator rack, and the project has one global
rack. A rack has no processing of its own; it holds its modulators in
an order. The modulators of a track's rack appear as nodes among the
processors of the track in the Tracks scope. The modulators of the
global rack appear in both scopes.

A modulator in a track's rack receives the track's audio and MIDI at
its audio and MIDI inputs. The MIDI signal includes the notes of the
track's clips and the MIDI input of the track. A modulator in the global
rack receives the hardware MIDI inputs at its MIDI inputs. The audio
inputs of the global rack and every CV input have no source of their
own; they receive a signal through a connection
(:ref:`modular-connections`).

Node Cards
----------

The head of a node shows the name of its processor, a type label and,
for a processor of a track, the type of the track as a subtitle. A
built-in modulator of a track's rack has the type :guilabel:`Modulator`;
a plugin, including a modulator that is not built in, has the type
:guilabel:`Plugin`; and the Track Processor and the Fader have the type
:guilabel:`Processor`. A modulator of the global rack has the type
:guilabel:`Global`, a collapsed track node shows the track type, and a
hardware node has the type :guilabel:`Hardware`.

Every port of a node is a row with its label and a dot at the outer
edge. The color of the dot gives the signal type: green for audio, blue
for MIDI, yellow for CV, and the accent color for a parameter. Inputs
stand in the left column and outputs in the right column. The ordinary
parameters of a processor are not shown on its node; a parameter
appears there as a slot once it has a connection
(:ref:`modular-connections`).

The node menu of a rack member shows or hides its plugin window
(:ref:`plugin-window`), which holds the ordinary parameters of the
plugin. A built-in modulator also shows its controls in its node
(:ref:`modular-built-in-modulators`).

Adding a Modulator
------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Add Modulator menu: (1) the built-in modulators, (2) the
   separator, (3) other modulators with their format

The :guilabel:`Add Modulator` button opens a menu of modulators. The
built-in modulators come first, with the format :guilabel:`Built-in` at
the right of each row, and the other modulators follow below a separator
with their format at the right. The entries of each part are sorted by
name. A click adds the modulator to the end of the rack of the current
scope: the rack of the track in the Tracks scope, or the global rack in
the Global scope. When the track in the Tracks scope has no rack, the
modulator goes into the global rack.

The import action of a row in the :ref:`Plugin Browser <plugin-browser>`
and a double click on the row put a modulator into the global rack
without creating a track. A modulator dropped on a track in the
tracklist or in the timeline goes into the rack of that track, and one
dropped below the last track goes into the global rack. A track without
a rack refuses the drop.

Removing and Duplicating
------------------------

A right click on a node of a rack opens the node menu. The menu holds
:guilabel:`Remove From Rack`, :guilabel:`Duplicate in Rack`, and
:guilabel:`Show Plugin Window` or :guilabel:`Hide Plugin Window`,
depending on whether the window is shown. A node that is not a rack
member has no menu, and the status line reads :guilabel:`This node is
not a rack member.`.

:guilabel:`Remove From Rack` removes the modulator and its connections
from the rack, and undo restores them. :guilabel:`Duplicate in Rack`
puts a copy of the modulator into the same rack after it. Adding,
removing and duplicating a modulator are undo steps.

.. _modular-built-in-modulators:

Built-in Modulators
-------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   Modulator nodes with their inline controls: (1) Macro, (2) LFO, (3)
   Envelope Follower, (4) ADSR, (5) Math

Zrythm comes with six modulators. Five of them show their controls in
the node; :guilabel:`MIDI to CV` has no parameters and shows its ports
only. The plugin window of a built-in modulator shows its parameters in
the generic list.

.. list-table:: The built-in modulators
   :header-rows: 1
   :widths: 18 16 20 46

   * - Modulator
     - Inputs
     - Outputs
     - Controls
   * - :guilabel:`Macro`
     - :guilabel:`CV In`
     - :guilabel:`CV Out`
     - :guilabel:`Macro` knob, 0 to 100 percent
   * - :guilabel:`LFO`
     - none
     - :guilabel:`CV Out`
     - :guilabel:`Sync`, a waveform list, and a rate knob or a division
       list
   * - :guilabel:`Envelope Follower`
     - :guilabel:`Audio In`
     - :guilabel:`CV Out`
     - :guilabel:`Attack` and :guilabel:`Release` knobs
   * - :guilabel:`MIDI to CV`
     - :guilabel:`MIDI In`
     - :guilabel:`Pitch`, :guilabel:`Gate`, :guilabel:`Velocity`
     - none
   * - :guilabel:`ADSR`
     - :guilabel:`MIDI In`
     - :guilabel:`CV Out`
     - :guilabel:`A`, :guilabel:`D`, :guilabel:`S` and :guilabel:`R`
       knobs
   * - :guilabel:`Math`
     - :guilabel:`A In`, :guilabel:`B In`
     - :guilabel:`CV Out`
     - :guilabel:`A op B` list

:guilabel:`Macro` has a CV input and a CV output. With a signal at
:guilabel:`CV In`, the output is the signal scaled by the value of the
:guilabel:`Macro` knob. Without a signal at the input, the output is
the value of the knob.

:guilabel:`LFO` outputs a waveform between 0 and 1. The waveform list
offers Sine, Triangle, Saw and Square. With :guilabel:`Sync` checked,
the LFO follows the timeline and completes one cycle per division, from
1/1 to 1/32. With Sync unchecked, the rate knob sets the frequency from
0.1 to 20 Hz.

:guilabel:`Envelope Follower` follows the level of the audio at
:guilabel:`Audio In`. :guilabel:`Attack` sets the time it takes to
follow a rise from 1 ms to 1 s, and :guilabel:`Release` the time it
takes to follow a fall from 10 ms to 5 s. The output lies between 0 and
1.

:guilabel:`MIDI to CV` needs no controls. It turns the most recently
played note at :guilabel:`MIDI In` into three signals: :guilabel:`Pitch`
is the note number scaled to between 0 and 1, :guilabel:`Gate` is 1
while the note is held, and :guilabel:`Velocity` is the velocity scaled
to between 0 and 1. When notes overlap, the most recent note wins.

:guilabel:`ADSR` turns the notes at :guilabel:`MIDI In` into an envelope
between 0 and 1 at :guilabel:`CV Out`. A note-on starts the attack from
the current level, the envelope then falls to the sustain level and
stays there while the note is held, and a note-off starts the release.
The knobs :guilabel:`A`, :guilabel:`D`, :guilabel:`S` and
:guilabel:`R` set the four stages. When notes overlap, the most recent
note wins.

:guilabel:`Math` combines the signals at :guilabel:`A In` and
:guilabel:`B In` with the operation chosen in the :guilabel:`A op B`
list: Add, Subtract, Multiply, Average, Minimum, Maximum or Invert A.
Invert A ignores the signal at :guilabel:`B In`. An input with no
connection counts as zero, and the output lies between 0 and 1.

Other Modulators
----------------

Any plugin with a CV output is a modulator (:ref:`plugin-types`). The
other entries of the :guilabel:`Add Modulator` menu are the installed
modulators that are not built in, each with its format at the right of
the row. A modulator that is not built in has no inline controls; its
parameters are in its plugin window (:ref:`plugin-window`).
