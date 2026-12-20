<!---
SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
SPDX-License-Identifier: FSFAP
-->

# Scripting Frontend

This document describes `zrythm_frontends_scripting_lib` in
[`src/frontends/scripting/`](../../src/frontends/scripting/), the
JavaScript frontend of the operations API. A script edits a project the
same way an MCP client does: it calls operations, and every edit goes
through the undo stack. The operations themselves are the subject of
[the operations API document](operations_api.md).

## Overview

The library is a static library that depends on the operations
library and on Qt Qml for the script engine. It has four parts.

- **`ScriptService`** runs a script. One service serves the
  application. Each call names the session it runs against with the
  operation dispatcher of that session, and receives the outcome of
  the run through a callback.
- **`ScriptWatchdog`** interrupts a script that does not end. It owns
  the one thread of the library.
- **The registry bridge** gives a script its surface: the global
  object `zrythm`, built from the operation registry of the session.
- **The definition files** describe the surface outside the
  application, for editors and tools.

```mermaid
flowchart LR
    CALLER["Caller<br/>--script, the Tools menu, app.run_script"]
    SCRIPT["script"]

    subgraph lib["zrythm_frontends_scripting_lib"]
        SVC["ScriptService"]
        WD["ScriptWatchdog<br/>thread"]
        BR["registry bridge"]
        FILES["Definition files"]
    end

    DISP["OperationDispatcher<br/>of one session"]

    CALLER -->|"names the session"| SVC
    SVC -->|"creates per run"| BR
    SVC -->|"evaluates under watch"| WD
    WD -.->|"setInterrupted"| SCRIPT
    SCRIPT -->|"calls"| BR
    BR -->|"dispatch by id"| DISP
    FILES -.->|"describe the surface of"| BR
```

Each run gets a new `QJSEngine`. A script cannot see anything another
script left behind, and the engine goes away when the run ends. A run
takes place in steps on the thread that calls the service. Between two
steps, the event loop of that thread runs.

## Entry Points

Three entry points run a script, and all of them dispatch
`app.run_script`:

- The **Tools** menu of the project window. It has two actions:
  - **Run Script…** opens a file dialog and runs the chosen JavaScript
    file against the open project.
  - **Run Last Script** runs the file of the previous run again. The
    action is disabled until a script ran.
- The option `--script <file>` of the command line. It needs a project
  on the command line (`--new-project`, `--project` or a project
  argument). The script runs once, when that project is loaded at
  startup. A failed load or creation drops the script.
- The `app_run_script` tool of the [MCP frontend](mcp_frontend.md),
  which takes the source of the script.

`ScriptRunner` in
[`src/frontends/gui/backend/`](../../src/frontends/gui/backend/)
backs the two entry points of the application. It reads the file and
dispatches `app.run_script` against the dispatcher of the session, so
the run is the job of that call, and it posts one notification per
run: the script finished, failed or was stopped, or the run could not
start or the file could not be read.
A run of `--script` is the last script too, so **Run Last Script**
runs it again. The application owns one runner and one `ScriptService`.

A run takes place in steps on the event loop, so the operation applies
before the run ended. The runner is busy from the dispatch to the end
of the job: its property `running` is true in that time, the two
actions are disabled in that time, and a run that is asked for in that
time is refused with a warning. `app.run_script` refuses a call while a
run is in progress with `invalid_state`, so a script cannot start a
script.

The session waits for the job of a run before it ends, so the job
reports its end to the application. A project load that is asked for
while a run is in progress, also by the script itself, waits for the
job of the run.

With `--quit-after-startup`, the application exits with status 1 when
the script failed, was stopped or could not be read. A quit waits for
a running script as it waits for project work, for 30 seconds at most.
Work that is still in progress then makes the application exit with
status 1.

## Undo Steps

Everything a script edits from the start of the run, or from a wait for
a job, to the next wait is one undo step, "Run Script '<name>'". A
step that pushes nothing adds nothing to the history. A step that
fails, because the script threw, returned a value that is not plain
data, or was stopped, is reverted: the history and the project hold
what they held before the step, and the journal records the abort. A
step that went before a wait stays. The jobs the script started inside
a reverted step drop their completion, so their commands do not land
after the revert.

A step is an open transaction of the undo stack, so `history.undo` and
`history.redo` refuse with `invalid_state` inside a script.

A run owns the group of the undo history while it holds one. While it
does, the edits of every other caller, also of the GUI, are refused
with `invalid_state`, and the message names the script. A run holds
its group during its steps, and across a wait while one of its
transactions is open.

### Transactions

A script groups edits across waits for jobs with three operations:

    const listed = zrythm.track.list ();
    const begun = zrythm.transaction.begin ({ label: "Clean up tracks" });
    if (begun.status !== "applied")
      throw new Error (begun.message);
    const renamed = zrythm.track.set_name (
      { track: listed.result.items[0].uuid, new_name: "Intro" },
      listed.revision_after);
    const saved = yield zrythm.project.save ();
    const ended = zrythm.transaction.commit ({ id: begun.result.id });

`zrythm.transaction.begin` ends the step in progress, so the edits
before the call are their own undo step, and opens a transaction under
`label`. The transaction stays open across waits for jobs. The edits
of the script up to `zrythm.transaction.commit` or
`zrythm.transaction.abort`, each with the `id` that `begin` returned in
`result.id`, form one undo step. After a commit or an abort the further
edits of the script form a new step.

The run ends a transaction the script leaves open. A run that ends
commits it. A run that fails or is stopped reverts it. When the session
ends during a wait, the run is stopped and the transaction is
committed, because the project closes. A transaction that stays open
for five minutes without a call from the run is reverted; the
[operations API document](operations_api.md#the-idle-lease) describes
the idle lease.

`zrythm.transaction.begin` is refused with `invalid_state` while the
script has a transaction open and while asynchronous work that ends
with an edit runs.
`zrythm.app.run_script` is refused with `invalid_state` while a group
of the undo history is open, so a script cannot start a script.

## The Script Surface

The sandbox surface of a script is the registry.

- The host adds one name to the global object: `zrythm`. Everything
  else a script sees belongs to ECMAScript. The engine has no
  extensions, so there is no `console` and no file or network access.
- Each operation `group.function` is `zrythm.group.function`. An
  operation with parameters is called as `fn(args, expectedRevision)`.
  One without parameters is called as `fn(expectedRevision)`.
- `zrythm.call(id, args, expectedRevision)` takes an id that the
  script builds at run time.
- A call returns the operation report as plain data: `status`,
  `message`, `refusal_kind`, `result`, `command_texts`,
  `affected_objects`, `revision_before`, `revision_after` and `job`.
  The report is the same object an MCP client receives. `job` is
  present when the call started asynchronous work or asked about a
  job. A script waits for that work with `yield`, see
  [Waiting for a Job](#waiting-for-a-job).
- A refused or failed operation returns its report. Only a misuse of
  the bridge throws: an id not written as `group.function`,
  arguments that are not an object or hold something other than plain
  data, or an expected revision that is not a non-negative integer.
- What the script returns at its top level is the value of the run, as
  plain data. The report of the job of `app.run_script` holds it in
  `result.value`. A return of nothing gives no value, and a value that
  is not plain data fails the step.
- `zrythm.app.check_script` checks the syntax of a script without
  running it and reports the first syntax error, if there is one.

No model object reaches a script. The bridge is the only QObject the
engine wraps. It has one method, scripts cannot reach it, and every
value it returns comes out of `JSON.parse`.

## Waiting for a Job

A call that starts asynchronous work returns at once, with the job on
its report. A script waits for the work with `yield`:

    const saved = yield zrythm.project.save ();
    if (saved.status !== "applied")
      throw new Error ("the save failed: " + saved.message);

- `yield` on a report that carries a job waits for the job while it
  runs, and evaluates to the report of the call that started the job,
  as it is after the job ended. The report is `applied` after the job
  succeeded. After the job failed or was canceled, it is an error
  report with the error as the message and without `result`, so a
  script checks `status`.
- `yield` on the report of a job that ended already evaluates at once.
- `yield` on any other value evaluates at once to that value. A report
  of a job the session does not know is such a value. An array of
  reports is one too: nothing waits for it, so a script yields on one
  report at a time.

```mermaid
sequenceDiagram
    participant S as Script step
    participant R as ScriptService
    participant T as JobTracker

    S->>T: project.save starts a job
    S-->>R: yields the report with the job
    Note over S,R: the step ended and the event loop runs
    T->>R: jobChanged (id)
    R->>S: next (the report of the job)
```

The service wraps the source in a generator function and runs it step
by step. A step runs from the start or from a `yield` to the next
`yield` or to the end of the script. A wait ends when the job tracker
reports the end of the awaited job. The thread stays free while a
script waits.

The script is the body of a generator function. That has three
consequences for script authors:

- A `return` at the top level ends the script.
- A `var` or a function declaration at the top level is local to the
  run. The service reads nothing from the global object of the engine.
- A `yield` inside a function of the script is a syntax error, as in
  standard JavaScript. A function that waits is a generator function,
  which the top level runs with `yield*`.

The engine cannot throw into a suspended generator. The `finally`
blocks of a script do not run when a run ends during a wait.

## Definition Files

Two files in [`data/scripting/`](../../data/scripting/) describe the
script surface outside the application:

- `operations.json` lists every builtin operation with its id, its
  kind, its summary, whether it requires the expected revision, and its
  parameters with their JSON schema and description.
- `zrythm.d.ts` holds the TypeScript declarations of the surface: the
  global object `zrythm` with one method per operation, one interface
  for the arguments of each operation, the report, and `zrythm.call`.
  Scripts stay JavaScript. The declarations give an editor completion
  and checks while it writes a script.

The declarations do not cover `yield`. Standard JavaScript allows a
`yield` only inside a generator function, so an editor that checks a
script reports a `yield` at the top level as an error.

```mermaid
flowchart LR
    REG["OperationRegistry<br/>of the builtin operations"]
    FILES["make_definition_files()"]
    JSON["operations.json"]
    TS["zrythm.d.ts"]
    TEST["unit test"]

    REG --> FILES
    FILES -->|"zrythm-operation-dump writes"| JSON
    FILES -->|"zrythm-operation-dump writes"| TS
    FILES -.->|"gives the same text to"| TEST
    TEST -->|"compares"| JSON
    TEST -->|"compares"| TS
```

`operations::dump_registry()` describes the registry as JSON, and
`make_typescript_definitions()` turns that JSON into the declarations.
A build with tests builds the tool `zrythm-operation-dump`, which
writes both files into a directory:

    zrythm-operation-dump <source tree>/data/scripting

The unit test `DefinitionFilesTest.CommittedFilesMatchTheRegistry`
makes the same text and compares it with the committed files. A change
to an operation fails this test until the files are written again.

## Expected Revision

An operation that requires the project revision refuses a call that
carries none; [the operations API document](operations_api.md) states
which operations require it. A script reads the current revision from
`revision_after` of any report and passes it as the `expectedRevision`
argument of its next edit.

## Interruption

A script runs on the thread that calls `ScriptService`, and a script
that loops forever blocks that thread. A timer on that thread cannot
fire, so the watchdog thread ends the script.

```mermaid
sequenceDiagram
    participant T as Calling thread
    participant W as Watchdog thread
    participant E as QJSEngine

    T->>W: arm(engine, limit)
    T->>E: the step runs
    Note over T,E: the script loops
    W->>W: the deadline passes
    W->>E: setInterrupted(true)
    E-->>T: evaluate() returns
    T->>W: disarm()
    T->>E: setInterrupted(false)
    T->>T: interrupted = true
```

The calling thread and the watchdog share one mutex, and the watchdog
touches the engine only while it holds it. An interrupt cannot land
after the call returned, so the calling thread may destroy the engine
at that point. The run reports the outcome `Interrupted`, and the
calling thread continues: the event loop runs again.

Each step runs under the watchdog on its own. The steps of one run
share the timeout: a step may take what the run has left of it. A wait
for a job takes none of the timeout.

A run that waits for a job is stopped in two more cases. A wait that
takes longer than the wait timeout (`set_wait_timeout()`, 30 seconds
by default) stops the run. The end of the session of the run stops it
too, because the dispatcher and the jobs of the run are gone then. Each
case is the outcome `Interrupted`, and the message says which.

The watchdog bounds time only. A script that allocates without end
exhausts memory before the timeout.
