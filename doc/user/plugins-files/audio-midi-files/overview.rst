.. SPDX-FileCopyrightText: © 2019, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

Supported Formats
=================

Zrythm first checks whether the file begins like a MIDI file. If it
does not, Zrythm tries the audio formats, which go by the extension of
the file name.

Audio
-----

The following audio formats are read on every platform: :abbr:`WAV
(Waveform Audio File Format)`, :abbr:`AIFF (Audio Interchange File
Format)`, :abbr:`FLAC (Free Lossless Audio Codec)`, Ogg Vorbis, Opus
and MP3. On macOS the formats of Core Audio are read as well, and on
Windows the Windows Media formats.

The audio is converted to the sample rate of the project when it is
imported, and a mono file becomes stereo.

MIDI
----

Zrythm reads :abbr:`SMF (Standard MIDI File)` files of type 0, type 1
and type 2 whose time is measured in ticks per quarter note. Files
with SMPTE timing are not supported.

Type 0
  An entire performance merged into a single track.
Type 1
  An entire performance in one or more tracks that are performed
  simultaneously.
Type 2
  Multiple arrangements, each having its own track and intended to be
  played in sequence.

The notes and the track names of a MIDI file are imported. The other
events of the file, such as controllers, tempo and time signature,
are not imported, and a track without notes is skipped.

The dialog :guilabel:`Import Files` offers filters for the extensions
:file:`.mid`, :file:`.midi`, :file:`.smf`, :file:`.wav`, :file:`.aif`,
:file:`.aiff`, :file:`.flac`, :file:`.ogg` and :file:`.mp3`.
