.. SPDX-FileCopyrightText: © 2019, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _export-audio-and-midi:

The Export Dialog
=================

Zrythm exports a project as one audio file, the mixdown. The command
is :menuselection:`File --> Export…` in the :ref:`menu bar <menus>`,
and it has no shortcut. It opens the dialog :guilabel:`Export As...`
with two pages, :guilabel:`Audio` and :guilabel:`MIDI`.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Export dialog with the Audio page: (1) the tabs Audio and MIDI,
   (2) the fields Title, Artist and Genre, (3) the rows Format, Bit
   Depth, Dither, Filename Pattern and Mixdown or Stems, (4) the rows
   Time Range and Custom Time Range, (5) the list Track Selection, (6)
   the row Output, (7) the buttons Export and Cancel

The button :guilabel:`Export` starts the export. The rows of the dialog
have no effect on it yet; :ref:`Controls Without a Function
<export-controls>` lists them.

Exporting the Mixdown
---------------------

:guilabel:`Export` starts the same export on both pages and leaves the
dialog open. A progress dialog appears. Its label reads
:guilabel:`Exporting audio...` at first, then :guilabel:`Rendering to
audio...` while the project is rendered, and :guilabel:`Writing audio
file...` while the file is written. A bar and a percentage show the
progress.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The progress dialog of an export: (1) the label of the current
   step, (2) the progress bar, (3) the percentage, (4) the button
   Cancel

Playback pauses while the export runs, and continues at the same
position afterwards if it was playing. The progress dialog
closes when the export is done, and Zrythm shows no message.
:guilabel:`Cancel` closes the Export dialog.

The Exported File
-----------------

The file goes into the folder :file:`exports` of the project
(:ref:`The Project Folder <project-folder>`). Its name is the title of
the project followed by ``- Mixdown.wav``, as in ``My Song- Mixdown.wav``.
It is a WAV file with two channels and 16 bits per sample, at the
sample rate of the audio device that Zrythm uses.

.. code-block:: text

    MyProject
    └── exports
        ├── stems                 stays empty
        └── MyProject- Mixdown.wav

What the Export Contains
------------------------

The export renders the project from the :guilabel:`Start` marker to
the :guilabel:`End` marker of the :ref:`Marker track <marker-track>`.
A new project has its End marker at bar 129, so the export of a new
project covers 128 bars. Moving the End marker changes where the
export stops, and moving the Start marker changes where it begins
(:ref:`Markers
<playback-and-recording/loop-points-and-markers:Markers>`). The loop
range is not used.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Marker track with the Start marker at the beginning and the End
   marker at the end of the song: (1) the Start marker, (2) the End
   marker

The file holds the output of the :ref:`Master track <master-track>`,
after its inserts and its fader, before the :ref:`Monitor Section
<monitor-section>`. The monitor volume, mono, dim, mute and listen are
not in the file, and the metronome is not in it either. Mute and solo
act as in playback (:ref:`signal-flow`): a muted track is silent in
the file, and while a track is soloed every other track except the
master is silent. The sends before the fader of a muted or silenced
track still carry its signal to their destinations.

When a plugin on the way to the :ref:`Master track <master-track>` adds
latency to its output, the file starts with a silence that is as long
as the largest latency of these plugins, followed by the audio of the
range. The render stops at the End marker, so audio that would ring
out past it is not in the file.

Cancelling and Failures
-----------------------

:guilabel:`Cancel` in the progress dialog stops the export. A cancel
while the label reads :guilabel:`Rendering to audio...` leaves no file.

When the export cannot start, a message box shows the text
:guilabel:`Export Failed` and the reason. This happens when another
export is still running.

.. _export-controls:

Controls Without a Function
---------------------------

The rows of both pages have no effect on the exported file yet, because
none of them is connected to the export. The fields
:guilabel:`Title`, :guilabel:`Artist` and :guilabel:`Genre` are shared
by the two pages: text typed on one page appears on the other.

.. list-table:: The rows of the Audio page
   :header-rows: 1
   :widths: 30 70

   * - Row
     - Control
   * - :guilabel:`Title`
     - A text field that starts with the text ``Title``
   * - :guilabel:`Artist`
     - A text field that starts with the text ``Artist``
   * - :guilabel:`Genre`
     - A text field that starts with the text ``Genre``
   * - :guilabel:`Format`
     - A list with WAV, FLAC, OGG Vorbis and MP3
   * - :guilabel:`Bit Depth`
     - A list with 16, 24 and 32
   * - :guilabel:`Dither`
     - A switch that starts off
   * - :guilabel:`Filename Pattern`
     - A list with ``{title}``, ``{artist} - {title}``,
       ``{track} - {title}`` and ``Custom...``
   * - :guilabel:`Mixdown or Stems`
     - A list with Mixdown and Stems
   * - :guilabel:`Time Range`
     - A list with Song Start, Loop and Custom
   * - :guilabel:`Custom Time Range`
     - Two fixed fields that show ``0:0:0`` and ``4:0:0``
   * - :guilabel:`Track Selection`
     - A list of ten rows named Track 1 to Track 10, each with a check
       box
   * - :guilabel:`Output`
     - The fixed text ``Output will be saved to:
       /path/to/export/file.wav``

The MIDI page repeats Title, Artist, Genre, Filename Pattern, Mixdown
or Stems, Time Range and Custom Time Range with the same controls. Its
rows Format, Track Selection and Output show other entries and texts,
and Export Lanes as Tracks exists only on this page.

.. list-table:: The rows of the MIDI page that differ from the Audio page
   :header-rows: 1
   :widths: 30 70

   * - Row
     - Control
   * - :guilabel:`Format`
     - A list with Type 0 and Type 1
   * - :guilabel:`Export Lanes as Tracks`
     - A switch that starts off
   * - :guilabel:`Track Selection`
     - A list of five rows named MIDI Track 1 to MIDI Track 5, each
       with a check box
   * - :guilabel:`Output`
     - The fixed text ``Output will be saved to:
       /path/to/export/file.mid``

MIDI
----

.. not-available::

   Zrythm 1 exported the project or a part of it as a MIDI file.
   Zrythm has the page :guilabel:`MIDI` with the rows for it, and the
   :guilabel:`Export` button of the dialog starts the audio export, so
   no MIDI file is written. The manual of Zrythm 1 describes the export
   at
   https://manual.zrythm.org/en/stable/exporting/audio-and-midi.html.

Stems
-----

.. not-available::

   Zrythm 1 exported each selected track in its own file. The dialog
   has the entry :guilabel:`Stems` in the row :guilabel:`Mixdown or
   Stems`, and the export always writes the mixdown, so the folder
   :file:`exports/stems` stays empty. Bouncing a track to audio, which
   Zrythm 1 offered in the context menu of a track, is not ported
   either; :ref:`Entries of the Zrythm 1 Context Menu
   <tracks/track-operations:Entries of the Zrythm 1 Context Menu>`
   lists the missing entries. The manual of Zrythm 1 describes the
   stems at
   https://manual.zrythm.org/en/stable/exporting/audio-and-midi.html.
