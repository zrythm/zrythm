<!---
SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
SPDX-License-Identifier: FSFAP
-->

# Zrythm Object Selection System

Zrythm has one selection system for every kind of arranger object. It
rests on the `ItemSelectionModel` of Qt and bridges the C++ models with
the QML views.

## Key Components

### Unified Model

[`UnifiedProxyModel`](../../src/frontends/gui/backend/unified_proxy_model.h)
puts the objects of several source models into one selection context:

- It derives from `QConcatenateTablesProxyModel` and holds objects of
  different kinds side by side, for example clips, markers, notes and
  automation points.
- `mapFromSource()` maps an index of a source model to its index in the
  unified model, and `mapToSource()` maps back. A view takes its index
  through `mapFromSource()` each time it needs one, because an index
  goes stale when rows change.
- `addSourceModel()` counts how often a model was added, and
  `removeSourceModel()` removes it after the last removal.

### Selection State of a View

[`SelectionTracker.qml`](../../src/frontends/gui/qml/utils/SelectionTracker.qml)
tells a view whether the user selected its object:

- `isSelected` is `true` when the selection model holds the object.
- The binding evaluates again on every change of the selection, and
  each evaluation calls `modelIndexProvider` for a fresh index.
- The arranger object views, the track views, the channel views, the
  plugin slot views and the modular view use it.

### Selection Controller

[`ArrangerObjectController`](../../src/frontends/gui/backend/arranger_object_controller.h)
hands the objects of a selection to the operations that act on them:

- Each method takes the selection model of its caller as an argument,
  so the controller holds no state of a view.
- `moveByTicks()` moves the selection through `arranger.move`, which
  refuses a move past the start of the timeline.
- The operation of a method records its change as commands over the
  selected objects. A move records one
  [`MoveArrangerObjectsCommand`](../../src/commands/move_arranger_objects_command.h)
  for all of them.

### Selection Feed

Each view reports its selection model to its session, so that operations
can act on what the user selected:

- [`SelectionFeed.qml`](../../src/frontends/gui/qml/components/SelectionFeed.qml)
  joins the selection model of a view to the `selectionSource` of the
  session under a scope while the view exists. The timeline, the MIDI,
  automation and chord editors, the track list and each plugin slot list
  use one.
- [`SelectionSource`](../../src/frontends/gui/backend/selection_source.h)
  answers, for a scope, with the selected objects of its models. Each
  object is a UUID and a kind name. A scope keeps one selection: when
  one of its views selects something, the other views of the scope lose
  their selection. The plugin slot lists are the views that share a
  scope.
- A view names its scope with a value of the `SelectionScope`
  enumeration, which is `Operations.SelectionScope` in QML.
  [operations_api.md](operations_api.md#selection-as-input) describes
  how operations read a scope. The project window keeps at least one
  track selected, so the `track` scope answers with at least one track
  while the window is open.

## QML Integration

### Object Views

An arranger object view tracks its selection like this
([`ArrangerObjectLoader.qml`](../../src/frontends/gui/qml/components/arranger/ArrangerObjectLoader.qml)):

```qml
SelectionTracker {
  modelIndexProvider: () => root.unifiedObjectsModel.mapFromSource(root.model.index(root.index, 0))
  selectionModel: root.arrangerSelectionModel
}
```

### Selection Logic

[`Arranger.qml`](../../src/frontends/gui/qml/components/arranger/Arranger.qml)
holds the rules, in `handleObjectSelection()` and
`selectObjectsInRectangle()`:

- A click selects the object alone.
- Ctrl+click selects the object on the press and toggles it on the
  release, so a Ctrl+drag always has a target.
- Shift+click adds the object to the selection. A range from the
  current object to the clicked one is not implemented.
- A drag on empty space draws a selection rectangle. The objects
  inside join the selection. Without Ctrl the old selection is cleared
  first.
- A new object is selected on its own with `selectSingleObject()`.

### Movement

The arranger moves the selection through the controller:

```qml
// inside the mouse area of Arranger.qml, shortened
function moveSelectionsX(ticksToMove: real) {
  root.arrangerObjectController.moveByTicks(root.arrangerSelectionModel, ticksToMove);
}
```

## Undo, Operations and the Selection

- Selecting pushes no command. The selection is a state of the GUI and
  leaves no history entry.
- One call of the controller is one operation. A move pushes one
  command for all selected objects, so a move of many objects is one
  undo step. Inside a gesture, the gesture is the undo step
  ([undo_system.md](undo_system.md#6-groups-macros-and-transactions)).
- The commands of a drag merge into one step
  ([undo_system.md](undo_system.md#merging)).
- When the history removes an object, the model drops its row and the
  selection model drops its index. A selection that held only that
  object is empty afterwards. The QML test
  `test_cancelledCreationIsReverted` in `tst_Arranger.qml` covers it.
- An undo or a redo that brings objects back selects nothing. Only the
  views select.
- An operation whose result the user should see selected returns the
  UUID strings of the new objects, and the view selects them with
  `selectObjectsByUuidStrings()`. Paste and duplicate work this way.

## Performance

- A view loads while its object lies in the viewport, with a buffer on
  each side. `ArrangerObjectLoader` is a `Loader` whose `active` property
  follows the position of the object, and it loads asynchronously.
- A drag moves the selected views through a transform and changes their
  width through a binding. The model changes through the operation that
  each pointer move calls, and the commands of the drag merge.
- One command carries every selected object, so one undo step reverts
  a move of any number of objects.
