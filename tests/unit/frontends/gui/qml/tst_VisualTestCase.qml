// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QmlTests

VisualTestCase {
  property bool savedGoldenUpdatesEnabled: false
  property string savedGoldenRoot: ""

  name: "VisualTestCase"

  Component {
    id: windowComponent

    VisualTestWindow {}
  }

  Component {
    id: greenComponent

    Rectangle {
      color: "#00FF00"
      height: 60
      width: 100
    }
  }

  Component {
    id: emptyComponent

    Item {
      height: 60
      width: 100
    }
  }

  function init(): void {
    savedGoldenRoot = TestUtils.goldenRoot;
    savedGoldenUpdatesEnabled = TestUtils.goldenUpdatesEnabled;
    // The tests write golden images into a temporary golden image directory.
    TestUtils.goldenUpdatesEnabled = true;
    TestUtils.goldenRoot = TestUtils.createTemporaryDirectory();
  }

  function cleanup(): void {
    TestUtils.goldenRoot = savedGoldenRoot;
    TestUtils.goldenUpdatesEnabled = savedGoldenUpdatesEnabled;
  }

  function greenRectangle(): Rectangle {
    const window = createTemporaryObject(windowComponent, null);
    return createTemporaryObject(greenComponent, window, { x: 200, y: 150 });
  }

  function test_verify_painted_passes_when_enough_of_the_item_is_painted(): void {
    const rect = greenRectangle();
    verifyPainted(rect, 0.9);
  }

  function test_verify_painted_fails_when_too_little_of_the_item_is_painted(): void {
    const window = createTemporaryObject(windowComponent, null);
    const item = createTemporaryObject(emptyComponent, window);
    expectFail("", "The item paints nothing, which is less than the minimum share");
    verifyPainted(item, 0.5);
  }

  function test_write_golden_passes_while_golden_updates_are_on(): void {
    const rect = greenRectangle();
    writeGolden(rect, "green");
  }

  function test_write_golden_fails_while_golden_updates_are_off(): void {
    TestUtils.goldenUpdatesEnabled = false;
    const rect = greenRectangle();
    expectFail("", "TestUtils.goldenUpdatesEnabled is false");
    writeGolden(rect, "off");
  }

  function test_verify_golden_passes_for_an_unchanged_item(): void {
    const rect = greenRectangle();
    writeGolden(rect, "green");
    verifyGolden(rect, "green");
  }

  function test_verify_golden_fails_for_a_changed_item(): void {
    const rect = greenRectangle();
    writeGolden(rect, "green");
    rect.color = "#FF0000";
    expectFail("", "The color of the item changed after its golden image was written");
    verifyGolden(rect, "green");
  }
}
