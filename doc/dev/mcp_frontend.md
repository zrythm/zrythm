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
endpoint, the access tokens, and the route from a tool call to an
operation.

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
```

- **`McpEndpoint`** is the state of the endpoint that the GUI shows:
  `Off`, `Starting`, `Listening` or `Failed`. `Failed` comes with a
  text that says what failed, and `Listening` comes with the port in
  use.
- **`McpService`** is the endpoint of one project session. It lives on
  the main thread. It applies a configuration, which starts, restarts
  or stops the endpoint. It runs every tool call through the operation
  dispatcher, and it forwards the entries of the undo journal to the
  clients as the resource `zrythm://journal`.
- **`McpWorkerController`** runs the server and its transport on the
  worker thread. It authenticates each request against the token
  hashes, checks the grant of a call, hands an allowed call to the
  service, and fulfills the call when the service returns the report.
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
project creation, a project load or a save that is in progress, up to
30 s.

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

A tool needs the grant of its operation's kind, and the catalog names
the grant each tool needs. The worker refuses a call when the grant of
the token does not cover the grant of the tool. The refusal is an error
result that names the grant and the tool, and the operation does not
run.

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
