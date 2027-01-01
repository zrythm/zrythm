.. SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _scripts:

Scripts
=======

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Tools menu of the project window open, with its two entries
   :guilabel:`Run Script…` and :guilabel:`Run Last Script`, and a
   notification :guilabel:`Script Finished` in the notification area of
   the window: (1) the menu, (2) the notification

A script is a JavaScript file that calls the operations of the open
project (:ref:`operations`) through a global object named ``zrythm``.
A routine that needs many clicks runs in one go: create ten tracks,
rename them, set their colors and save. Every edit a script makes
enters the undo history, so one undo reverts a step of the script.

Running a Script
----------------

The entry :guilabel:`Run Script…` in the Tools menu (:ref:`menus`)
opens a file dialog titled :guilabel:`Run Script`. It offers the
filters :guilabel:`JavaScript files (*.js)` and :guilabel:`All files
(*)`, and Zrythm does not check the extension of the chosen file. The
file has to be text in UTF-8 encoding. Zrythm has no script editor: a
script is written in any text editor and saved as a file. The entry
:guilabel:`Run Last Script` runs the file of the previous run again.
Neither entry has a keyboard shortcut, and both are disabled while a
script runs. :guilabel:`Run Last Script` is also disabled until a
script has run.

Zrythm reports the end of a run in a notification (:ref:`notifications`)
in the window. :guilabel:`Script Finished` means that the script ran to
its end. :guilabel:`Script Failed` shows the line and the reason when
the script threw an ``Error`` object, the reason alone when it threw
another value, and the reason when Zrythm stopped it.
:guilabel:`Script Not Run` means that Zrythm refused the run, and the
notification says why. A file that cannot be read gives
:guilabel:`Script File Not Read`, and a second run during a run gives
:guilabel:`Script Already Running`. The notifications also stay in the
history of the notification center.

The option ``--script`` runs a script from the command line once the
project is loaded, and the host without a display,
``zrythm-headless``, runs one without a window. The chapter
:doc:`/invoking-from-command-line/intro` describes both.

The ``zrythm`` Object
---------------------

Each operation is a method of ``zrythm``, named after its id. An
operation with parameters takes the arguments as one object, and an
operation that requires the expected revision (:ref:`operations`)
takes it as the last argument. An operation that needs no revision
omits it, and an operation with neither parameters nor a required
revision takes no argument. The call returns the report of the
operation as a plain object, and ``result`` holds what the operation
returns:

.. code-block:: javascript

   const listed = zrythm.track.list();
   const added = zrythm.track.add({ type: "Audio" }, listed.revision_after);
   if (added.status !== "applied")
     throw new Error("could not add the track: " + added.message);
   const renamed = zrythm.track.set_name(
     { track: added.result.track, new_name: "Intro" }, added.revision_after);
   if (renamed.status !== "applied")
     throw new Error("could not rename the track: " + renamed.message);
   const names = zrythm.track.list().result.items.map(item => item.name);
   return { track: added.result.track, names: names };

The script creates a track of the type Audio, renames it and returns
the UUID of the track and the names of the tracks of the first page.
The reference
(:ref:`scripting-api`) lists the parameters of every operation.

For an id that the script builds at run time, ``zrythm.call`` takes
the id, the arguments and the expected revision:
``zrythm.call("track.set_name", { track, new_name }, revision)``.

The script sees the object ``zrythm`` and nothing else that Zrythm
adds. Everything else belongs to ECMAScript, so there is no
``console``, no ``require``, no ``document``, no ``setTimeout`` and no
access to files or the network. Each run gets a fresh engine, so a
script sees nothing of what another script left behind. A
``"use strict";`` directive at the top of the file applies to the
script.

Waiting for a Job
-----------------

Some operations start a job that ends after the call returned
(:ref:`operations`). When the report carries a ``job``, ``yield``
waits for the end of the job and evaluates to the report of the call as
it is after the job ended. After a successful job, the report is
``applied``. After a job that failed or was canceled, it is an error
report whose ``message`` is the reason.

.. code-block:: javascript

   const started = zrythm.project.save();
   if (started.status !== "applied")
     throw new Error("could not start the save: " + started.message);
   const ended = yield started;
   if (ended.status !== "applied")
     throw new Error("the save failed: " + ended.message);

A wait takes none of the running time of the script; it has its own
limit, described below. ``yield`` is allowed at the top level of the
script because Zrythm runs the script as the body of a generator
function. A helper function that waits must be a generator function,
declared with ``function*``, and the top level runs it with
``yield*``. A ``yield`` inside a plain function is a syntax error.

The Return Value
----------------

A ``return`` at the top level ends the script. The returned value must
be plain data: an object, an array, a string, a number, a boolean or
``null``, with no functions and no circular references. The value has
no effect in the window. The operation ``app.run_script``, which runs
the script, holds the value in the report of its job under
``value`` in ``result``, so a caller that started the script as an
operation can read it. A value that is not plain data fails the run.

Undo Steps
----------

Everything a script edits from its start, or from a wait, to the next
wait is one undo step, and a step that edits nothing adds nothing to
the history. A step that fails is reverted, so the project keeps what
it held before the step, while the steps before a wait stay. The
operations ``transaction.begin``, ``transaction.commit`` and
``transaction.abort`` (:ref:`operations`) group edits across waits:
``transaction.begin`` ends the step in progress and opens a
transaction that stays open across waits, and the edits up to the
commit form one undo step; ``transaction.abort`` reverts the edits and
leaves no undo entry. A run that ends commits a transaction the script
left open. A run that fails or is stopped reverts it, unless the
session ended during a wait, when the transaction is committed.

While a run holds a group of the undo history, the edits of every
other caller are refused with ``invalid_state``. That includes the
interface of Zrythm: during the steps of a run, and across a wait
while one of its transactions is open, a click that would edit the
project is refused. ``history.undo`` and ``history.redo`` are refused
inside a script for the same reason.

Limits
------

The source of a script may be up to 1 MiB, and its name up to 255
bytes. The steps of a run may take up to five seconds together, and one
wait for a job up to thirty seconds. Zrythm stops a script that
exceeds either limit, and the notification :guilabel:`Script Failed`
says that the script was stopped and why. The limit covers time only;
a script that allocates memory without end exhausts the memory of the
process before the limit is reached.

One run at a time is possible. A second run is refused, which also
holds for ``app.run_script`` inside a script: a script cannot run a
script.

Checking and Errors
-------------------

The operation ``app.check_script`` checks the syntax of a script
without running it. Its result holds an array ``errors`` with at most
one object, which names the ``line`` and the ``message`` of the first
syntax error, and the array is empty when the script parses.

An error that the script throws, and a syntax error, fail the run. The
notification :guilabel:`Script Failed` shows the line (when the thrown
value is an ``Error`` object) and the reason, also for an error thrown
after a wait. An operation that is refused or
fails does not throw: it returns its report with the ``status``
``refused`` or ``error``, so a script that needs an edit to succeed
checks the ``status`` of the report, as the examples above do.

A misuse of the ``zrythm`` object throws a ``TypeError``: an id
without a dot, arguments that are not a plain object (an array or a
primitive), that cannot be sent as JSON (a circular reference and the
like), and an expected revision that is not a non-negative integer up
to 2\ :sup:`53`. The arguments ``undefined`` and ``null`` mean no
arguments, and an absent revision means no revision. An argument with
a name the operation does not know does not throw: the call is refused
with ``invalid_parameter``, and the ``message`` names the argument.
