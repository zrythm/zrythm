// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtTest
import Zrythm
import ZrythmStyle

TestCase {
  id: test

  name: "ArrangerCutLine"
  height: 300
  visible: true
  when: windowShown
  width: 400

  ArrangerCutLine {
    id: cutLine

    cutTicks: 50
    height: 250
    hoveredObject: null
    pxPerTick: 10
  }

  // The component holds one line
  readonly property Rectangle line: cutLine.children[0] as Rectangle

  // Stands in for the object under the pointer. Its model properties are
  // null: the bindings of the view that read them log type errors and
  // keep their defaults, which this test does not use.
  Component {
    id: hoveredObjectComponent

    ArrangerObjectBaseView {
      arrangerObject: null
      height: 80
      isSelected: false
      track: null
      undoStack: null
      width: 120
      x: 300
      y: 60
    }
  }

  function init(): void {
    cutLine.cutTicks = 50;
    cutLine.height = 250;
    cutLine.hoveredObject = null;
    cutLine.pxPerTick = 10;
  }

  function test_isCenteredOnTheCutPosition(): void {
    compare(test.line.width, 2);
    compare(test.line.x, 499);
    cutLine.cutTicks = 0;
    compare(test.line.x, -1);
    cutLine.pxPerTick = 20;
    cutLine.cutTicks = 10;
    compare(test.line.x, 199);
  }

  function test_spansTheParentHeightOverEmptySpace(): void {
    compare(test.line.y, 0);
    compare(test.line.height, 250);
    cutLine.height = 300;
    compare(test.line.height, 300);
  }

  function test_spansTheHoveredObject(): void {
    const hovered = createTemporaryObject(hoveredObjectComponent, test, {});
    verify(hovered !== null, "hovered object instantiated");
    cutLine.hoveredObject = hovered;
    compare(cutLine.hoveredObjectPos.x, 300);
    compare(test.line.y, 60);
    compare(test.line.height, 80);
    // The height is a property read, so the line follows its changes
    hovered.height = 120;
    compare(test.line.height, 120);
    cutLine.hoveredObject = null;
    compare(test.line.y, 0);
    compare(test.line.height, 250);
  }

  function test_sitsAboveTheArrangerObjects(): void {
    compare(cutLine.z, 100);
    verify(Qt.colorEqual(test.line.color, ZrythmTheme.errorColor), "color: " + test.line.color);
  }
}
