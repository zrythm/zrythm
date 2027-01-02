// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

import QtQuick
import QtQuick.Controls

// Hosts one control under the fixed conditions of a visual test.
ApplicationWindow {
  id: root

  // Item without a visual. A test moves it to the rectangle that it
  // measures, in window coordinates.
  property alias probe: probe

  // The capture takes the frame of the window. A transparent color gives
  // the window an alpha channel, so the pixels that no item paints stay
  // transparent in a capture.
  color: "transparent"
  height: 600
  visible: true
  width: 800

  Item {
    id: probe
  }
}
