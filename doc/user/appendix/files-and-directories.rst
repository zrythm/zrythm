.. SPDX-FileCopyrightText: © 2019, 2027 Alexandros Theodotou <alex@zrythm.org>
.. SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _files-and-directories:

Files and Directories
=====================

Zrythm keeps its files in four places: the settings, the Zrythm user
path, the cache folder and the folder in which new projects are
created by default. A project has a folder of its own, which holds
everything the project needs (:ref:`project-folder`).

Where Zrythm Keeps Its Files
----------------------------

.. list-table::
   :header-rows: 1
   :widths: 20 28 30 22

   * - Place
     - GNU/Linux
     - Windows
     - macOS
   * - Settings
     - :file:`~/.config/Zrythm.org/Zrythm.conf`
     - the registry key
       :file:`HKEY_CURRENT_USER\\Software\\Zrythm.org\\Zrythm`
     - :file:`~/Library/Preferences/org.zrythm.Zrythm.plist`
   * - Zrythm user path
     - :file:`~/.local/share/Zrythm.org/Zrythm`
     - :file:`C:\\Users\\<user>\\AppData\\Roaming\\Zrythm.org\\Zrythm`
     - :file:`~/Library/Application Support/Zrythm.org/Zrythm`
   * - Cache folder
     - :file:`~/.cache/Zrythm.org/Zrythm`
     - :file:`C:\\Users\\<user>\\AppData\\Local\\Zrythm.org\\Zrythm\\cache`
     - :file:`~/Library/Caches/Zrythm.org/Zrythm`
   * - Folder for new projects
     - :file:`~/Documents/Zrythm`
     - :file:`C:\\Users\\<user>\\Documents\\Zrythm`
     - :file:`~/Documents/Zrythm`

:file:`~` stands for the home folder and :file:`<user>` for the name
of the account. The folder for new projects is the location that the
page :guilabel:`Create New Project` starts with; it changes to the
folder that was used for the last new project
(:ref:`creating-projects`). On GNU/Linux, the user path and the cache
folder follow the environment variables ``$XDG_DATA_HOME`` and
``$XDG_CACHE_HOME`` when they are set, and the settings follow
``$XDG_CONFIG_HOME``.

The Zrythm User Path
--------------------

The Zrythm user path is the folder where Zrythm keeps its data. The
Preferences dialog has no control for it (:ref:`preferences`).

.. list-table::
   :header-rows: 1
   :widths: 28 56 16

   * - Entry
     - Content
     - Written by
   * - :file:`device_setup.xml`
     - The audio and MIDI devices that are chosen in the device
       selector (:doc:`/configuration/device-setup`).
     - Zrythm
   * - :file:`templates`
     - The project templates of the user. Each subfolder that holds a
       project file is a template (:ref:`Templates <project-templates>`).
     - the user
   * - :file:`themes/icons`
     - Icon themes of the user. Zrythm adds the folder to the folders
       in which it looks for icons.
     - the user

The Cache Folder
----------------

The cache folder holds the plugin catalog, the log files and two
caches of the interface. The catalog and the caches are built again
when they are missing.

.. list-table::
   :header-rows: 1
   :widths: 34 66

   * - Entry
     - Content
   * - :file:`known_plugins.json`
     - The plugin catalog (:ref:`scanning-plugins`). The file is
       written when a scan finishes and read at the start. Removing it
       makes the next start scan every plugin again and forget the
       plugins that failed.
   * - :file:`log_YYYY-MM-DD_HH-mm-ss`
     - The log of one run, named with the date and the time of the
       start, without an extension. Each run writes a new file, and
       the files of earlier runs stay. When a log file reaches 10 MB,
       the log continues in a new file, and the five previous files of
       the run are kept. A bug report should contain the log
       (:doc:`/contributing/reporting-bugs`).
   * - :file:`qtshadercache`, :file:`qtpipelinecache`
     - Two folders whose names start with these words. Qt, the
       toolkit that the window of Zrythm is built with, keeps caches
       of the interface in them; the rest of each name is a code for
       the processor. With
       :option:`--user-data-dir <zrythm --user-data-dir>`, Zrythm
       points these caches to the :file:`cache` folder of the
       chosen folder instead.

The Settings
------------

The settings hold the Preferences (:ref:`preferences`), the list of
the recent projects, the layout of the panels and the folder for new
projects. They are stored in the place of the operating system that
the table above names: an INI file on GNU/Linux, the registry on
Windows and a property list on macOS.

:guilabel:`Reset All Preferences…` in the Preferences dialog restores
the Preferences only. The recent projects, the layout of the panels
and the folder for new projects stay as they are. To remove everything
that Zrythm stored, delete the settings, the Zrythm user path and the
cache folder while Zrythm is not running.

One Folder for Everything
-------------------------

The option :option:`--user-data-dir <zrythm --user-data-dir>` on the
command line keeps the settings, the data and the cache in one folder
of its own (:ref:`command-line`). Zrythm creates the folder when it
does not exist, with this layout:

.. code-block:: text

   ~/zrythm-test
   ├── data         the Zrythm user path
   ├── cache        the cache folder
   └── settings.ini the settings

The option does not move the folder for new projects.

Installed Files
---------------

Zrythm comes as an AppImage on GNU/Linux, as an installer on Windows
and as a disk image on macOS (:ref:`installers`). The files of Zrythm
stand in the following paths. In the AppImage they are relative to the
root of the image, and on Windows to the folder that is chosen during
the installation. On Windows the three program files carry the suffix
:file:`.exe`.

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Path
     - Content
   * - :file:`bin/zrythm`
     - The program.
   * - :file:`bin/zrythm-headless`
     - The host without a display (:ref:`command-line`).
   * - :file:`bin/plugin-scanner`
     - The program that reads the plugins during a scan
       (:ref:`scanning-plugins`).
   * - :file:`share/zrythm/scripting`
     - The file :file:`zrythm.d.ts` with the TypeScript declarations
       of the script interface and the file :file:`operations.json`
       with the list of the operations (:ref:`scripting-api`).
   * - :file:`share/zrythm/lv2-specs`
     - The LV2 specifications that Zrythm needs to read LV2 plugins.
       Zrythm checks at every start that the folder exists
       (:ref:`command-line`).
   * - :file:`share/zrythm/templates`
     - The project templates that come with Zrythm. The folder is
       empty.

An installation into the system registers Zrythm with the desktop on
GNU/Linux: the desktop entry
:file:`share/applications/org.zrythm.Zrythm.desktop`, the icon
:file:`share/icons/hicolor/scalable/apps/org.zrythm.Zrythm.svg`, the
MIME type :file:`share/mime/packages/org.zrythm.Zrythm-mime.xml`, the
AppStream file :file:`share/metainfo/org.zrythm.Zrythm.appdata.xml`,
the manual page :file:`zrythm.1` and a bash completion.

On macOS, the programs are inside the folder :file:`zrythm.app`: the
program and the host without a display in :file:`Contents/MacOS`, the
plugin scanner in :file:`Contents/Helpers/plugin-scanner.app`, and
the scripting files and the LV2 specifications in
:file:`Contents/Resources`. The folder :file:`share/zrythm/templates`
lies beside :file:`zrythm.app`.

The fonts, the metronome samples, the icon theme and the translations
are part of the executable, so no files of them are installed.
