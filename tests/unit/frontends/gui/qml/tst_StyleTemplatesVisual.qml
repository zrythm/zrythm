// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QmlTests
import ZrythmStyle

// Paint contracts and golden images of the style templates. Each control
// paints its own visual in a VisualTestWindow, on the software renderer.
VisualTestCase {
  // The accent token before the test function ran.
  property string accentBefore: ""

  // The theme mode before the test function ran. The tests use the dark
  // theme, and a row of a golden image sets the theme of the image.
  property bool themeBefore: true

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
      property alias popup: control.popup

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

  // A label with text of every script that the bundled fonts cover, one
  // script per line. The Han characters have different forms in the SC and
  // TC files, so the golden images of this row show which file draws them.
  Component {
    id: mixedScriptLabelComponent

    VisualTestWindow {
      property alias control: control

      Label {
        id: control

        anchors.centerIn: parent
        text: "Zrythm\nこんにちは\nカタカナ\n안녕하세요\n骨刃次\nمرحبا\nשלום\nสวัสดี\n♪ → ★"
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
      property alias popup: menu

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
      property alias popup: toolTip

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
      {
        "tag": "MixedScriptLabel",
        "component": mixedScriptLabelComponent,
        "minShare": 0.1
      },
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

  // The popups, each in the window that hosts it. The window of a row
  // exposes the popup as "popup".
  function test_popup_paints_data() {
    return [
      { "tag": "Popup", "component": popupComponent },
      { "tag": "Menu", "component": menuComponent },
      { "tag": "ToolTip", "component": toolTipComponent },
      { "tag": "ComboBoxPopup", "component": comboBoxComponent }
    ];
  }

  // Opens the popup and moves the probe of the window to its rectangle.
  // The popup hangs on an item that lies directly in the window, and its
  // position is final when its enter transition has ended and the window
  // has polished it.
  function moveProbeToPopup(window: VisualTestWindow, popup: T.Popup): void {
    popup.open();
    tryCompare(popup, "opened", true);
    verify(waitForPolish(window));
    window.probe.x = popup.parent.x + popup.x;
    window.probe.y = popup.parent.y + popup.y;
    window.probe.height = popup.height;
    window.probe.width = popup.width;
  }

  // Fails unless the open popup paints most of its rectangle.
  function test_popup_paints(row): void {
    const window = createTemporaryObject(row.component, null);
    verify(window !== null);
    moveProbeToPopup(window, window.popup);
    verifyPainted(window.probe, 0.5);
  }

  // The golden images of the given rows in the given state: a row of the
  // dark theme and a row of the light theme for each given row. The golden
  // image of a row is style/<tag>-<state>-<theme>.
  function goldenImageRows(rows, state: string, popup: bool): var {
    const result = [];
    for (const row of rows) {
      for (const theme of [ "dark", "light" ]) {
        result.push({
          "tag": `${row.tag}-${theme}`,
          "component": row.component,
          "dark": theme === "dark",
          "golden": `style/${row.tag}-${state}-${theme}`,
          "popup": popup
        });
      }
    }
    return result;
  }

  // The rows of all golden images: the controls at rest and the open
  // popups, each in the dark theme and in the light theme.
  function goldenRows(): var {
    return goldenImageRows(test_paints_data(), "resting", false).concat(
      goldenImageRows(test_popup_paints_data(), "open", true));
  }

  // The item that holds the pixels of the golden image of the row: the
  // control at rest, or the probe after it moved to the open popup.
  function goldenItem(row): Item {
    const window = createTemporaryObject(row.component, null);
    verify(window !== null);
    if (row.popup) {
      moveProbeToPopup(window, window.popup);
      return window.probe;
    }
    verify(waitForItemPolished(window.control));
    return window.control;
  }

  function test_matches_golden_data(): var {
    return goldenRows();
  }

  // Sets the mode and the accent of the row of a golden image. The
  // accent is the default accent token of the application; the theme
  // derives its color from the mode.
  function applyTheme(dark: bool): void {
    ZrythmTheme.accentToken = "zrythm-orange";
    ZrythmTheme.darkMode = dark;
  }

  // Fails unless the pixels of the item equal its golden image.
  function test_matches_golden(row): void {
    applyTheme(row.dark);
    verifyGolden(goldenItem(row), row.golden);
  }

  function test_write_golden_images_data(): var {
    return goldenRows();
  }

  // Writes the golden image of the row. The function skips while
  // ZRYTHM_UPDATE_GOLDENS is not 1.
  function test_write_golden_images(row): void {
    if (!TestUtils.goldenUpdatesEnabled)
      skip("Set ZRYTHM_UPDATE_GOLDENS=1 to write the golden images");

    applyTheme(row.dark);
    writeGolden(goldenItem(row), row.golden);
  }

  function init(): void {
    accentBefore = ZrythmTheme.accentToken;
    themeBefore = ZrythmTheme.darkMode;
  }

  function cleanup(): void {
    ZrythmTheme.accentToken = accentBefore;
    ZrythmTheme.darkMode = themeBefore;
  }
}
