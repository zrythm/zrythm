// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

import QtQuick
import QtQuick.Templates as T
import ZrythmStyle

Rectangle {
  readonly property color baseColor: button.highlighted ? button.palette.dark : button.palette.button
  readonly property color colorAdjustedForChecked: button.checked ? button.palette.accent : baseColor
  readonly property color colorAdjustedForHoverOrFocusOrDown: ZrythmTheme.adjustColorForHoverOrVisualFocusOrDown(colorAdjustedForChecked, button.hovered, button.visualFocus, button.down)
  required property T.Button button
  readonly property real styleHeight: ZrythmTheme.buttonHeight

  border.color: button.palette.highlight
  border.width: button.visualFocus || button.down ? 2 : 0
  color: colorAdjustedForHoverOrFocusOrDown
  implicitHeight: styleHeight
  implicitWidth: styleHeight
  radius: ZrythmTheme.buttonRadius
  visible: !button.flat || button.hovered || button.down || button.checked || button.highlighted

  Behavior on border.width {
    animation: ZrythmTheme.propertyAnimation
  }
  Behavior on color {
    animation: ZrythmTheme.propertyAnimation
  }
}
