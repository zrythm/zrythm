// SPDX-FileCopyrightText: © 2024 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

import QtQuick
import ZrythmStyle

Rectangle {
  id: root

  color: ZrythmTheme.colorPalette.button
  implicitHeight: ZrythmTheme.buttonHeight
  implicitWidth: ZrythmTheme.buttonHeight // 200
  // Off until the graphics API is known, and off on the software renderer,
  // which cannot draw layer effects.
  layer.enabled: root.GraphicsInfo.api !== GraphicsInfo.Unknown
    && root.GraphicsInfo.api !== GraphicsInfo.Software
  radius: ZrythmTheme.textFieldRadius

  layer.effect: DropShadowEffect {
  }

  border {
    color: ZrythmTheme.backgroundAppendColor
    width: 1
  }
}
