// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtTest
import Zrythm
import ZrythmStyle

TestCase {
  id: test

  name: "ArrangerSelectionRectangle"
  height: 300
  visible: true
  when: windowShown
  width: 400

  ArrangerSelectionRectangle {
    id: band

    deleting: false
    dragRect: Qt.rect(10, 20, 300, 40)
  }

  function init(): void {
    band.deleting = false;
    band.dragRect = Qt.rect(10, 20, 300, 40);
  }

  function test_followsTheDraggedRectangle(): void {
    compare(band.x, 10);
    compare(band.y, 20);
    compare(band.width, 300);
    compare(band.height, 40);
    band.dragRect = Qt.rect(50, 5, 10, 15);
    compare(band.x, 50);
    compare(band.y, 5);
    compare(band.width, 10);
    compare(band.height, 15);
  }

  function test_sitsBelowTheArrangerObjects(): void {
    compare(band.z, 1);
  }

  function test_usesTheSelectColor(): void {
    verify(Qt.colorEqual(band.baseColor, ZrythmTheme.backgroundAppendColor), "base color: " + band.baseColor);
    verify(Qt.colorEqual(band.border.color, ZrythmTheme.backgroundAppendColor), "border color: " + band.border.color);
    verify(Math.abs(band.color.a - 0.1) < 0.01, "fill alpha: " + band.color.a);
    compare(band.border.width, 2);
    compare(band.opacity, 0.5);
  }

  function test_usesTheErrorColorWhileDeleting(): void {
    band.deleting = true;
    verify(Qt.colorEqual(band.baseColor, ZrythmTheme.errorColor), "base color: " + band.baseColor);
    verify(Qt.colorEqual(band.border.color, ZrythmTheme.errorColor), "border color: " + band.border.color);
    band.deleting = false;
    verify(Qt.colorEqual(band.baseColor, ZrythmTheme.backgroundAppendColor), "base color after deleting: " + band.baseColor);
  }
}
