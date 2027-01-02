// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

import QtQuick
import QtTest
import QmlTests

// Base of a visual test: a TestCase with assertions on pixels.
// Each helper makes one verification, so that expectFail() applies to the
// helper as a whole.
TestCase {
  /**
   * Skips the test function on a system on which golden images are not
   * compared. The pixels of text come from the font engine of the system,
   * and a golden image holds the pixels of one font engine.
   */
  function skipWithoutGoldenImages(): void {
    if (Qt.platform.os !== "linux")
      skip("Golden images are compared on GNU/Linux only");
  }

  /**
   * Fails unless at least minShare of the pixels of the item are painted,
   * that is, have an alpha channel above 0.
   */
  function verifyPainted(item: Item, minShare: real): void {
    const result = TestUtils.paintedShare(item);
    const paintedEnough = result.ok && result.share >= minShare;
    const message = result.ok
      ? `${result.share.toFixed(3)} of the pixels of the item are painted, and at least ${minShare} must be painted`
      : result.message;
    verify(paintedEnough, message);
  }

  /**
   * Fails unless the pixels of the item are within the tolerance of the golden
   * image with the given name. Skips the test function on a system on which
   * golden images are not compared.
   */
  function verifyGolden(item: Item, name: string): void {
    skipWithoutGoldenImages();
    const result = TestUtils.compareWithGolden(item, name);
    verify(result.ok && result.matches, result.message);
  }

  /**
   * Writes the pixels of the item as the golden image with the given name.
   * Skips the test function on a system on which golden images are not
   * compared. Fails while TestUtils.goldenUpdatesEnabled is false, so a
   * test function that writes golden images skips while the property is
   * false.
   */
  function writeGolden(item: Item, name: string): void {
    skipWithoutGoldenImages();
    const result = TestUtils.writeGolden(item, name);
    verify(result.ok, result.message);
  }
}
