<!---
SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
SPDX-License-Identifier: FSFAP
-->

# Zrythm Undo/Redo Architecture

This document describes the undo history of a project: the commands, the
undo stack, the groups of commands, the revisions and the journal, and
the cooperation with the audio engine. The operations that push the
commands are described in [operations_api.md](operations_api.md).

## 1. Overview

- An edit of the project is an Edit operation. Its handler pushes
  commands through the `OperationContext` it receives, and the undo
  stack runs them.
- The model classes hold the data of the project. They know nothing
  about the history.
- A command is one reversible change. `redo()` applies it and `undo()`
  reverts it.
- The undo stack owns the commands that were pushed, the position for
  undo and redo, the groups of commands, the revision counter and the
  journal.
- There is one undo stack per project. `Session` in `src/bootstrap/`
  creates it with the project, and the GUI reaches it as
  `session.undoStack`.
- The stack runs on the thread of the session and synchronizes nothing.
  A caller on another thread hands its request to that thread first, as
  the MCP endpoint does.

## 2. Modules

```mermaid
graph TD
    model["Model<br/>src/structure, src/dsp"] --> commands["zrythm::commands<br/>src/commands"]
    commands --> undo["zrythm::undo<br/>src/undo"]
    undo --> operations["zrythm::operations<br/>src/operations"]
    operations --> bootstrap["zrythm::bootstrap<br/>src/bootstrap"]
    operations --> gui["GUI backend<br/>src/frontends/gui/backend"]
    operations --> scripting["Scripting<br/>src/frontends/scripting"]
    operations --> mcp["MCP<br/>src/frontends/mcp"]
    bootstrap --> gui
```

An arrow points from a module to a module it uses.

| Module | Holds |
|---|---|
| The model | The objects of the project, their factories and the registry |
| `zrythm::commands` | `Command`, `MacroCommand` and the concrete commands |
| `zrythm::undo` | `UndoStack` and the journal, in `undo_stack.{h,cpp}` and `journal.h` |
| `zrythm::operations` | `OperationContext`, which pushes the commands, and `TransactionTracker`, which holds the open group of a session |
| `zrythm::bootstrap` | `Session`, which creates the stack and connects it to the engine |

## 3. How an Edit Reaches the Model

```mermaid
sequenceDiagram
    participant C as Caller
    participant D as OperationDispatcher
    participant H as Handler
    participant S as UndoStack
    participant E as AudioEngine
    participant M as Model

    C->>D: track.set_name
    D->>D: check the expected revision and the open group
    D->>H: run the handler
    H->>S: push_command(RenameTrackCommand)
    S->>E: run with the engine cooperation the command asks for
    S->>M: redo()
    S->>S: append the command, raise the revision, add a journal entry
    S-->>H: true
    H-->>D: applied report
    D-->>C: report
    M-->>C: the views update through their bindings
```

The caller is a shell of the GUI backend, a script run or an MCP
client. All three go through the dispatcher, so the same checks and the
same history stand behind every edit.

An operation that adds an object makes the object through the factory of
the project, then pushes the command that adds it. For example,
`track.add` makes the track through the track factory and pushes an
`AddEmptyTrackCommand`.

## 4. Commands

`commands::Command` in
[`command.h`](../../src/commands/command.h) is the base class of every
command.

- `redo()` applies the change. It runs on the push and on each redo.
- `undo()` reverts the change.
- `text()` names the undo step. The history menu shows it and the
  journal records it.
- `engine_requirement()` states what the audio engine does while the
  command runs (see [Engine Cooperation](#8-engine-cooperation)).

The stack owns a command once it is pushed. Nobody copies or moves it.
The stack destroys a command that it refuses.

The handlers of the Edit operations create the commands. For example,
`track_operations.h` creates a `RenameTrackCommand`. The concrete
commands are in `src/commands/`, one file per change.

`MacroCommand` groups commands into one step. Its children run in order
on `redo()` and in reverse order on `undo()`. Only the stack creates
macros.

### Merging

A drag pushes one command per pointer event. The commands of such a
stream form one undo step, because a command can absorb the command
that follows it.

The stack offers each new command to the command that ran last: the
last child of the macro that is open, or, outside a macro, the entry
just below the history position. That command decides in `merge_with()`.
The default never merges.

| Command | Absorbs a command of the same class when |
|---|---|
| `MoveArrangerObjectsCommand` | it moves the same objects and changes the same property, within one second of its last `redo()` |
| `ResizeArrangerObjectsCommand` | it resizes the same objects at the same edge, within one second |
| `ChangeParameterValueCommand` | it changes the same parameter, within one second |
| `ChangeQObjectPropertyCommand` | it changes the same property of the same object with the same engine requirement, within one second |
| `UpdatePortConnectionCommand` | both allow merging, they change the same connection, and the new one comes within one second |
| `EditChordObjectCommand` | it edits the same chord object |

The absorbing command then stands for both changes: its `undo()` reverts
both and its `redo()` applies both. The stack destroys the absorbed
command.

The merge goes by time. Two calls of an MCP client that follow within
the second form one step in the same way.

## 5. The Stack

`UndoStack` in
[`undo_stack.h`](../../src/undo/undo_stack.h) holds the history as a
list of entries. An entry is one command or one macro. `index` is the
number of applied entries: the entries below it are done, and the
entries from it on can be redone.

### A Push

1. A push that arrives while the stack runs another command is refused
   with an error in the log. The stack returns `false`.
2. The stack asks the engine for the cooperation that the command
   declares. When the engine cannot cooperate, the stack destroys the
   command and returns `false`.
3. The stack runs `redo()`.
4. The stack offers the command to the command that ran last (see
   [Merging](#merging)). A merge destroys the new command.
5. Otherwise the stack appends the command. Outside a macro it first
   drops the entries above `index`, so a new edit ends the redo
   history.
6. The stack raises the revision and adds a journal entry.

Through an operation, a refused push makes the report of the handler an
error report.

### Undo, Redo and the Position

- `undo()` reverts the top applied entry and lowers `index`. `redo()`
  applies the next entry and raises `index`.
- Both return `false` and change nothing when there is no such entry,
  when a macro or a transaction is open, and when the engine refused
  the cooperation.
- Setting `index` moves the position one entry at a time, with undo and
  redo steps. It stops at the first step the engine refuses.
- `undoActions` lists the texts of the done entries, the most recent
  first. `redoActions` lists the texts of the entries to redo, the next
  one first.
- The stack emits `indexChanged`, `canUndoChanged`, `canRedoChanged`,
  `undoActionsChanged` and `redoActionsChanged` after each change of the
  history. A push into an open macro emits nothing. The signals come
  when the root macro closes.

### Undo Limit

`undoStackLength` in the settings sets the maximum number of entries. 0
means no limit. When a push or a closed macro brings the history over
the limit, the stack drops the oldest entries. A lower limit keeps the
existing entries until the next push.

## 6. Groups: Macros and Transactions

A group collects the commands that are pushed while it is open. Undo and
redo step over a closed group as one entry.

While any group is open, `undo()` and `redo()` return `false`, and
`canUndo` and `canRedo` are `false`.

### Macros

`beginMacro(text)` and `endMacro()` are for C++ code. QML cannot call
them. `ScopedMacro` ends the macro when it goes out of scope.

- `beginMacro()` only records the text. The stack creates the macro when
  the first command is pushed into it.
- A macro that received no command leaves no entry.
- A macro at the top level ends the redo history when it receives its
  first command.
- Macros nest. A macro begun inside a transaction becomes a child of the
  macro of that transaction.
- `endMacro()` is refused while the innermost open group is a
  transaction.

The macro of a recording take is the one plain macro of the application
([recording_architecture.md](recording_architecture.md#undo-integration)).

### Transactions

`begin_transaction(label)` returns a `Transaction` handle. The stack
refuses while a plain macro is open or a command is running.

- `commit()` closes the macro of the transaction. Its commands become
  one entry named `label`. A transaction that received no command
  becomes no entry.
- `abort()` reverts every command of the transaction in reverse order
  and removes them from the history. The revision keeps counting. The
  journal gets an entry of the kind `abort`. A transaction that received
  no command is dropped without a journal entry.
- Both refuse while an inner transaction is open, and while a macro
  begun inside the transaction is open. The transaction then stays
  open.
- `abort()` also refuses when the engine declines the cooperation the
  revert needs. The commands stay applied, and `abort()` can be called
  again.
- The destructor aborts a transaction that is still open. A macro that
  was left open inside the transaction is closed first.

Transactions can nest. The commit or the abort of an inner transaction
leaves the outer one open.

### One Group per Session

The stack accepts several groups at once. A session allows one.
`TransactionTracker` in
[`transaction_tracker.h`](../../src/operations/transaction_tracker.h)
holds the open group of the session with its owner.

| Who opens the group | The group |
|---|---|
| A gesture of the user in an arranger | A transaction that `GestureController` begins and ends |
| A script run | One step from a wait to the next, or a transaction of the script that spans waits |
| An MCP client | The transaction that it began with `transaction.begin` |
| A recording take | The plain macro `Record` |

While the group is open, only its owner may edit. An Edit of any other
caller is refused with `invalid_state`, and so is an Edit of a dispatch
that names no caller. Queries and Control operations pass.
`transaction.begin` is refused while a plain macro is open, while a
script runs, and while asynchronous work that ends with an edit runs. A
recording take commits the open group before its macro opens. A group
that stays open for five minutes without a call from its owner is
reverted, with a warning in the log. A group that is still open when
the session ends is committed.

[operations_api.md](operations_api.md#transactions) lists the refusals,
[the gestures of the GUI](operations_api.md#gestures-of-the-gui) and
[the idle lease](operations_api.md#the-idle-lease).

```mermaid
sequenceDiagram
    participant Q as Arranger in QML
    participant G as GestureController
    participant T as TransactionTracker
    participant S as UndoStack

    Q->>G: beginGesture(label)
    G->>T: transaction.begin
    T->>S: begin_transaction(label)
    Note over Q,S: each pointer move pushes a command<br/>into the open macro
    Q->>G: commitGesture()
    G->>T: transaction.commit
    T->>S: commit()
    Note over S: the history gains one entry<br/>named after the label
```

## 7. Revisions, State Ids and the Journal

### Revisions

The revision counts the mutations of the history. Every push, undo, redo
and abort raises it by one, and it starts at 0. A revision number is
never used twice, also not after an abort.

The report of every operation carries the revision before and after it.
An operation that needs the expected revision is refused when the caller
sends another number
([operations_api.md](operations_api.md#the-expected-revision)).

### State Ids and Unsaved Changes

`stateId()` identifies the state that the applied entries produce. It
is 0 when no entry is applied, else the revision of the last push into
the top applied entry. The same position gives the same id, also after
undo and redo. Every push gives a new id, also a push that merges.

The session keeps the state id at the start of a save that succeeded.
`hasUnsavedChanges` compares it with `stateId()` after each change of
the history. An undo back to the saved state clears the flag.

### The Journal

After each mutation the stack hands one `JournalEntry` to the receiver
of `set_journal_callback()`. An entry holds the revision, the kind and
the texts of some commands.

| Kind | The mutation | The texts |
|---|---|---|
| `push` | A command ran and was appended or absorbed | the command that ran |
| `undo` | The top applied entry was reverted | that entry |
| `redo` | The next entry was applied | that entry |
| `abort` | A transaction or `discard_from()` dropped commands | the label of the transaction, or the dropped entries |

The receiver runs synchronously after the mutation, in mutation order.
It must not block and must not edit the project. The stack holds one
receiver at a time. The MCP service sets it while it runs and publishes
the entries as the resource `zrythm://journal`
([mcp_frontend.md](mcp_frontend.md#resources)).

`discard_from(revision)` reverts and drops every entry that a push
touched at that revision or later. No code in `src/` calls it.

## 8. Engine Cooperation

The audio thread reads the data of the model. Some commands change data
that the audio thread reads, and some change the routing. The engine
pauses its processing while a command runs that changes data the audio
thread reads, and it builds the processing graph again after a change of
the routing.

Each command states its `EngineRequirement` at construction. The base
class has no default, so every command states one of:

| Value | The engine |
|---|---|
| `None` | keeps processing while the command runs |
| `PauseProcessing` | pauses processing while the command runs, because the change touches data that the audio thread reads in place and that cannot be changed on a swapped copy, as a live plugin instance. Data that can be swapped is published in a version instead, as the engine does for the tempo map, or changed in a graph that the engine publishes |
| `RebuildGraph` | keeps processing and builds the processing graph again after the command ran, because the routing changed |
| `PauseProcessingAndRebuildGraph` | pauses processing while the command runs and builds the processing graph again before the pause ends |

A command with a fixed requirement passes it in its constructor, for
example `AddEmptyTrackCommand` with `RebuildGraph`. A command whose
requirement depends on the change takes it as a constructor argument,
for example `ChangeQObjectPropertyCommand`. A command that changes data
the audio thread reads in place and also changes the routing declares
`PauseProcessingAndRebuildGraph`.

The requirement of a macro is the combination of what its children need.
The stack passes the action to the requester that it got at
construction, with the requirement. `Session` passes the requester that
`make_engine_cooperation_requester()` in `src/undo/` makes:
`PauseProcessing` runs the action with
`AudioEngine::with_paused_processing()`, `RebuildGraph` runs it with
`AudioEngine::run_then_rebuild_graph()`, `PauseProcessingAndRebuildGraph`
runs it inside a pause and publishes the new graph before the pause
ends, and `None` runs the action as it is. The requester runs the action
synchronously.

A graph that a rebuild publishes while processing runs is installed
before the cycles of the next buffer. A route whose latency changed
reads as far ahead of the playhead as its new latency from then on, so
its output is aligned again once that latency passed. A graph that a
rebuild publishes inside a pause is installed before the first cycle
after the resume, so a roll that starts then prerolls with the latency
of that graph.

When the engine cannot cooperate, because an offline render owns
processing, it drops the action. The push then returns `false` and the
command is destroyed. An undo or a redo does not run. A transaction
stays open, and its abort can be called again.

```mermaid
sequenceDiagram
    participant H as Handler
    participant S as UndoStack
    participant E as AudioEngine
    participant C as Command

    H->>S: push_command(AddEmptyTrackCommand)
    S->>C: engine_requirement()
    C-->>S: RebuildGraph
    S->>E: run_then_rebuild_graph(action)
    E->>C: redo()
    E->>E: rebuild_graph(): publish the new graph
    E-->>S: done
```

## 9. The QML Surface and the History Operations

`UndoStack` is a QML type that only the session creates. QML reads
`canUndo`, `canRedo`, `undoActions`, `redoActions` and `index`, and
calls `undo()` and `redo()`. Writing `index` steps through the history.
`macroActive()` tells whether a group is open.

```qml
// UndoSplitButton.qml
SplitButton {
  required property bool isUndo
  required property UndoStack undoStack

  enabled: (isUndo ? undoStack?.canUndo : undoStack?.canRedo) ?? false
  onClicked: isUndo ? undoStack.undo() : undoStack.redo()
}
```

Scripts and MCP clients use the operations `history.undo` and
`history.redo`. Both are Control operations, and both need the expected
revision, because they act on the history that the caller last saw. They
refuse with `invalid_state` when a group is open or when there is no
such step. They refuse with `unavailable` when the engine declined the
cooperation. The result names the text of the command under `undone` or
`redone`.

## 10. What Stays Outside the History

- A Control operation pushes no command. Transport control, the two
  history operations, and saving and loading a project are Control
  operations.
- The UI state of the project holds the tool, the snap settings and the
  settings of the editors. The project file saves it under `uiState`.
  No operation changes it, so it leaves no history entry.
- The selection of the views is a state of the GUI.
  [object_selection_system.md](object_selection_system.md) describes it.

## 11. Saving and the History

The history is not saved. The project document has an `undoHistory`
entry, and `UndoStack::to_json()` writes an empty object into it. A
project opens with an empty history, and the history ends with the
session.

## 12. Owner Handles in Commands

Arranger objects live inside owners: tracks, track lanes, automation
tracks, clip slots, the tempo and time-signature manager, and clips
that contain child objects. A command pushed today can be replayed much
later, after the user removed a lane or an automation track. A raw
owner pointer would then point to a destroyed object.

A command holds an owner handle for such an owner: a small value type
that pairs the registry identity of the owner with a reference that
keeps the owner alive.

- `ArrangerObjectOwnerRef`
  ([`arranger_object_owner_ref.h`](../../src/commands/arranger_object_owner_ref.h))
  is the handle of the commands that add and remove arranger objects.
  It stores a typed registry reference and resolves through the registry
  on every `resolve()` call, so an owner that was detached and attached
  again is still found.
- Owners with a command of their own use their typed reference
  directly. For example, `AddClipToClipSlotCommand` stores a
  `ClipSlotUuidReference`.
- Owner kinds without a registry identity fall back to raw owner
  pointers (`from_owner_pointers()`), with a warning in the log. Nothing
  keeps such an owner alive, so it must outlive the command.

`make_owner_ref()` creates a handle and throws when the owner is not
registered. A handler that pushes several commands creates all of them
before the first push, so a handle that fails leaves no part of a group
on the stack.

```mermaid
sequenceDiagram
    participant H as Handler
    participant S as UndoStack
    participant C as Command
    participant R as Registry

    H->>R: make_owner_ref(lane)
    R-->>H: owner handle
    H->>C: new AddArrangerObjectCommand(handle, clip)
    H->>S: push(C)
    S->>C: redo()
    C->>R: handle.resolve()
    R-->>C: the lane
    Note over S,C: later, after other edits
    S->>C: undo()
    C->>R: handle.resolve()
    R-->>C: the lane, found through<br/>its identity each time
```

A handle keeps its owner registered, and the project file stores every
registered object. A save after the user removed an owner therefore
writes that owner again, because a command on the history still holds
it. After the load the owner is in the registry and nothing in the
project refers to it.

## 13. Adding an Undoable Edit

1. Add the setter to the model class when it does not exist.
2. Add the command in `src/commands/`. State its engine requirement.
   Hold an arranger object's owner through an owner handle. Override
   `merge_with()` only for an edit that arrives as a stream.
3. Declare the operation in `src/operations/` with the kind `Edit`
   ([operations_api.md](operations_api.md#declaring-an-operation)). Its
   handler creates the command, pushes it through the context and notes
   the objects that changed.
4. Add a test of the command in `tests/unit/commands/` and a test of the
   operation in `tests/unit/operations/`.
5. Give the GUI a way to call the operation: a method of a shell in
   `src/frontends/gui/backend/`, which QML reaches through `session`.

## 14. Tests

- `tests/unit/undo/undo_stack_test.cpp` holds `UndoStackTest` for the
  stack and `TransactionTest` for the transactions, the revisions, the
  journal and `discard_from()`.
- `tests/integration/project_graph_change_test.cpp` runs the engine of a
  real project on the dummy audio interface while structural commands
  run through the undo stack.
- `tests/unit/commands/` holds one file per command: apply, revert and
  merge.
- `tests/unit/operations/` holds the tests of the operations, of the
  dispatcher and of the job tracker.
