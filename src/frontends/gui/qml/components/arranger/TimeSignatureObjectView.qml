// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import ZrythmStyle
import Zrythm

ArrangerObjectBaseView {
  id: root

  colorRole: ArrangerObjectBaseView.ColorRole.Label

  property TimeSignatureObject timeSignatureObject: root.arrangerObject as TimeSignatureObject
  required property TransportController transportController

  width: textMetrics.width + 2 * ZrythmTheme.buttonPadding

  ContextMenu.menu: Menu {
    Menu {
      title: qsTr("Set Beats Per Bar")

      Repeater {
        model: [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]

        MenuItem {
          readonly property int beatsPerBar: modelData
          required property var modelData

          text: beatsPerBar

          onTriggered: root.transportController.setTimeSignature(root.timeSignatureObject, beatsPerBar, root.timeSignatureObject.denominator)
        }
      }
    }

    Menu {
      title: qsTr("Set Beat Unit")

      Repeater {
        model: [2, 4, 8, 16]

        MenuItem {
          readonly property int beatUnit: modelData
          required property var modelData

          text: beatUnit

          onTriggered: root.transportController.setTimeSignature(root.timeSignatureObject, root.timeSignatureObject.numerator, beatUnit)
        }
      }
    }
  }

  Rectangle {
    anchors.fill: parent
    color: Qt.alpha (root.objectColor, ZrythmTheme.bodyAlpha)
    border.color: root.objectBorderColor
    border.width: 1
    radius: ZrythmTheme.toolButtonRadius
  }

  Text {
    id: nameText

    color: root.palette.text
    font: root.font
    padding: ZrythmTheme.buttonPadding
    text: "%1/%2".arg(root.timeSignatureObject.numerator).arg(root.timeSignatureObject.denominator)
  }

  TextMetrics {
    id: textMetrics

    font: nameText.font
    text: nameText.text
  }

  onObjectDoubleClicked: timeSigEditDialog.open()

  Dialog {
    id: timeSigEditDialog

    modal: true
    popupType: Popup.Window
    standardButtons: Dialog.Ok | Dialog.Cancel
    title: qsTr("Edit Time Signature")

    contentItem: ColumnLayout {
      spacing: ZrythmTheme.buttonPadding

      Label {
        text: qsTr("Beats per bar:")
      }

      SpinBox {
        id: numeratorSpinBox

        Layout.fillWidth: true
        editable: true
        from: 1
        to: 16
        value: root.timeSignatureObject.numerator
      }

      Label {
        text: qsTr("Beat unit:")
      }

      ComboBox {
        id: denominatorComboBox

        Layout.fillWidth: true
        model: [2, 4, 8, 16]
        Component.onCompleted: {
          const idx = denominatorComboBox.model.indexOf(root.timeSignatureObject.denominator);
          denominatorComboBox.currentIndex = idx >= 0 ? idx : 1;
        }
      }
    }

    onAboutToShow: {
      numeratorSpinBox.value = root.timeSignatureObject.numerator;
      const idx = denominatorComboBox.model.indexOf(root.timeSignatureObject.denominator);
      denominatorComboBox.currentIndex = idx >= 0 ? idx : 1;
    }

    onAccepted: root.transportController.setTimeSignature(root.timeSignatureObject, numeratorSpinBox.value, denominatorComboBox.currentValue)
  }
}
