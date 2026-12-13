// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQml.Models
import QtQuick
import QtTest
import QmlTests
import Zrythm
import ZrythmGui
import ZrythmStyle

TestCase {
  id: root

  height: 300
  name: "ArrangerObjectLoader"
  visible: true
  when: windowShown
  width: 600

  ArrangerObjectTestFixture {
    id: fixture
  }

  ListModel {
    id: sourceListModel

    ListElement {
      label: "row-0"
    }
  }

  UnifiedProxyModel {
    id: unifiedModel

    Component.onCompleted: unifiedModel.addSourceModel(sourceListModel)
  }

  ItemSelectionModel {
    id: selectionModel

    model: unifiedModel
  }

  Component {
    id: plainClipViewComponent

    Item {
    }
  }

  Component {
    id: markerWithOffsetComponent

    Item {
      readonly property real positionLeftOffset: -10.5

      height: 24
      width: 180
    }
  }

  Component {
    id: loaderHarnessComponent

    ArrangerObjectLoader {
      arrangerSelectionModel: selectionModel
      height: 48
      index: 0
      model: sourceListModel
      scrollViewWidth: 400
      scrollX: 0
      unifiedObjectsModel: unifiedModel
    }
  }

  function init(): void {
    selectionModel.clear();
    failOnWarning(/Binding loop detected/);
  }

  function test_movingClipOutOfViewportDeactivatesLoader(): void {
    const clip = fixture.createMidiClip(0, 960);
    const loader = createTemporaryObject(loaderHarnessComponent, root, {
      "arrangerObject": clip,
      "pxPerTick": 0.2,
      "sourceComponent": plainClipViewComponent
    }) as ArrangerObjectLoader;
    verify(loader !== null);
    compare(loader.active, true);
    tryCompare(loader, "status", Loader.Ready);
    verify(loader.status === Loader.Ready && loader.item !== null);

    // Moving the clip past the right viewport edge deactivates the loader
    clip.position.ticks = 5000;
    compare(loader.active, false);
    compare(loader.x, 1000);
  }

  function test_zoomingClipOutOfViewportDeactivatesLoader(): void {
    const clip = fixture.createMidiClip(1000, 1960);
    const loader = createTemporaryObject(loaderHarnessComponent, root, {
      "arrangerObject": clip,
      "pxPerTick": 0.1,
      "sourceComponent": plainClipViewComponent
    }) as ArrangerObjectLoader;
    verify(loader !== null);
    compare(loader.active, true);
    tryCompare(loader, "status", Loader.Ready);
    verify(loader.status === Loader.Ready && loader.item !== null);

    // Zooming in moves the clip past the right viewport edge
    loader.pxPerTick = 1.0;
    compare(loader.active, false);
    compare(loader.x, 1000);
  }

  function test_scrollingOffsetMarkerOutOfViewportDeactivatesLoader(): void {
    const marker = fixture.createMarker(1000);
    const loader = createTemporaryObject(loaderHarnessComponent, root, {
      "arrangerObject": marker,
      "pxPerTick": 0.1,
      "sourceComponent": markerWithOffsetComponent
    }) as ArrangerObjectLoader;
    verify(loader !== null);
    compare(loader.active, true);
    tryCompare(loader, "status", Loader.Ready);
    compare(loader.x, 100 - 10.5);

    // Scrolling past the marker deactivates the loader
    loader.scrollX = 1000;
    compare(loader.active, false);
    compare(loader.x, 100);
  }

  function test_labelObjectStaysActiveWhileLabelExtendsIntoViewport(): void {
    const marker = fixture.createMarker(1000);
    const loader = createTemporaryObject(loaderHarnessComponent, root, {
      "arrangerObject": marker,
      "pxPerTick": 0.1,
      "scrollX": 200,
      "sourceComponent": markerWithOffsetComponent
    }) as ArrangerObjectLoader;
    verify(loader !== null);
    // Marker at x = 100 has a 180 px label reaching x = 280, inside the
    // viewport starting at scrollX = 200
    compare(loader.active, true);
    tryCompare(loader, "status", Loader.Ready);
    loader.scrollX = 1000;
    compare(loader.active, false);
  }

  function test_customWidthSetsWidthAndDrivesCulling(): void {
    const marker = fixture.createMarker(1000);
    const loader = createTemporaryObject(loaderHarnessComponent, root, {
      "arrangerObject": marker,
      "customWidth": 800,
      "pxPerTick": 0.1,
      "scrollX": 700,
      "sourceComponent": plainClipViewComponent
    }) as ArrangerObjectLoader;
    verify(loader !== null);
    compare(loader.width, 800);
    compare(loader.objectEndX, 900);
    // Object spans x = [100, 900], intersecting the viewport [700, 1100]
    compare(loader.active, true);
    loader.scrollX = 900 + ZrythmTheme.scrollLoaderBufferPx + 1;
    compare(loader.active, false);
  }

  function test_centeredOnPositionOffsetsXByHalfWidth(): void {
    const marker = fixture.createMarker(1000);
    const loader = createTemporaryObject(loaderHarnessComponent, root, {
      "arrangerObject": marker,
      "centeredOnPosition": true,
      "customWidth": 12,
      "pxPerTick": 0.1,
      "sourceComponent": plainClipViewComponent
    }) as ArrangerObjectLoader;
    verify(loader !== null);
    compare(loader.width, 12);
    compare(loader.x, 94);
    compare(loader.objectEndX, 106);
  }

  function test_centeredObjectCullsSymmetricallyOnRightEdge(): void {
    const marker = fixture.createMarker(6000);
    const loader = createTemporaryObject(loaderHarnessComponent, root, {
      "arrangerObject": marker,
      "centeredOnPosition": true,
      "customWidth": 300,
      "pxPerTick": 0.1,
      "scrollX": 0,
      "sourceComponent": plainClipViewComponent
    }) as ArrangerObjectLoader;
    verify(loader !== null);
    // Object is centered at x = 600 with width 300, spanning [450, 750].
    // Viewport [0, 400] with 64 px buffer reaches 464, overlapping the left half.
    compare(loader.active, true);
    tryCompare(loader, "status", Loader.Ready);
    marker.position.ticks = 6200;
    // Centered at x = 620, left edge sits at 470 > 464.
    compare(loader.active, false);
  }

  function test_resizeDragUpdatesWidthAndCulling(): void {
    const clip = fixture.createMidiClip(1000, 2000);
    const loader = createTemporaryObject(loaderHarnessComponent, root, {
      "arrangerObject": clip,
      "pxPerTick": 0.1,
      "sourceComponent": plainClipViewComponent
    }) as ArrangerObjectLoader;
    verify(loader !== null);
    tryCompare(loader, "status", Loader.Ready);
    compare(loader.width, 100);
    compare(loader.undraggedWidth, 100);

    selectionModel.select(unifiedModel.mapFromSource(sourceListModel.index(0, 0)), ItemSelectionModel.Select);
    loader.dragMode = ArrangerDragState.DragMode.ResizeFromEnd;
    loader.dragDeltaPx = 50;
    compare(loader.width, 150);
    compare(loader.objectEndX, 250);
    compare(loader.undraggedWidth, 100);

    loader.dragMode = ArrangerDragState.DragMode.ResizeFromStart;
    loader.dragDeltaPx = 40;
    compare(loader.objectX, 140);
    compare(loader.x, 140);
    compare(loader.width, 60);
    compare(loader.objectEndX, 200);

    // Dragging the start edge past the right viewport boundary deactivates
    // the loader
    loader.dragDeltaPx = 500;
    compare(loader.active, false);
  }
}
