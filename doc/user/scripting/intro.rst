.. SPDX-FileCopyrightText: © 2020, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _scripting:

Scripting
=========

Zrythm does every change to a project through operations: adding a
track, renaming it, starting playback, saving, undoing. A script calls
the same operations from JavaScript, and an MCP client calls them over
the Model Context Protocol, so both can do what the interface does,
and every edit they make enters the undo history. The first page of
this chapter explains the operations and the report each call returns.
The second page shows how to write and run a script, the third how to
connect an MCP client, and the last part is the reference of every
operation with its parameters and its result.

.. toctree::
   :maxdepth: 2

   overview
   scripts
   mcp-server
   api
