.. SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _mcp-server:

MCP Server
==========

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Integrations page of the Preferences with the group
   :guilabel:`MCP Server` switched on, and the dialog
   :guilabel:`Access Token Created` over it: (1) the line under the
   switch with the address, (2) the address under the label
   :guilabel:`Server Address`, (3) the field with the secret, (4) the
   button :guilabel:`Copy`

The Model Context Protocol (MCP) lets a program ask another program to
do work. Zrythm runs an MCP server inside the application that offers
every operation of the open project (:ref:`operations`) as a tool, so
an AI assistant or another program can read the project, control the
playback and edit the project with the same operations as a script.
Every edit goes through the undo history and can be undone. The host
without a display, ``zrythm-headless``, serves the same server
(:doc:`/invoking-from-command-line/intro`).

Enabling the Server
-------------------

The page :guilabel:`Integrations` of the Preferences
(:ref:`preferences`) holds the settings of the server: the switch
:guilabel:`Enable MCP Server`, the field :guilabel:`MCP Port` and the
list :guilabel:`MCP Access Tokens`. The server is off by default. It
starts when it is switched on, a port is set and at least one access
token exists, and the line under the switch names the address the
clients connect to. When the server cannot start, the line under the
switch says :guilabel:`The server is not running.` and a notice below
the switch states the reason, such as a port that another program
uses. The window then shows the notification :guilabel:`MCP Server
Failed to Start`.

Each access token authenticates a client, and the requests that carry
the token count as one caller. Its grant decides what the client can
do, and the number of connections that use one token is not limited.
The button :guilabel:`Add Token…` opens the dialog :guilabel:`Add
Access Token`, which asks for a name and a grant. When that dialog is
accepted, the dialog :guilabel:`Access Token Created` shows the
address of the server and the secret of the token. Zrythm shows the
secret only once and stores only its hash, so a lost secret cannot be
read again: the token has to be removed with :guilabel:`Remove` and
added anew.

For a session that starts from a script or from a service, the
environment variables ``ZRYTHM_MCP_TOKEN`` and ``ZRYTHM_MCP_PORT``
replace the settings. ``ZRYTHM_MCP_TOKEN`` holds one or more tokens in
the form ``name:grant:secret``, separated by ``;``, where the grant is
``query``, ``control`` or ``full``, and ``ZRYTHM_MCP_PORT`` sets the
port. The Preferences page then shows a notice that the variable is
set, and its controls have no effect. When the token value or the port
is not valid, the server stays off for the session, and an empty
``ZRYTHM_MCP_TOKEN`` counts as unset.

Connecting
----------

The server listens on the local computer only, at
``http://127.0.0.1:<port>/mcp``. The default port is 7777. Port 0
makes the system choose a free port when the server starts, and the
line under the switch and the log of Zrythm name the port in use. A
client on another computer cannot reach the server. The address uses
``http`` without encryption.

Every request carries a token in the header ``Authorization`` as
``Bearer <secret>``. A request without a token, or with a secret the
server does not know, is refused with HTTP 401 before the protocol
sees it. A request that comes from a browser, which it shows by an
``Origin`` header, is refused with HTTP 403.

The server speaks MCP over Streamable HTTP and accepts two protocol
revisions: ``2026-07-28``, which keeps no state between requests, and
``2025-11-25``, which keeps a session that ``initialize`` starts. A
request names its revision in the header ``MCP-Protocol-Version``; a
request without the header belongs to ``2025-11-25``. A client
configures the address and the token in the fields it offers for a
remote server, with the header ``Authorization: Bearer <secret>``.
The server names itself ``zrythm``.

Adding the Server to a Client
-----------------------------

The snippets below add the server to common clients. Each one uses the
address of the server and the name ``zrythm``. A client that offers a
variable for a secret reads the secret from the environment variable
``ZRYTHM_MCP_SECRET``, which holds the secret alone, so the secret
stays out of the configuration file.

.. tab-set::

   .. tab-item:: OpenCode

      OpenCode reads the file ``opencode.jsonc`` of the project, or the
      file ``~/.config/opencode/opencode.json`` for every project. The
      entry sets ``oauth`` to ``false`` because the server uses only
      the header credential, and ``{env:NAME}`` reads the secret from
      the environment.

      .. code-block:: json

         {
           "$schema": "https://opencode.ai/config.json",
           "mcp": {
             "servers": {
               "zrythm": {
                 "type": "remote",
                 "url": "http://127.0.0.1:7777/mcp",
                 "oauth": false,
                 "headers": {
                   "Authorization": "Bearer {env:ZRYTHM_MCP_SECRET}"
                 }
               }
             }
           }
         }

   .. tab-item:: DSH

      DeepSeek Harness (DSH) takes an MCP server from a
      configuration-only bundle: a folder with the manifest
      ``package.json`` and the patch
      ``cordis.patch.yml``. The patch inserts the MCP client that ships
      with DSH. The ``!!js`` value is evaluated in the environment of
      the DSH process, so the secret stays out of these files.

      .. code-block:: json

         {
           "name": "@local/zrythm-mcp",
           "version": "1.0.0",
           "private": true,
           "dsh": { "bundle": { "patch": "./cordis.patch.yml" } }
         }

      .. code-block:: yaml

         - insert:
             - id: zrythm-mcp
               name: '@deepseek-ai/dsh-mcp-client'
               config:
                 serverName: zrythm
                 transport: streamable-http
                 url: http://127.0.0.1:7777/mcp
                 headers:
                   Authorization: !!js '`Bearer ${process.env.ZRYTHM_MCP_SECRET}`'
                 failOnStartupError: true

      In the window of DSH, :guilabel:`Plugins` > :guilabel:`Add plugin`
      installs the folder. The tools then appear as
      ``mcp__zrythm__<tool>``, and the plugin refuses to start when the
      server does not answer at startup.

   .. tab-item:: Claude Code

      The command adds the server to the local scope of the current
      project, with the secret on the command line. The JSON entry
      sits in ``.mcp.json`` at the root of the project, and the
      expansion ``${NAME}`` reads the secret from the environment.

      .. code-block:: console

         $ claude mcp add --transport http zrythm http://127.0.0.1:7777/mcp \
             --header "Authorization: Bearer <secret>"

      .. code-block:: json

         {
           "mcpServers": {
             "zrythm": {
               "type": "http",
               "url": "http://127.0.0.1:7777/mcp",
               "headers": {
                 "Authorization": "Bearer ${ZRYTHM_MCP_SECRET}"
               }
             }
           }
         }

   .. tab-item:: OpenAI Codex

      The file ``~/.codex/config.toml`` holds the servers of every
      project, and the file ``.codex/config.toml`` of a project holds
      the servers of that project, for projects that are trusted. The
      field ``bearer_token_env_var`` names an environment variable
      whose value the client sends as the bearer token.

      .. code-block:: toml

         [mcp_servers.zrythm]
         url = "http://127.0.0.1:7777/mcp"
         bearer_token_env_var = "ZRYTHM_MCP_SECRET"

   .. tab-item:: Cursor

      The file ``.cursor/mcp.json`` of a project holds the servers of
      that project, and ``~/.cursor/mcp.json`` holds the servers of
      every project. A remote server is recognized by its ``url``; no
      ``type`` key is needed. The expansion ``${env:NAME}`` reads the
      secret from the environment.

      .. code-block:: json

         {
           "mcpServers": {
             "zrythm": {
               "url": "http://127.0.0.1:7777/mcp",
               "headers": {
                 "Authorization": "Bearer ${env:ZRYTHM_MCP_SECRET}"
               }
             }
           }
         }

Grants
------

A grant covers the grants below it. The table names the grants as the
dialog :guilabel:`Add Access Token` does.

.. list-table::
   :header-rows: 1
   :widths: 24 76

   * - Grant
     - What the client can do
   * - Read Only
     - Calls the Query operations: it reads the project and changes
       nothing.
   * - Read & Control
     - Calls the Query and the Control operations: it reads the
       project, controls the playback and the live parameters, saves,
       and undoes or redoes edits. It cannot make new edits.
   * - Full Access
     - Calls every operation: it reads, controls and edits the
       project. Every edit it makes can be undone.

A tool needs the grant of the kind of its operation: a Query tool needs
Read Only, a Control tool Read & Control and an Edit tool Full Access.
Seven tools always need Full Access, whatever their kind:
``app_quit`` and ``project_load`` end the work of every caller in the
application, ``project_save_as`` writes to a directory the caller
names and can replace the project there, ``app_run_script`` calls any
operation the script names, and ``transaction_begin``,
``transaction_commit`` and ``transaction_abort`` group edits, because
an open transaction refuses the edits of every other caller. A call
over the grant of its token is refused with an error result that names
the grant and the tool, and the operation does not run.

Tools
-----

Every operation is one tool, named after its id with an underscore
instead of the dot, so the server offers the same tools as there are
operations in the reference (:ref:`scripting-api`). The input of a
tool takes the parameters of the operation, and when the operation
needs the expected revision (:ref:`operations`), the argument
``expected_revision`` as well. The description of a tool states what
the operation does and what its report holds in ``result``. The result
of a call is the report of the operation as JSON text, and the client
marks it as an error when the status is not ``applied``. For example,
``track_list`` takes the optional ``limit`` and ``cursor`` and returns
one page of tracks, ``track_set_name`` takes ``track``, ``new_name``
and ``expected_revision``, ``job_get`` takes the ``id`` of a job and
returns its report, and ``project_save`` takes no argument and starts
the save as a job.

A client groups calls into one undo step with ``transaction_begin``,
which takes an optional ``label`` and returns the ``id`` of the
transaction, ``transaction_commit`` and ``transaction_abort``, which
take the ``id``. While the transaction is open, the edits of every
other client and of the interface are refused with ``invalid_state``,
and a transaction that stays open for five minutes without a call from
its client is reverted.

Resources
---------

The server serves two resources as JSON text. ``zrythm://journal``
holds the last 256 entries of the undo history that the endpoint
received since it started, oldest first, each with its ``revision``,
its ``kind`` and its ``command_texts``, so a client sees every change
of the revision. A change of a setting starts the endpoint again, and
the journal then starts empty. ``zrythm://jobs`` holds the jobs of the
session in start order, each with its ``id``, its ``kind`` and its
``state``, so a client waits for the end of a job without calling
``job_get`` again and again. A client that subscribes to a resource
receives a notification each time the resource changes. Every token
can list, read and subscribe to the resources, whatever its grant is.

The Life Cycle of the Server
----------------------------

The server belongs to the open project. It starts when the project
session starts with the server enabled, and it stops and starts again
when a setting of the server changes. When a project is loaded, the
connection of the clients ends with the project that was open, and the
new project listens on the port of its own configuration, so the
clients connect again. The tool ``app_quit`` starts the quit 250
milliseconds after the operation is applied, and the quit then waits
for work in progress.

A request body may be up to 1 MiB; a larger body is refused with HTTP
413 before the protocol sees it. The server accepts up to 128
connections at a time, up to 16 sessions of the revision
``2025-11-25`` with up to 4 streams each, and it ends a session that
was idle for 30 minutes. A request over the connection, session or
stream limit is refused with HTTP 429.

What a Client Can Do
--------------------

A client with Full Access can call every operation the server offers,
which reads, controls and edits the project. ``project_load`` can
discard the unsaved changes of the open project when
``discard_unsaved_changes`` is set, and ``app_run_script`` runs any
script. In the window of Zrythm, the greeter asks about unsaved
changes before a project is closed, also when a client sets
``discard_unsaved_changes``. A client that only reads the project or
controls the playback needs no Full Access: Read Only or Read &
Control is enough for it.
