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

  color: root.hostColor
  height: 600
  visible: true
  width: 800
}
