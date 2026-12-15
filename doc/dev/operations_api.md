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
    GUI["GUI operators<br/>src/actions"]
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
  asynchronous work.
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

A handler that starts asynchronous work calls `job_started`. It takes
the future of the work and the result of the call, and returns the
report the handler returns. When the handler returns, the dispatcher
registers the work with the job tracker of the session and puts the
job on the report. One invocation starts at most one job.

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

An operation that needs a hook the session did not provide refuses
with `unavailable`. A unit test that sets no status message sink can
call every operation and gets that refusal from `app.notify`, and one
that sets no quit request gets it from `app.quit`.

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

A descriptor describes an installed plugin. A descriptor is not an
object of the project, so it has no UUID. The identity of a plugin is
the name of its format and the identifier the format gives the plugin.
The identity does not name where the plugin is installed: a plugin
installed in two places has one identity and two descriptors. A
descriptor is told apart by its identity and its install location, and
`plugin.list` returns both:

| Field | Meaning |
|---|---|
| `protocol` | The plugin format. `Internal` is a plugin bundled with Zrythm. `LV2`, `VST3` and `CLAP` are scanned by Zrythm. `LADSPA` (GNU/Linux) and `AudioUnit` (macOS) are scanned by JUCE. |
| `unique_id` | Which plugin it is. The identifier the format gives each plugin, spelled as the format spells it: an LV2 URI, a CLAP id, a VST3 class ID. |
| `path_or_id` | Where this copy of the plugin is installed. For a format with plugin files, the absolute path of the file or bundle. For a bundled plugin, the key of the plugin. |

`path_or_id` names a file or bundle, and `unique_id` names one plugin
in it. One shared library can hold several plugins, and each of them
has its own `unique_id`:

```mermaid
flowchart LR
    lib["`/lib/Bundle.vst3`<br/>path_or_id"]
    lib -->|"unique_id AAA"| a["First"]
    lib -->|"unique_id BBB"| b["Second"]
    lib -->|"unique_id CCC"| c["Third"]
```

The format decides which identifier `unique_id` carries:

| Format | `unique_id` is |
|---|---|
| `VST3` | The class ID |
| `CLAP` | The plugin ID |
| `LV2` | The plugin URI |
| `Internal` | The key of the plugin |

`LADSPA` and `AudioUnit` give an integer identifier, which `unique_id`
carries as a decimal string.

A caller reads the identity and the install location of every installed
plugin with `plugin.list`, a Query. It takes `limit` and `cursor` like
every list query and returns one page in catalog order. Each entry
carries the identity and location fields, the `name`, `author` and
`category` of the plugin, and four flags that tell where the plugin can
be added:

- `is_instrument`: the plugin turns MIDI into audio.
- `is_midi_modifier`: the plugin has a MIDI output.
- `is_modulator`: the plugin has a CV output.
- `is_effect`: the plugin has a category other than instrument and
  MIDI, or it has no category and takes audio and returns audio.

`total_count` is the number of installed plugins. The catalog belongs
to the application, so its changes do not move the project revision.
`revision_changed` therefore reports the revision of the catalog: a
scan that adds or removes plugins between two pages shifts the rows,
and a caller that needs a consistent list restarts from the first page.
A session without a plugin catalog refuses `plugin.list` with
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
| `job.h` | The job tracker |
| `job_operations.h` | `job.get` and `job.list` |
| `plugin_operations.h` | `plugin.list` and the identity of a plugin descriptor |
