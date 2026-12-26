// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

import QtQuick
import Qt.labs.StyleKit as StyleKit
import ZrythmStyle

StyleKit.Button {
  id: control

  hoverEnabled: true
  opacity: ZrythmTheme.getOpacity(control.enabled, control.Window.active)

  readonly property real iconSize: Math.max(control.height - control.topPadding - control.bottomPadding, textMetrics.height)

  // StyleKit's Button does not forward its highlighted state
  StyleKit.StyleVariation.variations: control.highlighted ? ["emphasizedButton"] : []

  // StyleKit fixes the icon size at 24 px; the icon follows the control
  icon.height: control.iconSize
  icon.width: control.iconSize

  TextMetrics {
    id: textMetrics

    font: control.font
    text: "Test"
  }
}
