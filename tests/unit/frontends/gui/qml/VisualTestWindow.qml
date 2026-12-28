// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

import QtQuick
import QtQuick.Controls

// Hosts one control under the fixed conditions of a visual test.
ApplicationWindow {
  id: root

  // Color of the window background. No color of the themes equals it, so a
  // pixel with this color was not painted by the control.
  readonly property color hostColor: "#FF00FF"
  // Item without a visual. A test moves it to the rectangle that it
  // measures, in window coordinates.
  property alias probe: probe

  Item {
    id: probe
  }

  color: root.hostColor
  height: 600
  visible: true
  width: 800
}
