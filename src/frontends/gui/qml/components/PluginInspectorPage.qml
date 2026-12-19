// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zrythm

ScrollView {
  id: root

  // Pushes undoable parameter edits for the parameter list
  required property ParameterController parameterController
  required property Plugin plugin

  ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
  contentWidth: availableWidth
  implicitWidth: content.implicitWidth + (ScrollBar.vertical.visible ? ScrollBar.vertical.width : 0)

  ColumnLayout {
    id: content

    width: root.availableWidth

    // Plugin Properties
    ExpanderBox {
      Layout.fillWidth: true
      icon.source: ResourceManager.getIconUrl("gnome-icon-library", "general-properties-symbolic.svg")
      title: qsTr("Plugin Properties")

      frameContentItem: ColumnLayout {
        spacing: 4

        Label {
          text: qsTr("Name")
        }

        Label {
          Layout.fillWidth: true
          text: root.plugin.configuration.name
          wrapMode: Text.Wrap
        }

        Label {
          text: qsTr("Category")
        }

        Label {
          Layout.fillWidth: true
          text: root.plugin.configuration.category
        }

        Label {
          text: qsTr("Enabled")
        }

        Switch {
          checked: root.plugin.bypassParameter.baseValue < 0.5

          onToggled: {
            root.parameterController.setValue(root.plugin.bypassParameter, checked ? 0.0 : 1.0);
          }
        }

        Button {
          text: root.plugin.uiVisible ? qsTr("Hide UI") : qsTr("Show UI")

          onClicked: {
            root.plugin.uiVisible = !root.plugin.uiVisible;
          }
        }

        Label {
          text: qsTr("Gain")
        }

        RowLayout {
          Layout.fillWidth: true

          Slider {
            Layout.fillWidth: true
            from: 0.0
            to: 1.0
            value: root.plugin.gainParameter.baseValue

            onMoved: {
              root.parameterController.setValue(root.plugin.gainParameter, value);
            }
          }

          Label {
            text: {
              const val = root.plugin.gainParameter.range.convertFrom0To1(root.plugin.gainParameter.baseValue);
              return Number(val).toFixed(2);
            }
          }
        }
      }
    }

    // Parameters (scrollable)
    ExpanderBox {
      Layout.fillWidth: true
      title: qsTr("Parameters")

      frameContentItem: PluginParameterListView {
        parameterController: root.parameterController
        plugin: root.plugin
      }
    }
  }
}
