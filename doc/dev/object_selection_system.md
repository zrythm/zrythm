<!---
SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
SPDX-License-Identifier: FSFAP
-->

# Zrythm Object Selection System

## Core Architecture

Zrythm uses a unified selection system that handles multiple arranger object types through Qt's [`ItemSelectionModel`](src/frontends/gui/qml/components/arranger/Arranger.qml:55). The system bridges C++ models with QML views through several key components.

## Key Components

### Unified Model
[`UnifiedProxyModel`](src/frontends/gui/backend/unified_proxy_model.h:12) aggregates multiple source models into a single selection context:
- Maps source indices to unified indices with [`mapFromSource()`](src/frontends/gui/backend/unified_proxy_model.h:22)
- Supports mixed object types (regions, markers, notes, automation points)

### Selection Tracking
[`SelectionTracker.qml`](src/frontends/gui/qml/utils/SelectionTracker.qml) provides per-object selection state:
- Tracks [`isSelected`](src/frontends/gui/qml/utils/SelectionTracker.qml:10) property
- Connects to global selection model changes
- Used by all arranger object views

### Selection Controller
[`ArrangerObjectController`](src/frontends/gui/backend/arranger_object_controller.h) hands the objects of a selection to the operations that act on them:
- [`moveByTicks()`](src/frontends/gui/backend/arranger_object_controller.h) moves the selection through `arranger.move`, which refuses a move past the start of the timeline
- Each operation records its change as an undoable command, such as [`MoveArrangerObjectsCommand`](src/commands/move_arranger_objects_command.h)

### Selection Feed
Each view reports its selection model to its session, so that operations can act on what the user selected:
- [`SelectionFeed.qml`](src/frontends/gui/qml/components/SelectionFeed.qml) joins the selection model of a view to the `selectionSource` of the session under a scope while the view exists. The timeline, the MIDI, automation and chord editors, the track list and each plugin slot list use one.
- [`SelectionSource`](src/frontends/gui/backend/selection_source.h) answers, for a scope, with the selected objects of its models. Each object is a UUID and a kind name. A scope keeps one selection: when one of its views selects something, the other views of the scope lose their selection. The plugin slot lists are the views that share a scope.
- A view names its scope with a value of the `SelectionScope` enumeration, which is `Operations.SelectionScope` in QML. [operations_api.md](operations_api.md) describes how operations read a scope. The project window keeps at least one track selected, so the `track` scope answers with at least one track while the window is open.

## QML Integration

### Object Views
Each arranger object view integrates selection through:
```qml
SelectionTracker {
    unifiedModelIndex: unifiedObjectsModel.mapFromSource(sourceModel.index(index, 0))
    selectionModel: arrangerSelectionModel
}
```

### Mouse Handling
[`Arranger.qml`](src/frontends/gui/qml/components/arranger/Arranger.qml:325) handles movement:
```qml
function moveSelectionsX(ticksDiff) {
    arrangerObjectController.moveByTicks(arrangerSelectionModel, ticksDiff);
}
```

### Selection Logic
[`handleObjectSelection()`](src/frontends/gui/qml/components/arranger/Arranger.qml:87) manages selection modes:
- Single click: Clear and select
- Ctrl+click: Toggle selection
- Shift+click: Range selection (TODO)

## Movement Implementation

The [`MoveArrangerObjectsCommand`](src/commands/move_arranger_objects_command.h):
- Stores original positions for undo/redo
- Applies tick delta to all selected objects
- Handles mixed object types transparently

## Performance

- Lazy loading with visibility-based activation
- Efficient index mapping through unified model
- Batch processing of selected objects

This system provides consistent selection behavior across all arranger object types with full undo/redo support and Qt-native integration.
