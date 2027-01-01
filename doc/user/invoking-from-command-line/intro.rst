.. SPDX-FileCopyrightText: © 2020, 2023, 2027 Alexandros Theodotou <alex@zrythm.org>
.. SPDX-FileCopyrightText: © 2024 Ikem Krueger
.. SPDX-License-Identifier: GFDL-1.3-invariants-or-later
   This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _command-line:

.. program:: zrythm

Command Line
============

Zrythm can be started from a terminal. The command line names a
project to open or to create, a script to run, and a few options that
change where Zrythm keeps its data and when it quits. A second program,
:program:`zrythm-headless`, does the same work without a window. This
page lists the options and shows what each one does.

Starting Zrythm
---------------

The two programs of this page lie in the :file:`bin` folder of the
installation: :program:`zrythm` with the window and
:program:`zrythm-headless` without. On Windows the first one is
:file:`bin\\zrythm.exe` inside the installation folder. On macOS both
are inside the application bundle of Zrythm, under
:file:`Contents/MacOS`. The AppImage for GNU/Linux passes every
argument on to :program:`zrythm`, so the options on this page are
given to the AppImage file.

Without options, Zrythm shows the startup window
(:ref:`opening-projects`). With a project on the command line, it
loads that project at once. The progress dialog appears while the
project loads. Then the project window opens and the startup window is
hidden. The pages of the first start are left out then. When the
project cannot be opened, the dialog :guilabel:`Project Loading Failed`
names the reason, and the startup window stays open with the page
:guilabel:`Open a Project`.

A project is given as its folder or as its :file:`project.zpj` file,
as an argument on its own or with the option :option:`--project`:

.. code-block:: text

   zrythm ~/Songs/my-song
   zrythm --project ~/Songs/my-song/project.zpj

Zrythm needs an open audio device to open or to create a project. On a
machine without one, the option :option:`--dummy` puts a dummy audio
device in its place.

Started from a terminal, Zrythm prints its version and a short
copyright notice there. It also writes its log to the terminal and to
a file in the cache folder of the
:ref:`Zrythm user path <configuration/preferences:Zrythm User Path>`.

Options
-------

The option :option:`--help` prints this list with a short description
of each option. An option that takes a value takes it as the argument
that follows or after an equals sign, as in ``--project=path``. A
relative path is taken from the working directory.

.. option:: -h, --help

   Print the options and exit. ``--help-all`` also lists the options
   that Qt adds. Qt is the toolkit that the window of Zrythm is built
   with.

.. option:: -v, --version

   Print the name and the version on one line and exit.

.. option:: --project <project>

   Open the project. The value is the folder of the project or its
   :file:`project.zpj` file.

.. option:: --new-project <directory>

   Create a project named ``Untitled Project`` in the directory, then
   open it.

.. option:: --new-project-with-template <directory>

   Create the new project from the project in the directory. The option
   is used together with :option:`--new-project`.

.. option:: --script <file>

   Run the JavaScript file once the project is loaded. A project must
   be given with :option:`--new-project`, :option:`--project` or a
   project argument.

.. option:: --user-data-dir <directory>

   Keep the settings, the data and the caches in the directory instead
   of the folders of the operating system.

.. option:: --dummy

   Start without an audio or MIDI device. A dummy audio device takes
   the place of the audio device.

.. option:: --quit-after-startup

   Quit five seconds after startup. The exit status is 0 when the work
   of the command line succeeded and 1 when it failed.

:option:`--help` and :option:`--version` print their text and end
Zrythm with the exit status 0, before a window opens or a project is
loaded. :program:`zrythm-headless` takes the same options. The section
:ref:`The Host Without a Display <invoking-from-command-line/intro:The
Host Without a Display>` lists where its behavior differs.

Rules for the Options
---------------------

The command line is checked before Zrythm opens a window. A command
line that breaks a rule ends at once. Zrythm prints a message to
standard error that starts with ``Zrythm:``, and it ends with the exit
status 1.

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Command line
     - Message
   * - An option that Zrythm does not know
     - ``Unknown option '<option>'.``
   * - An option without its value
     - ``Missing value after '<option>'.``
   * - ``--script`` given more than once
     - ``Give --script only once.``
   * - ``--script`` with an empty value
     - ``Option --script needs a file.``
   * - ``--script`` without a project
     - ``Option --script needs --new-project, --project or a project.``
   * - ``--project`` given more than once
     - ``Give --project only once.``
   * - ``--project`` with an empty value
     - ``Option --project needs a project.``
   * - A project argument with an empty value
     - ``A project argument cannot be empty.``
   * - ``--project`` together with a project argument
     - ``A project argument cannot be used together with --project.``
   * - ``--new-project`` given more than once
     - ``Give --new-project only once.``
   * - ``--new-project-with-template`` given more than once
     - ``Give --new-project-with-template only once.``
   * - ``--new-project`` with an empty value
     - ``Option --new-project needs a directory.``
   * - ``--project`` together with ``--new-project``
     - ``Options --project and --new-project cannot be used together.``
   * - A project argument together with ``--new-project``
     - ``A project argument cannot be used together with --new-project.``
   * - ``--new-project-with-template`` without ``--new-project``
     - ``Option --new-project-with-template needs --new-project.``
   * - ``--new-project-with-template`` with an empty value
     - ``Option --new-project-with-template needs a directory.``
   * - ``--user-data-dir`` given more than once
     - ``Give --user-data-dir only once.``
   * - ``--user-data-dir`` with an empty value
     - ``Option --user-data-dir needs a directory.``

A value that is empty or has only blanks is refused by the rule that
asks for a value. For the rules that allow an option only once, the
option still counts as given. The rules do not check whether a file or
a folder exists. A project that cannot be opened and a folder that
cannot be written are reported after the start.

Creating a Project
------------------

The option :option:`--new-project` creates a project and opens it:

.. code-block:: text

   zrythm --new-project ~/Songs

The new project lies in the folder :file:`Untitled Project` inside the
given directory. The command above creates
:file:`~/Songs/Untitled Project/project.zpj`. The project has the
content of a blank project (:ref:`Creating a Project
<creating-projects>`). Its name can be changed later with :ref:`Save As
<project-save-as>`.

The creation fails when a project named ``Untitled Project`` already
exists in the directory, when a folder of that name holds other files,
or when the folder for the project cannot be created. Zrythm then
reports the reason in the dialog :guilabel:`Project Loading Failed`,
and what exists in the directory stays as it is.

With :option:`--new-project-with-template`, the new project takes its
content from the project in the given directory, in the same way as a
project that is created from a template on the page
:guilabel:`Create New Project` (:ref:`Templates <project-templates>`).
The directory has to be a project folder, so it must exist and hold a
:file:`project.zpj` file. The project in the directory stays as it is.

.. code-block:: text

   zrythm --new-project ~/Songs --new-project-with-template ~/Templates/band

Running a Script
----------------

The option :option:`--script` runs a JavaScript file against the
project once the project is loaded:

.. code-block:: text

   zrythm ~/Songs/my-song --script add-tracks.js --quit-after-startup

The script changes the project through the operations of the project,
so every change can be undone. It can wait for work that takes time,
such as a save. The chapter :ref:`scripting` is dedicated to scripting.

In the window of Zrythm, the end of the script is reported in a
notification. :guilabel:`Script Finished` means that it ran to its
end. :guilabel:`Script Failed` shows the line and the reason when the
script threw an error, and the reason when it was stopped.
:guilabel:`Script Not Run` means that Zrythm refused it. A file that
cannot be read gives :guilabel:`Script File Not Read`. The file has
to be text in UTF-8 encoding. A script is stopped when its steps take
more than five seconds together or when one wait takes more than
thirty seconds.

The window stays open after the script, unless the script ends Zrythm
with the operation ``app.quit``. With :option:`--quit-after-startup`,
Zrythm quits five seconds after the project was loaded, and a script
that is still running then delays the quit until it has ended. The
exit status is 0 when the script ran to its end. It is 1 when the
script failed, was stopped, was refused or could not be read.

Keeping Data in One Folder
--------------------------

The option :option:`--user-data-dir` keeps everything that Zrythm
stores outside the projects in one folder: the settings, the data and
the caches. Zrythm creates the folder when it does not exist, with the
subfolders :file:`data` and :file:`cache`, and stores the settings in
the file :file:`settings.ini` in it. The section
:ref:`Zrythm User Path <configuration/preferences:Zrythm User Path>`
lists what Zrythm stores by default and where.

.. code-block:: text

   zrythm --user-data-dir ~/zrythm-test

A second folder makes it possible to try a configuration without
changing the stored one, or to start a test with default settings.
When the folder cannot be created, Zrythm reports it at the start in
the dialog :guilabel:`Fatal Error` and ends with the exit status 1.

Running Without Audio Hardware
------------------------------

The option :option:`--dummy` starts Zrythm without opening an audio
or MIDI device. A dummy audio device with a fixed sample rate and
buffer size takes the place of the audio device, so Zrythm runs on a
machine without sound hardware and in a test that must not depend on
the devices of the machine. No MIDI device is opened in that mode,
and the device selector is switched off. The section
:ref:`Running Without a Device <configuration/device-setup:Running
Without a Device>` has the details.

Quitting After Startup
----------------------

The option :option:`--quit-after-startup` makes Zrythm quit by itself:
five seconds after the project of the command line is loaded or
created, or its loading or creation failed, and five seconds after the
start when no project was requested. The option is meant for work that
runs on its own, such as a script or a test that opens a project.

The exit status is 0 when everything succeeded. It is 1 when the
project could not be loaded or created, when the script did not run to
its end, when startup did not finish within 60 seconds, or when a quit
gave up after waiting 30 seconds for work in progress, such as a save.
Without the option, Zrythm stays open until it is closed.

The Host Without a Display
--------------------------

:program:`zrythm-headless` opens or creates the project of the command
line without showing a window. It takes the same options as
:program:`zrythm`, and it needs a project. Without :option:`--project`,
a project argument or :option:`--new-project` it prints a message and
ends with the exit status 1.

.. code-block:: text

   zrythm-headless --new-project ~/Songs --script add-tracks.js

The host always uses the dummy audio and MIDI hardware, so the option
:option:`--dummy` has no effect there. It runs the script of
:option:`--script`, and it serves the MCP endpoint of the project, so
a client can connect to the host as it can to Zrythm with a window.
The MCP server uses the tokens of ``ZRYTHM_MCP_TOKEN``, or the
settings of the Preferences dialog when the variable is not set
(:ref:`preferences <configuration/preferences:Preferences>`).

The run ends at the end of the script, five seconds after startup with
:option:`--quit-after-startup`, or when a script or a client calls the
operation ``app.quit``. Without a script and without
:option:`--quit-after-startup`, the run lasts until that happens.

The host writes its log to standard output and to the log file. Every
run has 60 seconds to finish startup, with or without
:option:`--quit-after-startup`. The exit status is 0 when the work
succeeded. It is 1 when the project could not be loaded or created,
when a save failed, when the script did not run to its end, when
startup did not finish in time, or when a quit gave up waiting.

Checking the Installation
-------------------------

Zrythm ships the LV2 specifications that it needs to read LV2 plugins.
At every start it checks that their folder exists and holds at least
one specification. A specification is a folder whose name ends in
``.lv2``. When the check fails, Zrythm reports an incomplete
installation and does not start.

The option ``--verify-installation`` runs this check alone and ends:

.. code-block:: text

   zrythm --verify-installation

The check prints ``installation OK`` when the files are in place.
Otherwise it prints ``installation check failed:`` and the reason on
standard error, and the exit status is 1. The check needs no window,
so it also works on a system where Zrythm does not start. The option is
not listed in :option:`--help`, and the other options are ignored when
it is on the command line.

Environment Variables
---------------------

Zrythm reads the following variables of the environment. They are set
in the shell before the program starts, for example with
``ZRYTHM_SKIP_PLUGIN_SCAN=1 zrythm``, or in the environment of a
script that starts Zrythm.

.. envvar:: ZRYTHM_DSP_THREADS

   The number of threads that compute the audio graph in addition to
   the main thread. The default is the number of CPU cores of the
   machine minus two, and at most 126. The number cannot be negative.

.. envvar:: ZRYTHM_SKIP_PLUGIN_SCAN

   When the variable is set, whatever its value, Zrythm does not scan
   for plugins. It works with the plugins of its catalog from the last
   scan, and :guilabel:`Rescan All` does nothing
   (:ref:`scanning-plugins`).

.. envvar:: ZRYTHM_FATAL_DIALOG

   When the variable has the value ``0``, :program:`zrythm` reports a
   fatal error at the start without a dialog. The error is written to
   the terminal, and to the log file when the log was started already.
   Then Zrythm ends, so a start that fails does not wait for a click.
   The variable is not read by :program:`zrythm-headless`.

.. envvar:: ZRYTHM_PLUGIN_SCANNER_PATH

   The path of the program that scans the plugins in a process of its
   own. By default it is the program :program:`plugin-scanner` next to
   :program:`zrythm`, or on macOS the program of that name inside
   :file:`Contents/Helpers/plugin-scanner.app` of the application
   bundle (:ref:`scanning-plugins`).

.. envvar:: ZRYTHM_MCP_TOKEN

   The access tokens of the MCP server, as entries ``name:grant:secret``
   separated by semicolons. The grant is ``query``, ``control`` or
   ``full``, like the three grants on the page :guilabel:`Integrations`.
   When the variable is not set or empty, the settings of that page
   decide whether the server runs. When the variable is set, the server
   is on for the session with these tokens, and the settings of the
   page have no effect. An entry that is not well formed, a secret
   that two entries share or an invalid ``ZRYTHM_MCP_PORT`` keeps the
   server off for the session, whatever the settings say.

.. envvar:: ZRYTHM_MCP_PORT

   The port of the MCP server, for a start with ``ZRYTHM_MCP_TOKEN``.
   The number must be from 0 to 65535. The default is 7777, and 0 lets
   the system choose a free port.

Two more variables are set by Zrythm for its own process. Both
programs set ``QT_NO_GLIB`` to 1, unless the variable is already set.
On GNU/Linux, :program:`zrythm` sets ``QT_QPA_PLATFORMTHEME`` to
``xdgdesktopportal`` when a file chooser of the desktop portal is
installed, so that Qt asks the portal for file dialogs. A value of the
variable that was set before is replaced.
