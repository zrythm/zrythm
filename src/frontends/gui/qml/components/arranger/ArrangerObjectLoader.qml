// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import Zrythm
import ZrythmGui
import ZrythmStyle

Loader {
  id: root

  readonly property real _computedWidth: {
    if (root.customWidth >= 0)
      return root.customWidth;
    if (root.arrangerObject.length === null)
      return 0;
    const base = root.undraggedWidth;
    if (root.selectionTracker.isSelected) {
      if (root.dragMode === ArrangerDragState.DragMode.ResizeFromEnd)
        return Math.max(base + root.dragDeltaPx, 2);
      if (root.dragMode === ArrangerDragState.DragMode.ResizeFromStart)
        return Math.max(base - root.dragDeltaPx, 2);
    }
    return base;
  }
  // Right-side extent reserved when culling objects without a model length or
  // customWidth.
  readonly property real _cullExtent: (root.customWidth >= 0 || root.arrangerObject.length !== null) ? root._computedWidth : root._unboundedCullExtentPx
  readonly property real _cullStartX: root.objectX - (root.centeredOnPosition ? root._cullExtent / 2 : 0)
  readonly property bool _dragActive: tracker.isSelected && root.dragMode !== ArrangerDragState.DragMode.None && root.dragMode !== ArrangerDragState.DragMode.Velocity
  readonly property real _unboundedCullExtentPx: 512
  required property ArrangerObject arrangerObject
  required property ItemSelectionModel arrangerSelectionModel
  // When true, the delegate is centered on its position instead of having its
  // top-left corner there (used by point-like objects such as automation points).
  property bool centeredOnPosition: false
  // Explicit width override in pixels. Negative values use arrangerObject.length
  // when present, or the loaded item's width.
  property real customWidth: -1
  property real dragDeltaPx: 0
  property real dragDeltaY: 0
  property int dragMode: ArrangerDragState.DragMode.None
  required property int index
  property bool isLoopResize: false
  required property var model
  // Right edge used for viewport culling, derived purely from input geometry.
  readonly property real objectEndX: root.objectX + (root.centeredOnPosition ? root._cullExtent / 2 : root._cullExtent)
  readonly property real objectX: {
    const base = posTracker.timelineTicks * root.pxPerTick;
    if (root._dragActive && root.dragMode === ArrangerDragState.DragMode.ResizeFromStart)
      return base + root.dragDeltaPx;
    return base;
  }
  required property real pxPerTick

  // Content offset for normal (Bounds) resize from start. Non-zero only when
  // the left edge is being dragged and this is NOT a loop-resize. Loop resize
  // keeps content in place; normal resize clips it from the left.
  readonly property real resizeContentOffset: (root._dragActive && root.dragMode === ArrangerDragState.DragMode.ResizeFromStart && !root.isLoopResize) ? root.dragDeltaPx : 0
  required property real scrollViewWidth
  required property real scrollX
  readonly property alias selectionTracker: tracker

  // The width this loader would have without any drag override. Clip views
  // bind this to their canvas item's referenceWidth so content density stays
  // constant during resize drag.
  readonly property real undraggedWidth: root.arrangerObject.length !== null ? Math.max((posTracker.timelineEndTicks - posTracker.timelineTicks) * root.pxPerTick, 2) : 0
  required property UnifiedProxyModel unifiedObjectsModel

  // Viewport culling
  active: root.objectEndX + ZrythmTheme.scrollLoaderBufferPx >= root.scrollX && root._cullStartX <= (root.scrollX + root.scrollViewWidth + ZrythmTheme.scrollLoaderBufferPx)
  asynchronous: true
  visible: root.status === Loader.Ready
  // Views whose glyphs extend left of their position (marker heads)
  // expose positionLeftOffset so the whole visible area sits inside
  // the item's bounds
  x: root.objectX - (root.centeredOnPosition ? root.width / 2 : 0)
    + (root.item ? (root.item.positionLeftOffset ?? 0) : 0)

  // Move: GPU Translate (zero re-rendering). Resize handled via width/x
  // override above + Binding below — content clips/extends without stretching.
  transform: Translate {
    x: (root._dragActive && root.dragMode === ArrangerDragState.DragMode.Move) ? root.dragDeltaPx : 0
    y: (root._dragActive && root.dragMode === ArrangerDragState.DragMode.Move) ? root.dragDeltaY : 0
  }

  // Width from customWidth or from the object's bounds, including resize
  // preview.
  Binding on width {
    value: root._computedWidth
    when: root.customWidth >= 0 || root.arrangerObject.length !== null
  }

  TimelinePositionTracker {
    id: posTracker

    arrangerObject: root.arrangerObject
  }

  SelectionTracker {
    id: tracker

    modelIndexProvider: () => root.unifiedObjectsModel.mapFromSource(root.model.index(root.index, 0))
    selectionModel: root.arrangerSelectionModel
  }
}
