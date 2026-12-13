// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import Zrythm

// Viewport overlay that handles Ctrl+scroll horizontal zooming for a timeline
// or editor backed by EditorSettings, keeping the tick under the cursor fixed
// on screen. Place as a sibling above the ScrollView or Flickable with
// anchors.fill so wheel coordinates stay in viewport space and Ctrl+scroll is
// intercepted before Flickable scrolls.
Item {
  id: root

  required property EditorSettings editorSettings
  required property real maxZoomLevel
  required property real minZoomLevel
  // Width of the full content at horizontalZoomLevel === 1.0, used to clamp
  // scroll X to the scrollable range. Zero disables upper-bound clamping.
  property real unitContentWidth: 0
  readonly property real zoomStepMultiplier: 1.3

  signal zoomed(real viewportX, real viewportY)

  function zoomAtViewportX(angleDeltaY: real, viewportX: real): bool {
    if (angleDeltaY === 0 || root.editorSettings === null)
      return false;

    const currentZoom = root.editorSettings.horizontalZoomLevel;
    if (currentZoom <= 0)
      return false;

    const multiplier = Math.pow(root.zoomStepMultiplier, angleDeltaY / 120.0);
    const newZoom = Math.min(Math.max(currentZoom * multiplier, root.minZoomLevel), root.maxZoomLevel);
    if (newZoom === currentZoom)
      return false;

    let newScrollX = (root.editorSettings.x + viewportX) * (newZoom / currentZoom) - viewportX;

    if (root.unitContentWidth > 0 && root.width > 0) {
      const maxScrollX = Math.max(0, root.unitContentWidth * newZoom - root.width);
      newScrollX = Math.min(newScrollX, maxScrollX);
    }

    root.editorSettings.horizontalZoomLevel = newZoom;
    root.editorSettings.x = Math.max(0, newScrollX);
    return true;
  }

  WheelHandler {
    id: wheelHandler

    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    acceptedModifiers: Qt.ControlModifier
    enabled: root.enabled
    target: null

    onWheel: event => {
      const pos = wheelHandler.point.position;
      if (root.zoomAtViewportX(event.angleDelta.y, pos.x))
        root.zoomed(pos.x, pos.y);
    }
  }
}
