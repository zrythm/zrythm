// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zrythm
import ZrythmStyle

GridLayout {
  id: root

  required property AutomationClip automationClip
  required property AutomationEditor automationEditor
  required property ClipEditor clipEditor
  readonly property Project project: session.project
  readonly property ArrangerObjectController arrangerObjectController: root.session.arrangerObjectController
  required property ProjectSession session
  required property EditorArrangerObjectsModel unifiedObjectsModel

  columnSpacing: 0
  columns: 3
  rowSpacing: 0
  rows: 3

  ZrythmToolBar {
    id: topOfPianoRollToolbar

    leftItems: [
      ToolButton {
        checkable: true
        checked: false
        icon.source: ResourceManager.getIconUrl("font-awesome", "drum-solid.svg")

        ToolTip {
          text: qsTr("Drum Notation")
        }
      }
    ]
  }

  Ruler {
    id: paneRuler

    Layout.fillWidth: true
    clipObject: root.automationClip
    clipController: root.session.clipController
    editorSettings: root.automationEditor
    snapGrid: root.session.uiState.snapGridEditor
    tempoMap: root.project.tempoMap
    track: root.project.tracklist.getTrackForTimelineObject(root.automationClip)
    transport: root.project.transport
    transportController: root.session.transportController
  }

  ColumnLayout {
    Layout.alignment: Qt.AlignTop
    Layout.rowSpan: 3

    ToolButton {
      icon.source: ResourceManager.getIconUrl("gnome-icon-library", "chat-symbolic.svg")

      ToolTip {
        text: qsTr("Zoom In")
      }
    }
  }

  Item {
    id: automationLegend

    Layout.fillHeight: true
  }

  // Selection of the pane's arranger, exposed for toolbar function menus.
  readonly property alias selectionModel: paneSelectionModel

  ItemSelectionModel {
    id: paneSelectionModel

    function getObjectFromUnifiedIndex(unifiedIndex: var): ArrangerObject {
      const sourceIndex = root.unifiedObjectsModel.mapToSource(unifiedIndex);
      return sourceIndex.data(ArrangerObjectListModel.ArrangerObjectPtrRole);
    }

    model: root.unifiedObjectsModel
  }

  SelectionFeed {
    model: paneSelectionModel
    scope: Operations.SelectionScope.AutomationEditor
    source: root.session.selectionSource
  }

  AutomationArranger {
    id: automationArranger

    Layout.fillHeight: true
    Layout.fillWidth: true
    arrangerContentHeight: automationLegend.height
    arrangerSelectionModel: paneSelectionModel
    automationEditor: root.automationEditor
    clipContext: root.clipEditor.clipObject
    clipEditor: root.clipEditor
    gestureController: root.session.gestureController
    objectCreator: root.session.arrangerObjectCreator
    ruler: paneRuler
    arrangerObjectController: root.arrangerObjectController
    snapGrid: root.session.uiState.snapGridEditor
    tempoMap: root.project.tempoMap
    tool: root.session.uiState.tool
    transport: root.project.transport
    transportController: root.session.transportController
    undoStack: root.session.undoStack
    unifiedObjectsModel: root.unifiedObjectsModel
  }
}
