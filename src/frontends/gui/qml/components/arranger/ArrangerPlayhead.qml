// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import ZrythmStyle

// Playhead of an arranger: a vertical line centered on the playhead
// position, over the full height, with a glow on both sides. It sits
// above the arranger objects. The parent item sets the height.
Item {
  id: root

  // Playhead position, in ticks.
  required property real ticks

  // Pixels per tick of the arranger.
  required property real pxPerTick

  // True while the transport records. The line takes the record color
  // then and the accent color otherwise.
  required property bool recordingActive

  readonly property color lineColor: root.recordingActive ? ZrythmTheme.recordColor : root.palette.accent

  x: root.ticks * root.pxPerTick - line.width / 2
  z: 1000

  Rectangle {
    id: line

    color: root.lineColor
    height: root.height
    width: 2
  }

  // Glow hugging the line: 6 px falloff per side, peaking at 0.2 alpha
  // next to the line
  Rectangle {
    gradient: Gradient {
      orientation: Gradient.Horizontal

      GradientStop {
        color: Qt.alpha(root.lineColor, 0)
        position: 0
      }
      GradientStop {
        color: Qt.alpha(root.lineColor, 0.2)
        position: 0.5
      }
      GradientStop {
        color: Qt.alpha(root.lineColor, 0)
        position: 1
      }
    }
    height: line.height
    width: line.width + 12
    x: -6
    z: line.z - 1
  }
}
