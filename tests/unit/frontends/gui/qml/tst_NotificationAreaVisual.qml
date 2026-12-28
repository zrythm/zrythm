// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QmlTests
import Zrythm
import ZrythmGui

// Paint contracts of the toast of NotificationArea.
VisualTestCase {
  name: "NotificationAreaVisual"

  Component {
    id: areaComponent

    VisualTestWindow {
      property alias area: area
      property alias center: center

      NotificationCenter {
        id: center
      }

      NotificationArea {
        id: area

        // The toast stays until the test ends.
        infoDurationMs: 0
        notificationCenter: center
      }
    }
  }

  // Fails unless the toast paints most of the area that it fills. The
  // enter animation of the toast moves it in from 8 px above, so the probe
  // leaves out the bottom 8 px of the area and lies under the toast at
  // every moment of the animation.
  function test_toast_paints(): void {
    const window = createTemporaryObject(areaComponent, null);
    verify(window !== null);
    window.center.postInfo("Saved", "The project is saved.");
    tryCompare(window.area, "visibleCount", 1);
    verify(waitForPolish(window));
    window.probe.x = window.area.x;
    window.probe.y = window.area.y;
    window.probe.height = window.area.height - 8;
    window.probe.width = window.area.width;
    // The enter animation starts with an opacity of 0.
    tryVerify(
      () => TestUtils.paintedShare(window.probe).share >= 0.5,
      5000,
      "The toast does not paint most of the area that it fills");
    verifyPainted(window.probe, 0.5);
  }
}
