<!---
SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
SPDX-License-Identifier: FSFAP
-->

# MCP Frontend

This document describes the frontend in
[`src/frontends/mcp/`](../../src/frontends/mcp/) that exposes the
operations of a project session over the Model Context Protocol (MCP).
The MCP server library serves the protocol, see
[mcp_server.md](mcp_server.md). The frontend owns the life cycle of the
endpoint, the access tokens, the route from a tool call to an
operation, and the resources the endpoint serves.

## Layers

```mermaid
flowchart TB
    CLIENT["MCP client"]
    GUI["GUI"]

    subgraph main["Main thread"]
        SVC["McpService<br/>state, configuration, dispatch"]
        DISP["OperationDispatcher"]
        SVC -->|"runs every allowed call"| DISP
    end

    subgraph worker["Worker thread"]
        CTRL["McpWorkerController"]
        SRV["McpServer&lt;TokenIdentity&gt;<br/>from the server library"]
        CTRL -->|"starts, fulfills calls"| SRV
    end

    GUI -->|"reads the state"| SVC
    CLIENT -->|"HTTP"| SRV
    SRV -->|"authenticated requests"| CTRL
    CTRL -->|"allowed calls"| SVC
    DISP -->|"undo journal entries"| CTRL
    DISP -->|"jobs"| CTRL
```

- **`McpEndpoint`** is the state of the endpoint that the GUI shows:
  `Off`, `Starting`, `Listening` or `Failed`. `Failed` comes with a
  text that says what failed, and `Listening` comes with the port in
  use.
- **`McpService`** is the endpoint of one project session. It lives on
  the main thread. It applies a configuration, which starts, restarts
  or stops the endpoint. It runs every tool call through the operation
  dispatcher, and it publishes the entries of the undo journal and the
  jobs of the session as the resources `zrythm://journal` and
  `zrythm://jobs`.
- **`McpWorkerController`** runs the server and its transport on the
  worker thread. It authenticates each request against the token
  hashes, checks the grant of a call, hands an allowed call to the
  service, and fulfills the call when the service returns the report.
  It holds the two resources and answers the reads of the clients.
- **`McpWorkerThread`** owns the worker thread and the controller on it.
  It starts the server when it is created. Destroying it ends the
  endpoint: the stop is queued on the worker thread after everything the
  main thread queued before it, so the thread answers the calls whose
  dispatch is done, and the server writes their replies before it closes
  its sockets.
- **`McpToolCatalog`** is the snapshot of the operations as tools,
  taken at each start of the endpoint. The worker thread reads it
  without synchronization.

## Tools

Every operation is one tool, named `{group}_{function}`, for example
`track_set_name`. The definition of a tool is the one the operation
builds: its parameters, and `expected_revision` as a required argument
for an operation that needs the revision. The result of a call is the
report of the operation as JSON, in the text of the result. A refused
or failed operation gives an error result, and the client reads
`refusal_kind` and `message` from the report.

`app_quit` asks the application to end. It is a Control operation with
no parameters, and it needs the `full` grant. The application starts
the quit 250 ms after it applies the operation, which gives the
endpoint time to send the reply of the call. The quit waits for a
project creation, a project load, a save or a script run that is in
progress, up to 30 s.

`app_run_script` runs the JavaScript source in `source` against the
project, under the optional `name` that appears in error messages and
the undo history. It is a Control operation that needs the `full`
grant, because the script calls any operation. The call applies when
the run started and carries the run in `job`; the report of the job
holds the value the script returned, as plain data in `result.value`,
or fails with the message of a script that failed, with its line, or
was stopped. Everything the script edits between two waits for a job
is one undo step, and a step that fails is reverted. The call is
refused with `invalid_state` while another run is in progress, and a
script that calls `app_run_script` gets that refusal, so scripts do
not nest. `app_check_script` checks the syntax of `source` without
running it: a Query that reports the first syntax error in
`result.errors`, a list with at most one element of `line` and
`message`. The
[scripting frontend](scripting_frontend.md) describes the script
surface.

`transaction_begin`, `transaction_commit` and `transaction_abort` group
edits into one undo step. `transaction_begin` takes the optional
`label` of the undo step ("Transaction" when absent) and returns the id
of the transaction in `result.id`; the other two take that `id`. The
edits between `transaction_begin` and `transaction_commit` become one
undo step, and `transaction_abort` reverts them. Every request of one
token comes from the same caller, so a client begins and ends a
transaction over several requests. While the transaction is open, the
edits of every other token, and of the GUI, are refused with
`invalid_state`. The three tools are Control operations and need the
`full` grant, because an open transaction refuses the edits of every
other caller. A transaction that a client leaves open is reverted after
five minutes without a call from its token. `transaction_begin` is
refused with `invalid_state` while a transaction is open, while a
script runs and while work that ends with an edit runs; see
[Transactions](operations_api.md#transactions).

`project_save` starts a save of the project to its directory. It is a
Control operation with no parameters, and it needs the `control`
grant. The call is applied when the save started and reports the
directory in `result.path` and the save in `job`. The save is
asynchronous work: the session reports its outcome to the user
(`savingChanged`, `hasUnsavedChangesChanged` and `saveFailed`), and the
client reads it from `job_get` or from the
[jobs resource](#resources). The call is refused with
`invalid_state` when the project has no directory or a save is already
running, and with `unavailable` when the save cannot start.

`project_save_as` starts a save of the project to `path`, which then
is the directory of the project; the title of the project and its
audio pool move with it. It is a Control operation with `path` (the
directory of the copy, or the project file in it) and `overwrite`
(whether to replace a project that exists there), and it needs the
`full` grant, because it writes to a directory the caller names and
can replace the project there. The call is applied when the save
started, reports the new directory in `result.path` and carries the
save in `job`, as with `project_save`. The call is refused with
`invalid_parameter` when `path` is the directory of the open project
(which `project_save` saves), when it is an existing file with another
name than a project file, when the name of the directory is not a file
name, or when the target holds unrelated files; with `not_found` when
the parent directory does not exist or is not a directory; with
`unavailable` when the target cannot be inspected or the save cannot
start; with `already_exists` when a project exists there and
`overwrite` is false; and with `invalid_state` while a save runs.

`job_get` returns the report of the call that started a job, as it is
now. It is a Query operation with `id` (the UUID of the job, which the
`job` member of a report holds) and it needs the `query` grant. The
result holds the report of the call: `applied` while the job runs and
after it succeeded, and `error` with the reason after the job failed
or was canceled. The call is refused with `not_found` when the session
holds no job with the UUID. `job_list` lists the jobs of the session in
start order, one page at a time. It is a Query operation with the
optional `limit` and `cursor`, and it needs the `query` grant. Both
tools return the reports of every job of the session, also the jobs of
operations that need the `control` or the `full` grant: today the
directory of a save and the error of a failed save. The
[jobs resource](#resources) changes when a job starts or ends, so a
client can wait for the end of a job instead of asking again.

`project_load` asks the host to open the project at `path` in place of
the open one. It is a Control operation with `path` (a project
directory or a project file) and `discard_unsaved_changes` (whether
the open project may end with unsaved changes), and it needs the
`full` grant, because it ends the open project of every caller. The
call is refused with `not_found` when the path names no project; with
`unavailable` when the path cannot be inspected or the host of the
session cannot open another project; and with `invalid_state` when
the open project has unsaved changes and `discard_unsaved_changes` is
false, while a save runs, or when the host refuses the request: no
project is open, or a project creation, load or replacement is in
progress. The call is applied when the host accepted the request; the
host reports the outcome of the load. The open project ends when its
saves and the job of a script run against it ended, so a load that is
asked for while a script runs waits for the run. The endpoint belongs
to the session, so the connection of the client ends with the open
project, and the new session listens on the port of its own
configuration. In the host with a display, the request goes through
the greeter, which asks the user about unsaved changes before it
closes the project window, also when `discard_unsaved_changes` is true.

## Resources

The endpoint serves two resources. The text of each is JSON, with the
mime type `application/json`.

| URI | Content |
|---|---|
| `zrythm://journal` | The last 256 entries of the undo history journal, oldest first |
| `zrythm://jobs` | The jobs of the session, in start order |

The journal is an object with one member, `entries`. Each entry has
`revision`, `kind` (`push`, `undo`, `redo` or `abort`) and
`command_texts`. Each mutation of the undo stack adds an entry.

The jobs are an object with one member, `jobs`. Each job has `id`,
`kind` and `state` (`running`, `succeeded`, `failed` or `canceled`),
and `error` after it failed. The resource holds the jobs that the
session keeps: the running jobs and the last 100 that ended (see
[Jobs](operations_api.md#jobs)).

A client that wants to know when a resource changes subscribes to its
URI; [mcp_server.md](mcp_server.md) describes how each protocol
revision does it. The endpoint then sends
`notifications/resources/updated` for the URI on each change. The
notification names the URI, and the client reads the resource for the
new content. The resource holds the new content before the
notification goes out, so a read that follows a notification returns
the content that the notification is about.

Every authenticated token can list, read and subscribe to the
resources, whatever its grant is. The instructions of the server name
both resources.

## Tokens and grants

| Grant | Allows |
|---|---|
| `query` | Query operations |
| `control` | Query and Control operations |
| `full` | Query, Control and Edit operations |

Every request carries a bearer token. The endpoint stores each token
as its name, its grant and the SHA-256 of its secret. A request with
no token, or with a secret the endpoint does not know, gets 401 before
the protocol sees it.

A tool needs the grant of its operation's kind, except `app_quit`,
`project_load`, `project_save_as`, `app_run_script` and the three
`transaction_*` tools, and the catalog names the grant each tool needs.
The worker refuses a call when the
grant of the token does not cover the grant of the tool. The refusal is
an error result that names the grant and the tool, and the operation
does not run.

## Configuration

The settings hold whether the endpoint is enabled, its port and its
tokens. The process environment overrides them:

- `ZRYTHM_MCP_TOKEN` holds one or more entries of the form
  `name:grant:secret`, separated by `;`. The endpoint starts with
  these tokens.
- `ZRYTHM_MCP_PORT` sets the port.

A malformed entry, a secret that two entries share, or a port that is
not a TCP port number turns the endpoint off. The settings do not take
over in that case, so the endpoint never runs with credentials the
environment did not name. The preferences page shows that the
environment overrides the settings.

The endpoint listens on 127.0.0.1. The port 0 makes the system choose
a free port at startup. The endpoint reports the port in use while it
listens, and the preferences page shows it in the address of the
server. The log line `MCP endpoint listening on 127.0.0.1:<port>` names
the port too, which is how a script that starts the application finds
a chosen port.

## Tests

The unit tests are in
[`tests/unit/frontends/mcp/mcp_test.cpp`](../../tests/unit/frontends/mcp/mcp_test.cpp).
The end-to-end tests in
[`tests/e2e/mcp_test.cpp`](../../tests/e2e/mcp_test.cpp) start the
application and drive its endpoint from outside with a raw TCP client.

The CLI of the official MCP Inspector is the second client of the
end-to-end tests. [`tools/mcp-inspector/`](../../tools/mcp-inspector/)
pins its version in a lock file. A test with the Inspector runs when
`ZRYTHM_MCP_INSPECTOR_COMMAND` names the CLI, and is skipped otherwise.
The Debug build job of GNU/Linux in CI installs the pinned version with
`npm ci` and sets the variable.
