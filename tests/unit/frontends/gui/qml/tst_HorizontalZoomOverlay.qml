// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtTest
import Qt.labs.synchronizer
import Zrythm

TestCase {
  id: root

  height: 360
  name: "HorizontalZoomOverlay"
  visible: true
  when: windowShown
  width: 500

  readonly property real maxZoom: 1800
  readonly property real minZoom: 0.04
  readonly property real unitContentWidth: 30000

  EditorSettings {
    id: settings
  }

  // Ruler-like non-interactive Flickable paired with a zoom overlay
  Item {
    id: rulerPane

    anchors.left: parent.left
    anchors.right: parent.right
    anchors.top: parent.top
    height: 40

    Flickable {
      id: rulerFlickable

      anchors.fill: parent
      boundsBehavior: Flickable.StopAtBounds
      clip: true
      contentHeight: rulerFlickable.height
      contentWidth: root.unitContentWidth * settings.horizontalZoomLevel
      interactive: false

      Synchronizer {
        sourceObject: settings
        sourceProperty: "x"
        targetObject: rulerFlickable
        targetProperty: "contentX"
      }

      MouseArea {
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        anchors.fill: parent
        hoverEnabled: true
        preventStealing: true
      }
    }

    HorizontalZoomOverlay {
      id: rulerZoomOverlay

      anchors.fill: rulerFlickable
      editorSettings: settings
      maxZoomLevel: root.maxZoom
      minZoomLevel: root.minZoom
      unitContentWidth: root.unitContentWidth
    }
  }

  // Arranger-like scrollable Flickable sharing EditorSettings with the ruler
  Item {
    id: arrangerPane

    anchors.bottom: parent.bottom
    anchors.left: parent.left
    anchors.right: parent.right
    anchors.top: rulerPane.bottom

    Flickable {
      id: arrangerFlickable

      anchors.fill: parent
      boundsBehavior: Flickable.StopAtBounds
      clip: true
      contentHeight: arrangerContent.height
      contentWidth: arrangerContent.width

      Synchronizer {
        sourceObject: settings
        sourceProperty: "x"
        targetObject: arrangerFlickable
        targetProperty: "contentX"
      }

      Synchronizer {
        sourceObject: settings
        sourceProperty: "y"
        targetObject: arrangerFlickable
        targetProperty: "contentY"
      }

      Item {
        id: arrangerContent

        height: 1200
        width: rulerFlickable.contentWidth

        MouseArea {
          acceptedButtons: Qt.AllButtons
          anchors.fill: parent
          hoverEnabled: true
          preventStealing: true
        }

        Item {
          id: objectOverlay

          height: 80
          width: 120
          x: 400
          y: 80
          z: 10

          MouseArea {
            acceptedButtons: Qt.AllButtons
            anchors.fill: parent
            hoverEnabled: true
            propagateComposedEvents: true
          }
        }
      }
    }

    HorizontalZoomOverlay {
      id: arrangerZoomOverlay

      anchors.fill: arrangerFlickable
      editorSettings: settings
      maxZoomLevel: root.maxZoom
      minZoomLevel: root.minZoom
      unitContentWidth: root.unitContentWidth
    }
  }

  SignalSpy {
    id: arrangerZoomedSpy

    signalName: "zoomed"
    target: arrangerZoomOverlay
  }

  SignalSpy {
    id: rulerZoomedSpy

    signalName: "zoomed"
    target: rulerZoomOverlay
  }

  function init(): void {
    arrangerZoomOverlay.enabled = true;
    rulerZoomOverlay.enabled = true;
    settings.horizontalZoomLevel = 1.0;
    settings.x = 0;
    settings.y = 200;
    arrangerZoomedSpy.clear();
    rulerZoomedSpy.clear();
  }

  function test_repeatedCtrlWheelInArrangerKeepsTickUnderCursorFixed(): void {
    settings.x = 1200;
    const cursorX = 220;
    const anchorBefore = (settings.x + cursorX) / settings.horizontalZoomLevel;

    for (let i = 0; i < 5; ++i) {
      mouseWheel(arrangerPane, cursorX, 100, 0, 120, Qt.NoButton, Qt.ControlModifier);
      const anchorNow = (settings.x + cursorX) / settings.horizontalZoomLevel;
      fuzzyCompare(anchorNow, anchorBefore, 1e-3);
      compare(rulerFlickable.contentX, settings.x);
      compare(arrangerFlickable.contentX, settings.x);
      compare(settings.y, 200);
    }
    fuzzyCompare(settings.horizontalZoomLevel, Math.pow(1.3, 5), 1e-6);

    for (let i = 0; i < 5; ++i) {
      mouseWheel(arrangerPane, cursorX, 100, 0, -120, Qt.NoButton, Qt.ControlModifier);
      const anchorNow = (settings.x + cursorX) / settings.horizontalZoomLevel;
      fuzzyCompare(anchorNow, anchorBefore, 1e-3);
      compare(rulerFlickable.contentX, settings.x);
      compare(arrangerFlickable.contentX, settings.x);
      compare(settings.y, 200);
    }
    fuzzyCompare(settings.horizontalZoomLevel, 1.0, 1e-6);
    fuzzyCompare(settings.x, 1200, 1e-3);
    compare(arrangerZoomedSpy.count, 10);
    fuzzyCompare(arrangerZoomedSpy.signalArguments[0][0], cursorX, 1e-3);
  }

  function test_repeatedCtrlWheelInRulerKeepsTickUnderCursorFixed(): void {
    settings.x = 900;
    const cursorX = 310;
    const anchorBefore = (settings.x + cursorX) / settings.horizontalZoomLevel;

    for (let i = 0; i < 4; ++i) {
      mouseWheel(rulerPane, cursorX, 20, 0, 120, Qt.NoButton, Qt.ControlModifier);
      const anchorNow = (settings.x + cursorX) / settings.horizontalZoomLevel;
      fuzzyCompare(anchorNow, anchorBefore, 1e-3);
      compare(arrangerFlickable.contentX, settings.x);
    }

    for (let i = 0; i < 4; ++i) {
      mouseWheel(rulerPane, cursorX, 20, 0, -120, Qt.NoButton, Qt.ControlModifier);
      const anchorNow = (settings.x + cursorX) / settings.horizontalZoomLevel;
      fuzzyCompare(anchorNow, anchorBefore, 1e-3);
    }
    fuzzyCompare(settings.horizontalZoomLevel, 1.0, 1e-6);
    fuzzyCompare(settings.x, 900, 1e-3);
    compare(rulerZoomedSpy.count, 8);
  }

  function test_ctrlWheelOverChildObjectMouseAreaZoomsWithoutScrollingY(): void {
    settings.x = 300;
    settings.y = 50;
    const cursorX = objectOverlay.x - settings.x + objectOverlay.width / 2;
    const cursorY = objectOverlay.y - settings.y + objectOverlay.height / 2;
    const anchorBefore = (settings.x + cursorX) / settings.horizontalZoomLevel;

    mouseWheel(arrangerPane, cursorX, cursorY, 0, 120, Qt.NoButton, Qt.ControlModifier);

    fuzzyCompare(settings.horizontalZoomLevel, 1.3, 1e-6);
    const anchorAfter = (settings.x + cursorX) / settings.horizontalZoomLevel;
    fuzzyCompare(anchorAfter, anchorBefore, 1e-3);
    compare(settings.y, 50);
    compare(arrangerFlickable.contentY, 50);
  }

  function test_plainWheelScrollsVerticallyWithoutZooming(): void {
    mouseWheel(arrangerPane, 200, 150, 0, -120, Qt.NoButton, Qt.NoModifier);

    compare(settings.horizontalZoomLevel, 1.0);
    tryVerify(() => arrangerFlickable.contentY > 200, 1000, "plain wheel scrolled vertically: " + arrangerFlickable.contentY);
    compare(arrangerZoomedSpy.count, 0);
  }

  function test_ctrlShiftWheelDoesNotHorizontalZoom(): void {
    mouseWheel(arrangerPane, 200, 150, 0, 120, Qt.NoButton, Qt.ControlModifier | Qt.ShiftModifier);

    compare(settings.horizontalZoomLevel, 1.0);
    compare(arrangerZoomedSpy.count, 0);
  }

  function test_horizontalWheelWithCtrlDoesNotZoom(): void {
    mouseWheel(arrangerPane, 200, 150, 120, 0, Qt.NoButton, Qt.ControlModifier);

    compare(settings.horizontalZoomLevel, 1.0);
    compare(arrangerZoomedSpy.count, 0);
  }

  function test_highResolutionWheelDeltasAccumulateToOneStep(): void {
    settings.x = 500;
    const cursorX = 200;
    const anchorBefore = (settings.x + cursorX) / settings.horizontalZoomLevel;

    for (let i = 0; i < 8; ++i)
      mouseWheel(arrangerPane, cursorX, 150, 0, 15, Qt.NoButton, Qt.ControlModifier);

    fuzzyCompare(settings.horizontalZoomLevel, 1.3, 1e-6);
    const anchorAfter = (settings.x + cursorX) / settings.horizontalZoomLevel;
    fuzzyCompare(anchorAfter, anchorBefore, 1e-3);
    compare(settings.y, 200);
  }

  function test_clampsZoomBoundsWithoutDriftingScrollOrScrollingY(): void {
    settings.horizontalZoomLevel = root.maxZoom;
    settings.x = 500;
    mouseWheel(arrangerPane, 200, 150, 0, 120, Qt.NoButton, Qt.ControlModifier);

    compare(settings.horizontalZoomLevel, root.maxZoom);
    compare(settings.x, 500);
    compare(settings.y, 200);
    compare(arrangerZoomedSpy.count, 0);

    settings.horizontalZoomLevel = root.minZoom;
    settings.x = 100;
    mouseWheel(arrangerPane, 200, 150, 0, -120, Qt.NoButton, Qt.ControlModifier);

    compare(settings.horizontalZoomLevel, root.minZoom);
    compare(settings.x, 100);
    compare(settings.y, 200);
    compare(arrangerZoomedSpy.count, 0);
  }

  function test_zoomOutClampsScrollXToScrollableRange(): void {
    // At minZoom (0.04), contentWidth is 30000 * 0.04 = 1200, viewport width is 500 -> maxScrollX = 700.
    settings.horizontalZoomLevel = 0.06;
    settings.x = 1200;
    mouseWheel(arrangerPane, 50, 150, 0, -240, Qt.NoButton, Qt.ControlModifier);

    compare(settings.horizontalZoomLevel, root.minZoom);
    fuzzyCompare(settings.x, root.unitContentWidth * root.minZoom - arrangerFlickable.width, 1e-3);
  }

  function test_disabledOverlayDoesNotZoom(): void {
    arrangerZoomOverlay.enabled = false;
    mouseWheel(arrangerPane, 200, 150, 0, 120, Qt.NoButton, Qt.ControlModifier);

    compare(settings.horizontalZoomLevel, 1.0);
    compare(arrangerZoomedSpy.count, 0);
  }
}
