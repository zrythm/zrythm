// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QmlTests
import ZrythmStyle

// Paint contracts of the style templates. Each control paints its own
// visual in a VisualTestWindow, on the software renderer.
VisualTestCase {
  name: "StyleTemplatesVisual"

  Component {
    id: buttonComponent

    VisualTestWindow {
      property alias control: control

      Button {
        id: control

        anchors.centerIn: parent
        text: "Button"
      }
    }
  }

  Component {
    id: toolButtonComponent

    VisualTestWindow {
      property alias control: control

      ToolButton {
        id: control

        anchors.centerIn: parent
        text: "Tool"
      }
    }
  }

  Component {
    id: roundButtonComponent

    VisualTestWindow {
      property alias control: control

      RoundButton {
        id: control

        anchors.centerIn: parent
        text: "R"
      }
    }
  }

  Component {
    id: tabButtonComponent

    VisualTestWindow {
      property alias control: control

      TabBar {
        id: tabBar

        anchors.centerIn: parent

        TabButton {
          id: control

          text: "Tab"
        }
      }
    }
  }

  Component {
    id: checkBoxComponent

    VisualTestWindow {
      property alias control: control

      CheckBox {
        id: control

        anchors.centerIn: parent
        text: "CheckBox"
      }
    }
  }

  Component {
    id: comboBoxComponent

    VisualTestWindow {
      property alias control: control

      ComboBox {
        id: control

        anchors.centerIn: parent
        model: [ "One", "Two" ]
        width: 120
      }
    }
  }

  Component {
    id: sliderComponent

    VisualTestWindow {
      property alias control: control

      Slider {
        id: control

        anchors.centerIn: parent
        value: 0.4
        width: 200
      }
    }
  }

  Component {
    id: textFieldComponent

    VisualTestWindow {
      property alias control: control

      TextField {
        id: control

        anchors.centerIn: parent
        text: "Text"
        width: 160
      }
    }
  }

  Component {
    id: progressBarComponent

    VisualTestWindow {
      property alias control: control

      ProgressBar {
        id: control

        anchors.centerIn: parent
        value: 0.5
        width: 200
      }
    }
  }

  Component {
    id: labelComponent

    VisualTestWindow {
      property alias control: control

      Label {
        id: control

        anchors.centerIn: parent
        text: "Label"
      }
    }
  }

  Component {
    id: toolSeparatorComponent

    VisualTestWindow {
      property alias control: control

      ToolSeparator {
        id: control

        anchors.centerIn: parent
        height: 24
        orientation: Qt.Vertical
      }
    }
  }

  Component {
    id: paneComponent

    VisualTestWindow {
      property alias control: control

      Pane {
        id: control

        anchors.centerIn: parent
        height: 100
        width: 200
      }
    }
  }

  Component {
    id: itemDelegateComponent

    VisualTestWindow {
      property alias control: control

      ItemDelegate {
        id: control

        anchors.centerIn: parent
        text: "Item"
        width: 200
      }
    }
  }

  Component {
    id: popupComponent

    VisualTestWindow {
      property alias popup: popup

      Popup {
        id: popup

        height: 64
        x: 300
        width: 104
        y: 250

        Item {
          height: 40
          width: 80
        }
      }
    }
  }

  Component {
    id: menuComponent

    VisualTestWindow {
      property alias menu: menu

      Menu {
        id: menu

        x: 300
        y: 250

        MenuItem {
          text: "Item"
        }
      }
    }
  }

  Component {
    id: toolTipComponent

    VisualTestWindow {
      property alias button: button
      property alias toolTip: toolTip

      Button {
        id: button

        anchors.centerIn: parent
        text: "Button"

        ToolTip {
          id: toolTip

          text: "Tooltip"
          visible: true
        }
      }
    }
  }

  // The minimum shares are about half of the measured share of each control,
  // so that the glyphs of another font engine do not fail a row.
  function test_paints_data() {
    return [
      { "tag": "Button", "component": buttonComponent, "minShare": 0.5 },
      { "tag": "ToolButton", "component": toolButtonComponent, "minShare": 0.08 },
      { "tag": "RoundButton", "component": roundButtonComponent, "minShare": 0.4 },
      { "tag": "TabButton", "component": tabButtonComponent, "minShare": 0.5 },
      { "tag": "CheckBox", "component": checkBoxComponent, "minShare": 0.1 },
      { "tag": "ComboBox", "component": comboBoxComponent, "minShare": 0.5 },
      { "tag": "Slider", "component": sliderComponent, "minShare": 0.1 },
      { "tag": "TextField", "component": textFieldComponent, "minShare": 0.5 },
      { "tag": "ProgressBar", "component": progressBarComponent, "minShare": 0.5 },
      { "tag": "Label", "component": labelComponent, "minShare": 0.1 },
      { "tag": "ToolSeparator", "component": toolSeparatorComponent, "minShare": 0.02 },
      { "tag": "Pane", "component": paneComponent, "minShare": 0.5 },
      { "tag": "ItemDelegate", "component": itemDelegateComponent, "minShare": 0.01 }
    ];
  }

  // Fails unless the control paints at least minShare of its own bounds.
  function test_paints(row): void {
    const window = createTemporaryObject(row.component, null);
    verify(window !== null);
    verify(waitForItemPolished(window.control));
    verifyPainted(window.control, row.minShare);
  }

  // Moves the probe of the window to the rectangle of the open popup. The
  // popup hangs on an item that lies directly in the window, and its
  // position is final when its enter transition has ended and the window
  // has polished it. Fails unless the popup paints most of that rectangle.
  function verifyPopupPaints(window: VisualTestWindow, popup: T.Popup): void {
    tryCompare(popup, "opened", true);
    verify(waitForPolish(window));
    window.probe.x = popup.parent.x + popup.x;
    window.probe.y = popup.parent.y + popup.y;
    window.probe.height = popup.height;
    window.probe.width = popup.width;
    verifyPainted(window.probe, 0.5);
  }

  function test_popup_paints(): void {
    const window = createTemporaryObject(popupComponent, null);
    verify(window !== null);
    window.popup.open();
    verifyPopupPaints(window, window.popup);
  }

  function test_menu_paints(): void {
    const window = createTemporaryObject(menuComponent, null);
    verify(window !== null);
    window.menu.open();
    verifyPopupPaints(window, window.menu);
  }

  function test_tool_tip_paints(): void {
    const window = createTemporaryObject(toolTipComponent, null);
    verify(window !== null);
    verifyPopupPaints(window, window.toolTip);
  }

  function test_combo_box_popup_paints(): void {
    const window = createTemporaryObject(comboBoxComponent, null);
    verify(window !== null);
    window.control.popup.open();
    verifyPopupPaints(window, window.control.popup);
  }
}
