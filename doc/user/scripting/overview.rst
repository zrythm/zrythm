.. SPDX-FileCopyrightText: © 2020, 2022, 2024, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
   This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _operations:

Operations
==========

An operation is one named action on the open project and on the
application around it: adding a track, renaming it, starting playback,
saving, undoing. The interface, a script and an MCP client all call the
same operations, so a script can do what the interface does, and an MCP
client can do what the grant of its token allows. Every edit of the
project goes through the undo history, whoever makes it. The reference
at :ref:`scripting-api` lists every operation with its parameters and
its result.

An operation has an id of the form ``group.function``. The group names
the area the operation works on, such as ``track``, ``clip``,
``plugin``, ``history`` or ``app``, and the function names the action. In a
script, the id is also the method: ``zrythm.track.set_name`` renames a
track. As an MCP tool, the id is written with an underscore instead of
the dot: ``track_set_name``.

Kinds
-----

Every operation has a kind that states what it touches.

.. list-table::
   :header-rows: 1
   :widths: 14 34 20 16 16

   * - Kind
     - What it does
     - Undo history
     - Expected revision
     - Grant on the MCP server
   * - Edit
     - Changes the project: tracks, clips, notes, plugins, routing and
       the rest of its content.
     - Pushes undo commands, which normally add one undo step.
     - Required
     - Full Access
   * - Control
     - Changes the state of the application: playback, the playhead,
       saving, scripts. ``history.undo`` and ``history.redo`` are
       Control operations that act on the undo history.
     - Pushes no commands.
     - Required by some
     - Read & Control, except for seven tools
   * - Query
     - Returns data and changes nothing.
     - None
     - Not needed
     - Read Only

The reference states for each operation whether it needs the expected
revision. :ref:`mcp-server` explains the grants and names the seven
Control tools that need Full Access.

The Report of a Call
--------------------

Every call returns a report that says what happened. A report is an
object with these members:

.. list-table::
   :header-rows: 1
   :widths: 24 76

   * - Member
     - Content
   * - ``status``
     - ``applied``, ``refused`` or ``error``.
   * - ``message``
     - The reason of a refusal or of an error. It is absent when the
       call was applied and there is nothing to say.
   * - ``refusal_kind``
     - The kind of the refusal. Present only when the status is
       ``refused``.
   * - ``result``
     - What the operation returns, when it returns something. The
       reference describes it for each operation.
   * - ``command_texts``
     - The texts of the undo commands the call pushed, in order.
   * - ``affected_objects``
     - The objects the call changed, each with its ``uuid`` and its
       ``kind``.
   * - ``revision_before``
     - The revision of the project before the call.
   * - ``revision_after``
     - The revision of the project after the call.
   * - ``job``
     - The job the call started, or the job a query asked about. It has
       an ``id``, a ``kind``, a ``state`` and, after a failure, an
       ``error``.

A refusal is a normal outcome. The operation checked its arguments or
the state of the project, changed nothing, and says why.
``refusal_kind`` names the reason. The kinds a caller meets most are
``missing_parameter``, ``invalid_parameter`` and ``out_of_range`` for
an argument, ``not_found`` when a referenced object, job, transaction
or path does not exist, ``invalid_state`` when the state of the
session or of the referenced objects forbids the call, such as an edit
while another caller holds a transaction, and ``unavailable`` when the
session cannot run the operation at all, such as a script in a session
without a scripting engine. The expected revision has its own two
kinds, described below. ``already_exists`` belongs to creating
objects, ``cyclic_route`` and ``type_mismatch`` to routing, and
``unsupported`` states that the request never applies to the
referenced objects, such as a file type that the import does not read.

An ``error`` report means that the operation could not run or ran only
in part. ``command_texts`` then lists what ran, and the report has no
``result``. The project may hold part of the edit, so a caller reads
the project again before it retries.

The Expected Revision
---------------------

The undo history keeps a journal whose entries are numbered. Every
push, undo, redo and abort adds one entry, and the number of the
latest entry is the revision of the project. Every report carries the
revision in ``revision_before`` and ``revision_after``. An Edit must
receive the revision its caller last saw, so that an edit made from an
outdated view of the project is refused instead of overwriting the
changes of another caller. In a script, the revision is the last
argument of a method, named ``expectedRevision``. As an MCP tool, it is
the argument ``expected_revision``.

The operation is refused with ``stale_revision`` when the project
moved on since the caller saw that revision, and with
``missing_revision`` when the argument is missing. Both checks run
before the arguments are validated.

To edit, read the revision from ``revision_after`` of any report, such
as the report of a query, and pass it to the next edit. After a
refusal with ``stale_revision``, read the project again and edit with
the revision of the refusal report, which is the current one. A job
that ends with an edit moves the revision when the edit lands, so the
next edit uses ``revision_after`` of the report of the ended job.

.. code-block:: javascript

   const listed = zrythm.track.list();
   const added = zrythm.track.add({ type: "Audio" }, listed.revision_after);
   const renamed = zrythm.track.set_name(
     { track: added.result.track, new_name: "Intro" }, added.revision_after);

Jobs
----

Some work takes longer than a call: saving a project, instantiating a
plugin, duplicating a track with its plugins, running a script. The
call returns at once with an ``applied`` report whose ``job`` member
describes the work in the state ``running``, and its ``result`` states
what is known at that moment. The reference says of each operation
whether it starts a job and what the report holds while the job runs.

A job ends in the state ``succeeded``, ``failed`` or ``canceled``. The
report of the job is the report of the call as it is after the job
ended. A job that ends with an edit adds its commands and its affected
objects to the report and replaces its ``result``. A failed job gives
an error report whose ``message`` is the reason. Work that ends with
an error fails the job without running the edit it would have made.

To follow a job, call ``job.get`` with its ``id`` for the report of the
job as it is now, or ``job.list`` for the jobs of the session. The
session keeps its running jobs and the last 100 jobs that ended. A
script waits for the end of a job with ``yield`` (:ref:`scripts`), and
an MCP client subscribes to the resource ``zrythm://jobs``
(:ref:`mcp-server`). When the work ends successfully before the call
returns, the report of the call holds the final result and carries no
job.

Undo Steps and Transactions
---------------------------

Every Edit pushes its commands to the undo stack, which normally makes
the edit one undo step, and ``command_texts`` of the report names the
commands. The undo stack merges a command into the previous step when
the two fit together, such as two changes of the same property in a
row. A caller groups several edits into one undo step with a
transaction.
``transaction.begin`` opens one, takes an optional label and returns
the ``id`` of the transaction. The edits that follow belong to it.
``transaction.commit`` makes them one undo step under the label, and
``transaction.abort`` reverts them, and the history keeps no undo step
of them. The three operations need no expected revision.

A session has one group of the undo history at a time. While a
transaction is open, only the caller that began it may edit. The edits
of every other caller, including the interface, are refused with
``invalid_state``. ``transaction.begin`` is refused while a transaction
is open, while work that ends with an edit is running and while another
caller holds the history, which includes the time a script runs. A
script opens a transaction during its own run; that ends the step of
the script in progress. ``transaction.commit`` and
``transaction.abort`` are refused while such work of the transaction is
still running, when the ``id`` names no open transaction and when the
caller is not the one that began it. A transaction that stays open for
five minutes without a call from its owner is reverted.

A script run forms its own steps: everything a script edits from its
start, or from a wait, to the next wait is one undo step, and a step
that fails is reverted. :ref:`scripts` describes this.

Pages
-----

Most queries that list objects return one page at a time.
``modulator.list`` returns all modulators of the global rack in one
array (:ref:`modular-panel`), and ``selection.get`` returns its
``items`` without the keys of a page. A page has the member ``items``
with the entries of the page, ``total_count`` with the number of all
entries, ``next_cursor`` with the cursor of the next page or ``null``
on the last page, and ``revision_changed`` with whether the listed data
moved since the cursor was made. The optional arguments ``limit`` and
``cursor`` select the page: ``cursor`` is empty for the first page and
takes the ``next_cursor`` of the previous page for the next one, and
``limit`` sets the size of the page within the limits the reference
states for each query. A cursor is an opaque string. A value that does
not decode as a cursor, or is longer than 256 bytes, is refused.
