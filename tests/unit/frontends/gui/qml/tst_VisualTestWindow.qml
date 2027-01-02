// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtTest
import QmlTests

TestCase {
  id: root

  readonly property color green: "#00FF00"
  property bool savedGoldenUpdatesEnabled: false
  property string savedGoldenRoot: ""

  name: "VisualTestWindow"

  Component {
    id: windowComponent

    VisualTestWindow {}
  }

  Component {
    id: emptyComponent

    Item {
      height: 60
      width: 100
    }
  }

  Component {
    id: hiddenWindowComponent

    VisualTestWindow {
      visible: false
    }
  }

  Component {
    id: opaqueWindowComponent

    VisualTestWindow {
      color: "white"
    }
  }

  Component {
    id: greenComponent

    Rectangle {
      color: root.green
      height: 60
      width: 100
    }
  }

  Component {
    id: nestedComponent

    VisualTestWindow {
      property alias inner: inner

      Item {
        height: 200
        width: 200
        x: 300
        y: 200

        Rectangle {
          id: inner

          color: root.green
          height: 80
          width: 100
          x: 50
          y: 60
        }
      }
    }
  }

  Component {
    id: halfFilledComponent

    VisualTestWindow {
      property alias half: half

      Item {
        id: half

        height: 100
        width: 100

        Rectangle {
          color: root.green
          height: 100
          width: 50
        }
      }
    }
  }

  Component {
    id: rowsComponent

    VisualTestWindow {
      property alias oneRow: oneRow
      property alias rows: rows

      Rectangle {
        id: rows

        color: root.green
        height: 100
        width: 40

        Rectangle {
          id: oneRow

          color: root.green
          height: 1
          width: rows.width
          y: 50
        }
      }
    }
  }

  Component {
    id: largeWindowComponent

    VisualTestWindow {
      property alias content: content

      width: 900

      Rectangle {
        id: content

        anchors.fill: parent
        color: root.green
      }
    }
  }

  Component {
    id: textInputComponent

    VisualTestWindow {
      property alias input: input

      TextInput {
        id: input

        height: 25
        text: "Text"
        width: 160
      }
    }
  }

  function init(): void {
    savedGoldenRoot = TestUtils.goldenRoot;
    savedGoldenUpdatesEnabled = TestUtils.goldenUpdatesEnabled;
    // The tests of the golden image helpers write into the temporary golden
    // image directory.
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

  // With the offscreen platform plugin, a shown window that is not a
  // tooltip becomes the active window through an event that the event loop
  // processes.
  function test_window_becomes_active(): void {
    const window = createTemporaryObject(windowComponent, null);
    tryCompare(window, "active", true);
  }

  function test_capture_waits_for_the_active_window(): void {
    const window = createTemporaryObject(windowComponent, null);
    const rect = createTemporaryObject(greenComponent, window);
    const result = TestUtils.paintedShare(rect);
    verify(result.ok, result.message);
    verify(window.active, "The window is not active after the capture");
  }

  function test_capture_fails_for_an_item_in_a_window_that_is_not_shown(): void {
    const window = createTemporaryObject(hiddenWindowComponent, null);
    const rect = createTemporaryObject(greenComponent, window);
    const result = TestUtils.paintedShare(rect);
    verify(!result.ok);
    verify(result.message.includes("not shown"), result.message);
  }

  // A capture tells the pixels that no item paints by their alpha channel.
  // The window must have a transparent color for that.
  function test_capture_fails_for_an_item_in_a_window_that_is_not_transparent(): void {
    const window = createTemporaryObject(opaqueWindowComponent, null);
    const rect = createTemporaryObject(greenComponent, window);
    const result = TestUtils.paintedShare(rect);
    verify(!result.ok);
    verify(result.message.includes("transparent"), result.message);
  }

  function test_painted_share_is_zero_for_an_item_that_paints_nothing(): void {
    const window = createTemporaryObject(windowComponent, null);
    const item = createTemporaryObject(emptyComponent, window);
    const result = TestUtils.paintedShare(item);
    verify(result.ok, result.message);
    compare(result.share, 0);
  }

  function test_painted_share_is_one_for_an_item_that_fills_its_rectangle(): void {
    const rect = greenRectangle();
    const result = TestUtils.paintedShare(rect);
    verify(result.ok, result.message);
    compare(result.share, 1);
    compare(result.width, 100);
    compare(result.height, 60);
  }

  function test_painted_share_reads_a_nested_item_at_its_place_in_the_window(): void {
    const window = createTemporaryObject(nestedComponent, null);
    const result = TestUtils.paintedShare(window.inner);
    verify(result.ok, result.message);
    compare(result.share, 1);
    compare(result.width, 100);
    compare(result.height, 80);
  }

  function test_painted_share_is_the_covered_part_of_the_item(): void {
    const window = createTemporaryObject(halfFilledComponent, null);
    const result = TestUtils.paintedShare(window.half);
    verify(result.ok, result.message);
    compare(result.share, 0.5);
  }

  // A TextInput reports the rectangle of its text as its bounding
  // rectangle. The capture covers the whole item.
  function test_painted_share_covers_a_text_input_whose_text_is_narrower(): void {
    const window = createTemporaryObject(textInputComponent, null);
    const result = TestUtils.paintedShare(window.input);
    verify(result.ok, result.message);
    compare(result.width, 160);
    compare(result.height, 25);
  }

  function test_painted_share_fails_for_an_item_outside_its_window(): void {
    const window = createTemporaryObject(windowComponent, null);
    const rect = createTemporaryObject(greenComponent, window, {
      "x": window.width + 10,
      "y": 0
    });
    const result = TestUtils.paintedShare(rect);
    verify(!result.ok);
    verify(result.message !== "");
  }

  function test_painted_share_fails_for_a_missing_item(): void {
    const result = TestUtils.paintedShare(null);
    verify(!result.ok);
    verify(result.message !== "");
  }

  function test_written_golden_matches_the_item_it_was_written_from(): void {
    const rect = greenRectangle();
    // A color whose red, green and blue differ, so that a swap of two
    // channels in the file changes the pixels.
    rect.color = "#123456";
    const written = TestUtils.writeGolden(rect, "unequal-channels");
    verify(written.ok, written.message);
    compare(written.width, 100);
    compare(written.height, 60);
    verify(written.bytes > 0);
    const result = TestUtils.compareWithGolden(rect, "unequal-channels");
    verify(result.ok, result.message);
    verify(result.matches, result.message);
    compare(result.maxChannelDifference, 0);
    compare(result.differingShare, 0);
  }

  function test_golden_keeps_most_of_its_bytes_when_one_row_changes(): void {
    const window = createTemporaryObject(rowsComponent, null);
    const before = TestUtils.writeGolden(window.rows, "before");
    verify(before.ok, before.message);
    window.oneRow.color = "#FF0000";
    const after = TestUtils.writeGolden(window.rows, "after");
    verify(after.ok, after.message);
    compare(after.width, 40);
    compare(after.height, 100);
    const shared = TestUtils.sharedCompressedByteCount(before.path, after.path);
    verify(shared.ok, shared.message);
    verify(
      shared.shared >= 0.8 * shared.total,
      `${shared.shared} of ${shared.total} compressed bytes are shared, and at least 80 percent must be shared`);
  }

  function test_golden_fails_when_the_item_has_too_many_pixels(): void {
    const window = createTemporaryObject(largeWindowComponent, null);
    const written = TestUtils.writeGolden(window.content, "large");
    verify(!written.ok);
    verify(written.message.includes("pixels"), written.message);
    const compared = TestUtils.compareWithGolden(window.content, "large");
    verify(!compared.ok);
    verify(
      compared.message.includes("There is no golden image"),
      `The golden image was written although its item has too many pixels: ${compared.message}`);
  }

  function test_golden_fails_when_the_color_of_the_item_changed(): void {
    const rect = greenRectangle();
    const written = TestUtils.writeGolden(rect, "green");
    verify(written.ok, written.message);
    rect.color = "#FF0000";
    const result = TestUtils.compareWithGolden(rect, "green");
    verify(result.ok, result.message);
    verify(!result.matches, result.message);
    compare(result.maxChannelDifference, 255);
    compare(result.differingShare, 1);
  }

  // A pixel with the same red, green and blue but another alpha differs.
  function test_golden_fails_when_the_alpha_of_a_pixel_changed(): void {
    const rect = greenRectangle();
    rect.color = "#FF00FF00";
    const written = TestUtils.writeGolden(rect, "alpha");
    verify(written.ok, written.message);
    rect.color = "#8000FF00";
    const result = TestUtils.compareWithGolden(rect, "alpha");
    verify(result.ok, result.message);
    verify(!result.matches, result.message);
    compare(result.maxChannelDifference, 127);
    compare(result.differingShare, 1);
  }

  // The item paints an opaque left half and a transparent right half.
  function test_golden_preserves_transparent_pixels(): void {
    const window = createTemporaryObject(halfFilledComponent, null);
    const written = TestUtils.writeGolden(window.half, "half");
    verify(written.ok, written.message);
    const result = TestUtils.compareWithGolden(window.half, "half");
    verify(result.ok, result.message);
    verify(result.matches, result.message);
  }

  function test_painted_share_counts_a_translucent_rectangle(): void {
    const window = createTemporaryObject(windowComponent, null);
    const rect = createTemporaryObject(greenComponent, window);
    rect.color = "#8000FF00";
    const result = TestUtils.paintedShare(rect);
    verify(result.ok, result.message);
    compare(result.share, 1);
  }

  function test_golden_fails_when_the_size_of_the_item_changed(): void {
    const rect = greenRectangle();
    const written = TestUtils.writeGolden(rect, "green");
    verify(written.ok, written.message);
    rect.width = 120;
    const result = TestUtils.compareWithGolden(rect, "green");
    verify(result.ok, result.message);
    verify(!result.matches, result.message);
    compare(result.differingShare, 1);
  }

  function test_golden_fails_when_the_golden_image_is_missing(): void {
    const rect = greenRectangle();
    const result = TestUtils.compareWithGolden(rect, "missing");
    verify(!result.ok);
    verify(result.message !== "");
  }

  function test_write_golden_writes_nothing_when_golden_updates_are_off(): void {
    const rect = greenRectangle();
    TestUtils.goldenUpdatesEnabled = false;
    const written = TestUtils.writeGolden(rect, "off");
    verify(!written.ok);
    verify(
      written.message.includes("goldenUpdatesEnabled"),
      written.message);
    const compared = TestUtils.compareWithGolden(rect, "off");
    verify(!compared.ok);
    verify(
      compared.message.includes("There is no golden image"),
      `The golden image was written although golden updates are off: ${compared.message}`);
  }

  function test_golden_name_stays_inside_the_golden_directory(): void {
    const rect = greenRectangle();
    const written = TestUtils.writeGolden(rect, "../green");
    verify(!written.ok);
    verify(written.message !== "");
    const compared = TestUtils.compareWithGolden(rect, "/green");
    verify(!compared.ok);
  }

  function test_golden_updates_switch_turns_on_and_off(): void {
    TestUtils.goldenUpdatesEnabled = true;
    verify(TestUtils.goldenUpdatesEnabled);
    TestUtils.goldenUpdatesEnabled = false;
    verify(!TestUtils.goldenUpdatesEnabled);
  }
}
