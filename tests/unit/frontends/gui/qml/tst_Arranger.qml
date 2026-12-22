// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtQml.Models
import QtTest
import QmlTests
import Zrythm

TestCase {
  id: root

  // The session of the fixture, for the tests
  readonly property ProjectSession session: fixture.session

  name: "Arranger"
  visible: true
  when: windowShown

  height: 300
  width: 800

  ProjectSessionFixture {
    id: fixture
  }

  // A tempo map arranger over the session of the fixture
  Component {
    id: arrangerComponent

    TempoMapArranger {
      anchors.fill: parent

      arrangerObjectController: fixture.session.arrangerObjectController
      arrangerSelectionModel: ItemSelectionModel {
        model: unifiedModel
      }
      clipEditor: fixture.session.uiState.clipEditor
      editorSettings: fixture.session.uiState.timeline
      gestureController: fixture.session.gestureController
      laneHeight: 20
      laneSpacing: 4
      objectCreator: fixture.session.arrangerObjectCreator
      ruler: Ruler {
        editorSettings: fixture.session.uiState.timeline
        snapGrid: fixture.session.uiState.snapGridTimeline
        tempoMap: fixture.session.project.tempoMap
        transport: fixture.session.project.transport
        transportController: fixture.session.transportController
      }
      snapGrid: fixture.session.uiState.snapGridTimeline
      tempoMap: fixture.session.project.tempoMap
      tempoObjectManager: fixture.session.project.tempoObjectManager
      tool: fixture.session.uiState.tool
      transport: fixture.session.project.transport
      transportController: fixture.session.transportController
      undoStack: fixture.session.undoStack
      unifiedObjectsModel: UnifiedProxyModel {
        id: unifiedModel

        Component.onCompleted: unifiedModel.addSourceModel(fixture.session.project.tempoObjectManager.tempoObjects)
      }
    }
  }

  function initTestCase(): void {
    fixture.createSession();
    verify(root.session !== null);
  }

  function cleanupTestCase(): void {
    fixture.destroySession();
  }

  // Each test starts from the state the session was made in
  function init(): void {
    // A test that failed may have left its gesture open
    const gestures = root.session.gestureController;
    if (gestures.openGesture !== "")
      gestures.abortGesture(gestures.openGesture);
    while (root.session.undoStack.canUndo)
      root.session.undoStack.undo();
    root.session.uiState.tool.toolValue = ArrangerTool.Select;
  }

  // Makes a tempo map arranger over the session
  function makeArranger(): TempoMapArranger {
    const arranger = createTemporaryObject(arrangerComponent, root, {}) as TempoMapArranger;
    verify(arranger !== null);
    tryCompare(arranger, "width", root.width);
    return arranger;
  }

  // The mouse area of @p item that handles the gestures of the arranger:
  // the first one below it that keeps the coordinates of the press
  function gestureMouseArea(item: Item): var {
    if (item instanceof MouseArea && "startCoordinates" in item)
      return item;
    for (let i = 0; i < item.children.length; ++i) {
      const found = gestureMouseArea(item.children[i]);
      if (found !== null)
        return found;
    }
    return null;
  }

  // The first view of an arranger object below @p item, or null
  function firstObjectView(item: Item): var {
    if (item instanceof ArrangerObjectBaseView)
      return item;
    for (let i = 0; i < item.children.length; ++i) {
      const found = firstObjectView(item.children[i]);
      if (found !== null)
        return found;
    }
    return null;
  }

  // The view of the only tempo object of the arranger, once it is shown
  function waitForTempoObjectView(arranger: Item): Item {
    let view = null;
    tryVerify(() => {
      view = firstObjectView(arranger);
      return view !== null
        && view.parent?.visible === true
        && view.width > 0
        && view.height > 0;
    });
    return view;
  }

  // The eraser gesture runs from the press to the release, and the
  // release ends it
  function test_eraserGestureRunsFromPressToRelease(): void {
    const arranger = makeArranger();
    const area = gestureMouseArea(arranger);
    verify(area !== null);
    root.session.uiState.tool.toolValue = ArrangerTool.Eraser;

    mousePress(area, 400, 5, Qt.LeftButton);

    compare(root.session.gestureController.openGesture !== "", true);

    mouseRelease(area, 400, 5, Qt.LeftButton);

    compare(root.session.gestureController.openGesture, "");
    // Nothing was under the eraser, so the gesture left no undo step
    compare(root.session.undoStack.index, 0);
  }

  // A double-click on empty space creates a tempo object in one
  // gesture. The release of the second click ends the gesture.
  function test_doubleClickCreationIsOneEndedGesture(): void {
    const arranger = makeArranger();
    const area = gestureMouseArea(arranger);
    verify(area !== null);
    const objects = root.session.project.tempoObjectManager.tempoObjects;
    const countBefore = objects.rowCount();

    mouseDoubleClickSequence(area, 400, 5);

    compare(objects.rowCount(), countBefore + 1);
    compare(root.session.gestureController.openGesture, "");
    compare(root.session.undoStack.canUndo, true);
    compare(root.session.undoStack.index, 1);
    compare(root.session.undoStack.undoActions, ["Create Tempo Object"]);
  }

  // A gesture that gets a cancel, as when the arranger is hidden while
  // the mouse is pressed, ends with an abort: the object it erased
  // comes back, and the history holds no step of the gesture
  function test_cancelledGestureIsReverted(): void {
    const arranger = makeArranger();
    const area = gestureMouseArea(arranger);
    verify(area !== null);
    const objects = root.session.project.tempoObjectManager.tempoObjects;
    const countBefore = objects.rowCount();
    const object = root.session.arrangerObjectCreator.addTempoObject(140, TempoEventWrapper.Linear, 2000);
    verify(object !== null);
    const view = waitForTempoObjectView(arranger);
    const center = view.mapToItem(area, Qt.point(view.width / 2, view.height / 2));
    root.session.uiState.tool.toolValue = ArrangerTool.Eraser;
    let canceledCount = 0;
    area.canceled.connect(() => ++canceledCount);

    mousePress(area, center.x, center.y, Qt.LeftButton);

    compare(objects.rowCount(), countBefore);
    compare(root.session.gestureController.openGesture !== "", true);
    compare(area.pressed, true);

    area.visible = false;

    compare(canceledCount, 1);
    compare(root.session.gestureController.openGesture, "");
    compare(objects.rowCount(), countBefore + 1);
    compare(root.session.undoStack.index, 1);
  }

  // A creation gesture that gets a cancel before its release ends with
  // an abort: the new object disappears, the selection is empty, and
  // the history holds no step of the gesture
  function test_cancelledCreationIsReverted(): void {
    const arranger = makeArranger();
    const area = gestureMouseArea(arranger);
    verify(area !== null);
    const objects = root.session.project.tempoObjectManager.tempoObjects;
    const countBefore = objects.rowCount();
    // The Edit tool creates the object on the press, and the release
    // ends the gesture
    root.session.uiState.tool.toolValue = ArrangerTool.Edit;

    mousePress(area, 400, 5, Qt.LeftButton);

    compare(objects.rowCount(), countBefore + 1);
    compare(root.session.gestureController.openGesture !== "", true);
    compare(arranger.arrangerSelectionModel.hasSelection, true);

    area.visible = false;

    compare(root.session.gestureController.openGesture, "");
    compare(objects.rowCount(), countBefore);
    compare(arranger.arrangerSelectionModel.hasSelection, false);
    compare(root.session.undoStack.index, 0);
  }
}
