.. SPDX-FileCopyrightText: © 2020, 2022, 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _scanning-plugins:

Scanning for Plugins
====================

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The page Plugins of the Preferences while a scan runs: (1) the
   button Scanning…, (2) the file that is being scanned

Zrythm scans the system for plugins every time it starts. The scan
runs in the background while the project selection is shown, which
says :guilabel:`Scanning Plugins...`, and the Plugin Browser fills as
plugins are found. The Plugin Browser shows no sign of a running
scan. During a scan, the page :guilabel:`Plugins` of the
:ref:`preferences <configuration/preferences:Preferences>` names the
file that is being scanned.

Formats
-------

Zrythm hosts CLAP, :term:`VST3` and :term:`LV2` plugins itself.
:term:`LADSPA` plugins are hosted on GNU/Linux and Audio Unit plugins
on macOS. The format of a plugin is shown in the Plugin Browser, which
can filter the list by format.

The plugins that ship with Zrythm have the format Built-in. They are
always available and are never scanned: the effects Compressor, Cubic
Distortion, Flanger, Gate Stereo, Highpass Filter, Lowpass Filter,
Parametric EQ, Peak Limiter, Phaser, Smooth Delay, Wah4, White Noise
and Zita Rev1, the instrument Triple Synth, and the modulators ADSR,
Envelope Follower, LFO, Macro, Math and MIDI to CV.

.. not-available::

   Zrythm 1 hosted :term:`VST2`, :term:`DSSI`, :term:`SFZ` and
   :term:`SF2` plugins as well. Zrythm 2 does not scan or load them.
   The manual of Zrythm 1 describes them at
   https://manual.zrythm.org/en/stable/plugins-files/plugins/scanning.html.

How a Scan Runs
---------------

Every plugin file is opened in a separate program, the plugin
scanner, so that a plugin which crashes while it is being read cannot
take Zrythm down with it. The scanner has six seconds for each file.
A file that fails, crashes or takes longer is put on a list of failed
plugins and is skipped by the following scans. Zrythm shows no
message for such a file, and the reason is written to the log only.

The scan is incremental: a plugin whose file has not changed since the
last scan is not read again. The button :guilabel:`Rescan All` in the
group :guilabel:`Scanning` on the page :guilabel:`Plugins` of the
:ref:`preferences <configuration/preferences:Preferences>` scans
every file again, clears the list of failed plugins and drops the
plugins that are no longer found.

Two environment variables affect the scan.
:envvar:`ZRYTHM_SKIP_PLUGIN_SCAN` skips scanning altogether, and
:envvar:`ZRYTHM_PLUGIN_SCANNER_PATH` points Zrythm to another scanner
program.

The Plugin Catalog
------------------

Zrythm remembers the plugins it found in the file
:file:`known_plugins.json` in its cache directory
(:ref:`appendix/files-and-directories:Cached Plugin Descriptors`). The
file is written when a scan finishes and read at startup, so the
plugins of the last scan are listed as soon as Zrythm starts. A
plugin whose file no longer exists is dropped when the file is read,
and a plugin that is known by an identifier instead of a file, as
Audio Unit plugins are, stays until the next full rescan. Removing
the file makes the next start scan every plugin again and forget the
failed ones.

Search Paths
------------

The group :guilabel:`Search Paths` on the page :guilabel:`Plugins` of
the :ref:`preferences <configuration/preferences:Preferences>` holds
the extra folders that are scanned: :guilabel:`LV2 Paths`,
:guilabel:`VST3 Paths`, :guilabel:`CLAP Paths` and, on macOS,
:guilabel:`Audio Unit Paths`. The button :guilabel:`Edit…` of a row
opens a dialog with :guilabel:`Add Folder…`, a :guilabel:`Remove`
button for each folder, and :guilabel:`Save`. The dialog notes that
the default locations are always scanned in addition to these folders.
The folders are read when a scan starts, so a change takes effect
with the next scan.

.. list-table:: The default plugin locations
   :header-rows: 1
   :widths: 12 28 28 32

   * - Format
     - Windows
     - macOS
     - GNU/Linux
   * - LV2
     - :file:`C:\\Program Files\\Common Files\\LV2`
     - :file:`/Library/Audio/Plug-Ins/LV2` and
       :file:`~/Library/Audio/Plug-Ins/LV2`
     - :file:`~/.lv2`, :file:`/usr/lib/lv2` and
       :file:`/usr/local/lib/lv2`
   * - VST3
     - :file:`C:\\Program Files\\Common Files\\VST3`
     - :file:`/Library/Audio/Plug-Ins/VST3` and
       :file:`~/Library/Audio/Plug-Ins/VST3`
     - :file:`~/.vst3`, :file:`/usr/lib/vst3` and
       :file:`/usr/local/lib/vst3`
   * - CLAP
     - :file:`C:\\Program Files\\Common Files\\CLAP` and
       :file:`C:\\Program Files (x86)\\Common Files\\CLAP`
     - :file:`/Library/Audio/Plug-Ins/CLAP` and
       :file:`~/Library/Audio/Plug-Ins/CLAP`
     - :file:`~/.clap`, :file:`/usr/lib/clap` and
       :file:`/usr/local/lib/clap`
   * - Audio Unit
     -
     - :file:`/Library/Audio/Plug-Ins/Components` and
       :file:`~/Library/Audio/Plug-Ins/Components`
     -
   * - LADSPA
     -
     -
     - :file:`/usr/lib/ladspa` and :file:`/usr/local/lib/ladspa`

A build that uses another library directory, such as :file:`lib64`,
scans that directory as well, and Zrythm scans the plugin folders of
its own installation.

An entry can contain environment variables: :file:`${VAR}` on every
platform, :file:`$VAR` on GNU/Linux and macOS, and :file:`%VAR%` on
Windows. An entry that expands to several paths separated by the list
separator of the system is split into those paths.

A Flatpak build scans :file:`/app/lib/lv2` and the plugin folders of
the `Linux Audio base extension`_ instead of the system folders, so
plugins that are installed outside the Flatpak are not found.

.. _Linux Audio base extension: https://github.com/flathub/org.freedesktop.LinuxAudio.BaseExtension
