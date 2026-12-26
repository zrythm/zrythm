// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

import QtQuick
import Qt.labs.StyleKit
import QtQuick.Templates as T
import ZrythmStyle 1.0

T.ApplicationWindow {
  id: window

  color: palette.window
  palette: ZrythmTheme.colorPalette

  // StyleKit.style is global to the process. Every window assigns the same
  // style instance, so the style is in place whichever window opens first.
  StyleKit.style: ZrythmStyleKitSpike
}
