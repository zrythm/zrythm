<!---
SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
SPDX-License-Identifier: FSFAP
-->

# The Operations API

This document describes the operations library in
[`src/operations/`](../../src/operations/). An operation is one named
action on a session, such as `track.set_name` or `history.undo`. The
GUI, scripts and MCP clients all call operations, so an edit from any
of them takes the same path: the handler validates the request, pushes
commands into the undo stack and returns a report. The frontends have
their own documents: [scripting_frontend.md](scripting_frontend.md)
and [mcp_server.md](mcp_server.md).

The document explains the mechanisms and gives examples. It does not
list the operations. `register_builtin_operations()` in
`builtin_operations.cpp` shows where they are declared.

## Overview

```mermaid
flowchart LR
    GUI["GUI shells<br/>src/frontends/gui/backend"]
    SCRIPT["ScriptService"]
    MCP["McpService"]

    DISP["OperationDispatcher"]
    REG["OperationRegistry"]
    ENV["OperationEnvironment<br/>undo stack, registries, session hooks, job tracker"]

    GUI -->|"invoke with typed values"| DISP
    SCRIPT -->|"dispatch by id"| DISP
    MCP -->|"dispatch by id"| DISP
    DISP -->|"finds the operation"| REG
    DISP -->|"runs the handler against"| ENV
```

A session owns one registry, one environment and one dispatcher. The
dispatcher is the entrance to both. It checks the expected revision,
then runs the handler of the operation against the environment, and
returns the report of the handler to the caller.

## Kinds

Every operation has a kind. The kind states what the operation
touches.

| Kind | Touches | Undo history | Example |
|---|---|---|---|
| Query | Nothing; returns data | None | `track.list` |
| Edit | The project document | Pushes commands | `track.set_name` |
| Control | Runtime state: engine, transport, application | Pushes no command | `transport.play`, `history.undo` |

## Declaring an Operation

An operation is declared once, in C++, next to its implementation,
with `TypedOperation`. The declaration holds the kind, the id, a
summary, one `ParamSpec` per parameter and the handler:

```cpp
TypedOperation (
  OperationKind::Control, { "history", "undo" }, "Undo the last edit",
  std::array<ParamSpec, 0>{},
  [] (OperationContext &ctx) -> OperationReport { /* ... */ },
  RevisionRequirement::Required);
```

The handler takes an `OperationContext` followed by one typed value
per parameter, in the order of the parameter specs. The signature of
the handler is the parameter schema. A mismatch between the parameter
specs and the signature does not compile. A value that a parameter
type rejects refuses the operation before the handler runs, and the
message names the parameter. A JSON call with non-object arguments or
an argument name the operation does not declare is also refused before
the handler runs.

The parameter types live in `param_types.h`. Each one parses its value
from JSON and describes its JSON schema. From the declaration the
library derives the parameter schema, the tool definition of MCP and
the function a script calls.

An enumeration parameter takes an enumerator name. A note parameter
(`root_note`, `bass_note`) also takes a sharp note with the sharp sign
(`C#`, `D#`, `F#`, `G#`, `A#`) or as the flat of the note above it
(`Db`, `Eb`, `Gb`, `Ab`, `Bb`). Results name a note by its enumerator.

An id has a group and a function. The group is one lowercase word, the
function is lowercase snake_case, and so is every parameter name. The
registry ignores an operation that breaks a rule and says so in the
log.

## What the Handler Receives

The `OperationContext` is the only way a handler reaches the session.
It gives the handler the environment and collects what the handler
does:

- `push_command` puts an undo command on the stack and records its
  text for the report.
- `undo_last` and `redo_next` move the history one step.
- `note_affected` records an object the operation changed.
- `job_started` builds the applied report of a handler that started
  asynchronous work. A handler whose work ends with an edit also passes
  a completion, a function that runs when the work ended and returns
  the final report of the operation.
- `applied` and `refused` build the report.

The dispatcher merges what the context collected into the report: the
texts of the commands the stack accepted, the affected objects and the
job of the asynchronous work the handler started. A command the stack
refused turns the report into an error report. The job stays on the
error report, because the work runs.

## Reports

Every call returns an `OperationReport`.

| Field | Content |
|---|---|
| `status` | `applied`, `refused` or `error` |
| `message` | The refusal reason or the error; empty when applied |
| `refusal_kind` | Why the operation refused, for example `invalid_parameter`, `missing_revision`, `unavailable` |
| `result` | The payload of a query, as JSON |
| `command_texts` | The texts of the commands the stack accepted, in order |
| `affected_objects` | The changed objects, each as a UUID and a kind name |
| `revision_before`, `revision_after` | The project revision before and after the call |
| `job` | The job the report refers to: the asynchronous work the call started, or the job a query was asked about |

A refusal is a normal outcome. The operation validated its input or
the state of the session, changed nothing, and says why. An error
report means that the operation could not run or ran only partly.
`command_texts` then lists what ran, the report has no `result`, and
the caller must not assume that a retry is safe.

`report_to_json` renders the report as JSON. The MCP frontend and the
scripting frontend return that object to their callers.

## Jobs

Some work is asynchronous: it ends after the call that started it
returned its report. `project.save` starts a save and returns at once,
and the save takes a while. The report of the call carries the
asynchronous work as a job. The caller reads the job later to learn
the outcome. A script can also wait for the work: the
[scripting frontend document](scripting_frontend.md#waiting-for-a-job)
describes how.

```mermaid
sequenceDiagram
    participant C as Caller
    participant D as Dispatcher
    participant H as Handler
    participant T as JobTracker
    participant W as Work
    C->>D: project.save
    D->>H: run the handler
    H->>W: start the work
    H-->>D: job_started (future, result)
    D->>T: start (report, future)
    D-->>C: report with job (running)
    W-->>T: the future ended
    T->>T: the job gets its end state
    C->>D: job.get
    D-->>C: the report of the job as it is now
```

A job is plain data:

| Field | Content |
|---|---|
| `id` | A UUID |
| `kind` | The id of the operation that started the job |
| `state` | `running`, `succeeded`, `failed` or `canceled` |
| `error` | Why the job failed; present only then |

A caller on the thread of the session, such as a class of the GUI
backend, waits with `call_when_job_ends()`: it takes the tracker, the
id of the job, a context object and a callback, and calls the callback
once with the report of the job when the job ended.

A handler that starts asynchronous work calls `job_started`. It takes
the future of the work and the result of the call, and returns the
report the handler returns. When the handler returns, the dispatcher
registers the work with the job tracker of the session and puts the
job on the report. One invocation starts at most one job.

Some work ends with an edit. `plugin.add` instantiates a plugin, and
the plugin joins its group when the instantiation ended. `plugin.paste`
and `plugin.duplicate` do the same for copies of plugins, and
`plugin.replace` for the plugin that replaces another one. Such a
handler passes a completion to `job_started`. The completion takes the
context of the operation and returns the final report, like a handler
does. It runs on the thread of the session when the work ended without
an error, before the job gets its end state. The commands the completion
pushed and the objects it noted join the report of the job, and the
result of the completion replaces the result of the call. An error
report from the completion fails the job with the message of that
report, and the commands that ran before the error stay in the report
of the job. Work that ends with an error or is canceled fails the job
without running the completion.

```mermaid
sequenceDiagram
    participant C as Caller
    participant H as Handler
    participant T as JobTracker
    participant W as Work
    participant K as Completion
    C->>H: plugin.add
    H->>W: instantiate the plugin
    H->>T: job_started (future, result, completion)
    H-->>C: report with job (running)
    W-->>T: the instantiation ended
    T->>K: run the completion
    K->>K: push the commands of the edit
    K-->>T: the final report
    T->>T: the job ends succeeded and its report carries the edit
    C->>T: job.get
    T-->>C: the report of the job, with the edit
```

Work that ended successfully before the handler returns runs the
completion in the call: the edit lands in the call, the report carries
the commands of the completion, and the report carries no job. A plugin
of a format that Zrythm scans itself instantiates in the call, so an
operation that instantiates only such plugins returns a report without
a job.

`JobTracker` holds the jobs of a session, and `jobs()` of the
environment returns it. The tracker watches the future of each job.
When the future ends, the job gets its end state and the tracker emits
`jobChanged` with the id of the job. The tracker keeps the running
jobs and the last 100 ended jobs, and drops the oldest ended job after
that.

Two queries read the jobs:

- `job.get` takes the id of a job and returns in `result` the report
  of the call that started it, as it is now. While the job runs, the
  report is the one the call returned. After the job failed, the report
  is an error report with the error as the message. After the job was
  canceled, it is an error report that says so. The report of the query
  carries the job in its current state, so a client reads `job.state`
  at the top level of every report that refers to a job. The query
  refuses with `not_found` when the session holds no job with the id.
- `job.list` returns one page of the jobs in start order. It takes
  `limit` and `cursor` like every list query. `revision_changed` states
  whether the jobs changed since the cursor was made.

The [MCP frontend](mcp_frontend.md#resources) also publishes the jobs as
a resource. It changes when a job starts or ends, so a client learns
the end of a job without asking again.

An operation that ends the session of its caller starts no
asynchronous work, because no caller could read its job: `project.load`
and `app.quit`. A save that the GUI starts directly starts no job
either, because no call asks for it.

`app.run_script` runs a script as a job. The report of the call
applies when the run started; the report of the job holds the value the
script returned, as plain data in `result.value`, or fails with the
message of a script that failed or was stopped. Everything the script
edits between two waits for a job is one undo step, and a step that
fails is reverted; the [scripting frontend](scripting_frontend.md)
describes the rule. The session waits for the job of a run before it
ends, so the job reports its end to every caller: a project load that
is asked for while a run is in progress waits for the job.
`app.check_script` checks the syntax of a script without running it and
reports the first syntax error in `result.errors`, a list with at most
one element.

## The Expected Revision

Two callers that edit the same session can overwrite each other. One
reads the state, another edits, and the first edits from what it read
before. The expected revision prevents that. The undo stack numbers
the entries of its journal, and the report of every call carries the
current number in `revision_before` and `revision_after`.

An operation that requires the revision refuses a dispatch without
one, with `missing_revision`. It refuses a dispatch with a number
other than the current one, with `stale_revision`. Which operations
require it:

- Every Edit.
- A Control operation declared with `RevisionRequirement::Required`.
  `history.undo` and `history.redo` require it because they act on the
  history the caller last saw.
- No Query.

A refused caller reads `revision_after`, re-reads the state it needs,
and calls again with that revision.

The report of a call that started a job carries the revision at the
time of the call. A job that ends with an edit moves the revision when
that edit lands, so the revision of the call is stale by then. A client
that waits for such a job reads `revision_after` from the report of the
ended job and uses it for its next edit.

## The Environment and the Session

`OperationEnvironment` holds what every session has: the undo stack,
the object registries, the track collection, the track factory, the
tempo map, the transport and the job tracker. It also holds the plugin
services when the session has them (see Plugins). `SessionHooks` holds
what a session may lack, as callables:

- The queries that tell whether a send or a port connection is
  allowed.
- The selection provider, which returns the selected objects of a
  scope.
- The status message sink, which shows a message to the user.
- The quit request, which asks the host to end the application. The
  hook returns before the application ends.
- The save request, which starts a save of the project to its
  directory. It returns the save that started: the directory and the
  future of the save. Or it returns the reason the save could not
  start. The save is asynchronous work: it ends after the hook
  returned.
- The Save As request, which starts a save of the project to a
  directory the caller names, which then holds the project. It takes
  whether a project there may be replaced, and returns the save that
  started or the reason it could not start. The save is asynchronous
  work: it ends after the hook returned.
- The project load request, which asks the host to open another
  project in place of the open one. The hook returns before the open
  session ends.
- The script run request, which starts a run of a script against the
  operations of the session under a name. It returns the run that
  started, whose future ends with the JSON text of the value the
  script returned and fails with the message of a script that failed
  or was stopped, or the reason no run started. The run is asynchronous
  work: it ends after the hook returned.
- The script check request, which checks the syntax of a script without
  running it and returns its first syntax error, or no value when the
  script parses.

An operation that needs a hook the session did not provide refuses
with `unavailable`. A unit test that sets no status message sink can
call every operation and gets that refusal from `app.notify`, one
that sets no quit request gets it from `app.quit`, and one that sets
no script run request gets it from `app.run_script`.

## Selection as Input

The selection is a state of the GUI. An operation must still be able
to act on what the user selected, for example when a script calls it.
Scopes make that possible without giving the operations layer a view:

- The GUI reports, for each scope, what its views hold selected, as
  plain references: a UUID and a kind name per object.
- `selection.get` is a Query with a `scope` parameter. It returns the
  selection of that scope.
- A handler that needs the selection declares a parameter of type
  `SelectionRef<Scope>`. The caller passes no value for it. It
  resolves to the selection of its scope when the operation runs.

The scopes name the views of the GUI: `timeline`, `midi_editor`,
`automation_editor`, `chord_editor`, `audio_editor`, `track` and
`plugin`. The views of a scope keep one selection, so the scope answers
with one selection. A scope with no open view returns no items.

## Plugins

An installed plugin has no UUID. The catalog describes it as
application data, and it gets a UUID when `plugin.add` puts it in the
project. Until then an operation names it by its identity: `protocol`,
the name of its format, and `unique_id`, the identifier the format
gives it. `path_or_id`, the install location, is an optional third
field. `plugin.list` returns `protocol` and `unique_id` for every
installed plugin and `path_or_id` when the plugin has an install
location; `plugin.add` takes them;
`known-plugins.schema.json` says which
identifier each format uses.

The identity leaves out the install location. A project file stores the
identity, and the catalog supplies the descriptor of the installed
plugin when the project loads, so the project opens on a machine where
the plugin sits at another path. A plugin that is not installed there
keeps its saved identity and name and is reported as missing. When a
plugin is installed in more than one place, the load and `plugin.add`
without `path_or_id` take the first copy in catalog order.

The catalog belongs to the application, so a scan does not move the
project revision. `revision_changed` of `plugin.list` is the revision
of the catalog: a scan between two pages shifts the rows, and a caller
that needs a consistent list restarts from the first page. A session
without a plugin catalog refuses `plugin.list` with `unavailable`. A
session that has no plugin catalog or no plugin factory refuses
`plugin.add` and `plugin.replace` with `unavailable`.

### Plugins in the Project

A plugin in the project has a UUID. An operation that acts on plugins
takes their UUIDs and finds the group that holds each plugin and the
track that holds the group. A plugin that is in no group, for example
while its instantiation runs after `plugin.add`, is not found
(`not_found`).

```mermaid
flowchart TD
    CALL["plugin.move, plugin.paste<br/>track and group"]
    GROUP["the group the name picks<br/>on the track"]
    FIT{"the track can host plugins<br/>of the kind of the group,<br/>and the group has room"}
    RACK["the rack of the modulators<br/>that belong to no track"]
    NO["refused: unsupported"]
    TARGET["the target group"]
    CALL -->|"track given"| GROUP --> FIT
    CALL -->|"no track, group modulators"| RACK --> TARGET
    CALL -->|"no track, another group"| NO
    FIT -->|"yes"| TARGET
    FIT -->|"no"| NO
```

A track holds one group per kind: `instrument`, `midi_fx`, `inserts`
and `modulators`. An operation that puts plugins somewhere takes the
group by name and, for a group of a track, the track. Without a track
the target is the rack of the modulators that belong to no track, which
takes modulators only. A group takes plugins of its kind only, and the
track must be able to host them: instruments go to instrument tracks,
MIDI modifiers to channels with MIDI input and audio effects to
channels with audio output. An instrument group holds one plugin.

`plugin.paste` and `plugin.duplicate` import copies of plugins into
the project registry of the session, wait for their instantiation and
attach them, as `plugin.add` does for a new plugin. The report carries
the instantiations as one job. The job ends when no imported plugin is
pending or after 30 seconds; a plugin that failed to instantiate, or
that is still pending then, fails the job and the import is swept. The
clipboard services provide the clipboard and the project registry, so a
session without them refuses `plugin.copy`, `plugin.cut`, `plugin.paste`
and `plugin.duplicate` with `unavailable`.

`plugin.replace` instantiates the new plugin first and, when the
instantiation ended, removes the old plugin and puts the new one at its
position, in one undo step. The new plugin must be of the kind of the
group of the old one. A failed instantiation fails the job and changes
nothing.

## Chord Pads

A chord pad has no UUID. It is a position in the chord pad bank of the
project UI state, counting from 0. `chordpad.add`, `chordpad.set_descriptor`
and `chordpad.remove` take that position as `index`, and `chordpad.move`
takes two as `from` and `to`. `chordpad.list` returns the pads in bank
order with their positions, so a script or MCP client reads the position
from it. Inserting, removing or moving a pad changes the positions after
it; the expected revision of an Edit refuses an edit based on a position
from before such a change.

When the session has a chord pad bank, `OperationEnvironment` carries
it. A session without one refuses the `chordpad.*` operations with
`unavailable`.

## Where to Look

| File | Content |
|---|---|
| `operation.h` | Kinds, ids, reports, parameter specs, the naming rules |
| `typed_operation.h` | The declaration of an operation, the tool definition |
| `param_types.h` | The parameter types |
| `operation_registry.h` | Registration, dispatch by id |
| `operation_dispatcher.h` | The QObject that wraps a registry and an environment |
| `operation_context.h` | What a handler receives |
| `operation_environment.h` | The environment, the session hooks, the selection scopes |
| `builtin_operations.h` | `register_builtin_operations()` |
| `job.h` | The job tracker, and `call_when_job_ends()` for a caller that acts when a job ended |
| `job_operations.h` | `job.get` and `job.list` |
| `plugin_operations.h` | The `plugin.*` and `modulator.list` operations, and the identity of a plugin descriptor |
| `chord_pad_operations.h` | The `chordpad.*` operations |
