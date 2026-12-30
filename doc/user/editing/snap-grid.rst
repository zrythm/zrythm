.. SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _snap-grid:

Snap Grid and Object Length
===========================

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The snap grid button in the toolbar, with the Snap/Grid Settings
   dialog open next to it: (1) the button with the current setting,
   (2) the group Position Snap, (3) the group Default Object Length

Whatever is moved, created or cut in the timeline and in the clip editors
lands on the snap grid while snapping is switched on. The grid is set in
the Snap/Grid Settings dialog, which opens from the snap grid button of
the :ref:`toolbar <main-toolbar>`. The label of the button shows the
current setting, and :kbd:`Shift` suspends the snapping while it is
held. The dialog is modal and closes with its Close button, with
:kbd:`Esc` or with a click outside of it.

There are two grids with separate settings: one for the timeline, whose
button sits in the main toolbar, and one for the clip editors, whose
button sits in the toolbar of the editor (:ref:`editor-header`). Both
open the same dialog.

.. _position-snap:

Position Snap
-------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The group Position Snap of the dialog: (1) Snap to Grid,
   (2) Adaptive Snap, (3) Snap Length, (4) Note Type, (5) Keep Offset,
   (6) Snap to Events

:guilabel:`Snap to Grid` switches the snapping on or off; the button
shows the text Off when it is off. :guilabel:`Snap Length` sets the
distance between the snap points, from Bar to 1/128, and
:guilabel:`Note Type` makes the lengths triplets, two thirds of the
note, or dotted, one and a half times the note. Snap points always land
on a change of time signature, and a position before the start of the
timeline snaps to the start.

:guilabel:`Adaptive Snap` makes the snap length follow the detail of the
visible grid instead of the fixed length: sixteenths when sixteenths are
visible, the beat when beats are visible, and the bar otherwise. The two
combinations of the length and the note type are disabled then.

:guilabel:`Keep Offset` keeps the distance of each object from the snap
point on its left when it is moved, so that a note set a little after a
beat stays after it.

:guilabel:`Snap to Events` snaps to other objects near the pointer when
one is closer than a snap length.

The switches other than :guilabel:`Snap to Grid` are enabled only while
snapping to the grid is on.

In the current version, adaptive snap snaps to bars at every zoom level,
because the view does not report yet which grid lines are visible, and
Snap to Events has no effect, because no objects are supplied to the
grid yet.

.. _default-object-length:

Default Object Length
---------------------

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The group Default Object Length of the dialog: (1) Length Type, with
   Link to snap selected, (2) Custom Length and Custom Type, shown here
   for the choice Custom

:guilabel:`Length Type` sets the length of the objects that the Pencil
tool paints (:ref:`edit-tools`). :guilabel:`Link to snap` takes the snap
length. :guilabel:`Last object` takes the length of the object created
last, and :guilabel:`Custom` takes the length and the note type chosen
in the two fields below, which are shown for this choice only.

In the current version, the setting applies to painting only. A clip
created by a click or a double click is always 3840 ticks long, one bar
in 4/4, and a MIDI note 480 ticks, an eighth, whatever the length type
says, and the drag that follows the creation sets the real length
(:ref:`creating-clips`). The length of the last created object is not
recorded yet, so Last object gives the same two lengths.

Defaults and Saving
-------------------

Both grids snap to 1/4 in the normal note type by default, with adaptive
snap, keep offset and snap to events switched off and with the length
type Link to snap. The Custom Length field starts at Bar for the
timeline and at 1/8 for the editors.

The snap length, the note type, adaptive snap, the length type, snap to
grid, keep offset and snap to events are saved with the project. The
custom length and its note type are not saved.
