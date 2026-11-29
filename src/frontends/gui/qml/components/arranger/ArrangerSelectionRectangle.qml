// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import ZrythmStyle

// Rubber band of an arranger drag, drawn from the press point to the
// pointer. It sits below the arranger objects.
Rectangle {
  id: root

  // Dragged rectangle, in the coordinates of the parent item.
  required property rect dragRect

  // True while the drag marks the enclosed objects for deletion.
  required property bool deleting

  readonly property color baseColor: root.deleting ? ZrythmTheme.errorColor : ZrythmTheme.backgroundAppendColor

  border.color: root.baseColor
  border.width: 2
  color: Qt.alpha(root.baseColor, 0.1)
  height: root.dragRect.height
  opacity: 0.5
  width: root.dragRect.width
  x: root.dragRect.x
  y: root.dragRect.y
  z: 1
}
