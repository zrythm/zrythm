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
library and on Qt Qml for the script engine. It has three parts.

- **`ScriptService`** runs a script. One service serves the
  application. Each call names the session it runs against with the
  operation dispatcher of that session.
- **`ScriptWatchdog`** interrupts a script that does not end. It owns
  the one thread of the library.
- **The registry bridge** gives a script its surface: the global
  object `zrythm`, built from the operation registry of the session.

```mermaid
flowchart LR
    CALLER["Caller<br/>--script, the Tools menu"]
    SCRIPT["script"]

    subgraph lib["zrythm_frontends_scripting_lib"]
        SVC["ScriptService"]
        WD["ScriptWatchdog<br/>thread"]
        BR["registry bridge"]
    end

    DISP["OperationDispatcher<br/>of one session"]

    CALLER -->|"names the session"| SVC
    SVC -->|"creates per run"| BR
    SVC -->|"evaluates under watch"| WD
    WD -.->|"setInterrupted"| SCRIPT
    SCRIPT -->|"calls"| BR
    BR -->|"dispatch by id"| DISP
```

Each run gets a new `QJSEngine`. A script cannot see anything another
script left behind, and the engine goes away when the run ends.

## Entry Points

Two entry points run a script file, and both go through `ScriptRunner`:

- The **Tools** menu of the project window. It has two actions:
  - **Run Script…** opens a file dialog and runs the chosen JavaScript
    file against the open project.
  - **Run Last Script** runs the file of the previous run again. The
    action is disabled until a script ran.
- The option `--script <file>` of the command line. It needs a project
  on the command line (`--new-project`, `--project` or a project
  argument). The script runs once, when that project is loaded at
  startup. A failed load or creation drops the script.

`ScriptRunner` in
[`src/frontends/gui/backend/`](../../src/frontends/gui/backend/)
runs the file and posts one notification per run: the script finished,
failed, was stopped at the timeout, or could not be read. A run of
`--script` is the last script too, so **Run Last Script** runs it
again. The application owns one runner and one `ScriptService`.

With `--quit-after-startup`, the application exits with status 1 when
the script failed, was stopped or could not be read.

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
  `affected_objects`, `revision_before` and `revision_after`. The
  report is the same object an MCP client receives.
- A refused or failed operation returns its report. Only a misuse of
  the bridge throws: an id not written as `group.function`,
  arguments that are not an object or hold something other than plain
  data, or an expected revision that is not a non-negative integer.

No model object reaches a script. The bridge is the only QObject the
engine wraps. It has one method, scripts cannot reach it, and every
value it returns comes out of `JSON.parse`.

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

    T->>W: arm(engine)
    T->>E: evaluate(script)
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
after `evaluate()` returned, so the calling thread may destroy the
engine at that point. The run reports the outcome `Interrupted`, and
the calling thread continues: the event loop runs again.

The watchdog bounds time only. A script that allocates without end
exhausts memory before the timeout.
