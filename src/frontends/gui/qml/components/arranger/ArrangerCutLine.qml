// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import Zrythm
import ZrythmStyle

// Line of the Cut tool at the cut position. It spans the hovered object,
// or the full height of the parent item over empty space, and it sits
// above the arranger objects. The parent item sets the height.
Item {
  id: root

  // Object under the pointer, or null over empty space.
  required property ArrangerObjectBaseView hoveredObject

  // Position of the cut, in ticks.
  required property real cutTicks

  // Pixels per tick of the arranger.
  required property real pxPerTick

  // Top-left corner of the hovered object in the coordinates of this
  // item.
  readonly property point hoveredObjectPos: root.hoveredObject ? root.hoveredObject.mapToItem(root, 0, 0) : Qt.point(0, 0)

  z: 100

  Rectangle {
    color: ZrythmTheme.errorColor
    height: root.hoveredObject ? root.hoveredObject.height : root.height
    width: 2
    x: root.cutTicks * root.pxPerTick - width / 2
    y: root.hoveredObjectPos.y
  }
}
