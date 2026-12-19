// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Zrythm
import ZrythmStyle

ColumnLayout {
  id: root

  // FIXME: find a cleaner way to get a MusicalScale instance for calling static methods
  readonly property MusicalScale _scaleHelper: MusicalScale {
  }
  readonly property ChordPadBank chordPadBank: root.session.uiState.chordPadBank
  required property ChordPresetManager chordPresetManager
  readonly property ChordTrack chordTrack: root.session.project.tracklist.singletonTracks.chordTrack ?? null
  required property ProjectSession session
  readonly property ChordPadBankController chordPadBankController: root.session.chordPadBankController

  function scoreToColor(score) {
    if (score < 0)
      return root.palette.button;
    const hue = score * 0.33;
    return Qt.hsla(hue, 0.7, 0.5, 1.0);
  }

  spacing: 0

  ChordSuggestionProvider {
    id: suggestionProvider

    currentScale: {
      if (!root.chordTrack)
        return null;
      const ticks = root.session.project.transport.playhead.ticks;
      const so = root.chordTrack.scaleAtTimelineTicks(ticks);
      return so ? (so as ScaleObject).scale : null;
    }
  }

  // Shared drag source for dragging chord pads into the chord arranger:
  // owned by the panel so it survives the destruction of the pad delegate
  // being dragged
  AutoDragItem {
    id: chordDragItem

    property ChordDescriptor chordDescriptor

    Drag.keys: ["application/x-zrythm-chord"]
    Drag.mimeData: chordDragItem.chordDescriptor ? {
      "application/x-zrythm-chord": JSON.stringify({
        root: chordDragItem.chordDescriptor.rootNote,
        type: chordDragItem.chordDescriptor.chordType,
        accent: chordDragItem.chordDescriptor.chordAccent,
        hasBass: chordDragItem.chordDescriptor.hasBass,
        bass: chordDragItem.chordDescriptor.hasBass ? chordDragItem.chordDescriptor.bassNote : 0,
        inversion: chordDragItem.chordDescriptor.inversion
      })
    } : ({})
    Drag.supportedActions: Qt.CopyAction
  }

  ZrythmToolBar {
    Layout.fillWidth: true

    leftItems: [
      MenuButton {
        text: qsTr("Presets")
        tooltipText: qsTr("Populate pads from a preset")

        menu: presetMenu

        Menu {
          id: presetMenu

          Menu {
            id: fromScaleMenu

            title: qsTr("From Scale")

            Instantiator {
              model: root._scaleHelper.availableScaleTypesWithTriads()

              delegate: Menu {
                id: scaleMenu

                required property var modelData

                title: modelData.display

                Instantiator {
                  model: 12

                  delegate: MenuItem {
                    required property int index

                    text: root._scaleHelper.noteToString(index)

                    onTriggered: root.chordPadBankController.applyPresetFromScale(scaleMenu.modelData.value, index)
                  }

                  onObjectAdded: (index, object) => {
                    scaleMenu.addItem(object);
                  }
                  onObjectRemoved: (index, object) => {
                    scaleMenu.removeItem(object);
                  }
                }
              }

              onObjectAdded: (index, object) => {
                fromScaleMenu.addMenu(object);
              }
              onObjectRemoved: (index, object) => {
                fromScaleMenu.removeMenu(object);
              }
            }
          }

          MenuSeparator {
          }

          Instantiator {
            model: root.chordPresetManager.categories()

            delegate: Menu {
              id: categoryMenu

              required property string modelData

              title: modelData

              Instantiator {
                model: root.chordPresetManager.presetsInCategory(categoryMenu.modelData)

                delegate: MenuItem {
                  required property var modelData

                  text: modelData.name

                  onTriggered: root.chordPadBankController.applyPreset(modelData)
                }

                onObjectAdded: (index, object) => {
                  categoryMenu.addItem(object);
                }
                onObjectRemoved: (index, object) => {
                  categoryMenu.removeItem(object);
                }
              }
            }

            onObjectAdded: (index, object) => {
              presetMenu.addMenu(object);
            }
            onObjectRemoved: (index, object) => {
              presetMenu.removeMenu(object);
            }
          }
        }
      }
    ]
    rightItems: [
      Label {
        text: qsTr("Transpose")
      },
      ToolButton {
        icon.source: ResourceManager.getIconUrl("gnome-icon-library", "go-up-symbolic.svg")

        onClicked: root.chordPadBankController.transposePads(true)

        ToolTip {
          text: qsTr("Transpose Up")
        }
      },
      ToolButton {
        icon.source: ResourceManager.getIconUrl("gnome-icon-library", "go-down-symbolic.svg")

        onClicked: root.chordPadBankController.transposePads(false)

        ToolTip {
          text: qsTr("Transpose Down")
        }
      }
    ]
  }

  Label {
    id: chordGlyphMetrics

    font.bold: true
    text: "A♯♭♮°ødim"
    visible: false
  }

  RowLayout {
    Layout.fillWidth: true
    Layout.leftMargin: 8
    Layout.preferredHeight: chordGlyphMetrics.height
    Layout.rightMargin: 8

    Label {
      color: root.palette.placeholderText
      text: !root.chordTrack || suggestionProvider.currentScale === null ? qsTr("Add a scale to the chord track to see chord suggestions") : qsTr("Press a chord for suggestions")
      visible: suggestionProvider.topSuggestions.length === 0
    }

    Label {
      id: suggestionsLabel

      font.bold: true
      text: qsTr("Suggestions:")
      visible: suggestionProvider.topSuggestions.length > 0
    }

    Repeater {
      model: suggestionProvider.topSuggestions

      Label {
        required property var modelData

        color: root.scoreToColor(modelData.score)
        font.bold: true
        text: modelData.chordName
      }
    }
  }

  Flow {
    Layout.fillWidth: true
    padding: ZrythmTheme.buttonPadding
    spacing: ZrythmTheme.buttonPadding

    Repeater {
      model: root.chordPadBank

      delegate: Item {
        id: padWrapper

        required property ChordDescriptor chordDescriptor
        required property int index
        property real previousSuggestionScore: -1.0
        property real suggestionScore: -1.0

        height: 64
        width: 120

        HoverHandler {
          id: padHoverHandler
        }

        DragHandler {
          id: padDragHandler

          target: null

          onActiveChanged: {
            if (active) {
              chordDragItem.chordDescriptor = padWrapper.chordDescriptor;
              chordDragItem.Drag.active = true;
            } else {
              chordDragItem.Drag.active = false;
            }
          }
        }

        AbstractButton {
          id: padButton

          anchors.fill: parent

          background: Rectangle {
            border.color: root.palette.mid
            border.width: 1
            color: padButton.pressed ? root.palette.highlight : root.palette.button
            radius: ZrythmTheme.toolButtonRadius
          }
          contentItem: Item {
            Label {
              anchors.centerIn: parent
              color: padButton.pressed ? root.palette.highlightedText : root.palette.text
              font.bold: padButton.pressed
              horizontalAlignment: Text.AlignHCenter
              text: padWrapper.chordDescriptor ? padWrapper.chordDescriptor.displayName : ""
              verticalAlignment: Text.AlignVCenter
            }
          }

          onCanceled: {
            if (root.chordTrack && padWrapper.chordDescriptor)
              root.chordTrack.auditionChord(padWrapper.chordDescriptor, false);
          }
          onPressed: {
            if (root.chordTrack && padWrapper.chordDescriptor)
              root.chordTrack.auditionChord(padWrapper.chordDescriptor, true);
            suggestionProvider.currentChord = padWrapper.chordDescriptor;
          }
          onReleased: {
            if (root.chordTrack && padWrapper.chordDescriptor)
              root.chordTrack.auditionChord(padWrapper.chordDescriptor, false);
            suggestionProvider.scheduleClear();
          }
        }

        Connections {
          function onSuggestionsChanged() {
            if (suggestionProvider.currentChord && padWrapper.chordDescriptor) {
              padWrapper.suggestionScore = suggestionProvider.scoreForChord(padWrapper.chordDescriptor);
            } else {
              padWrapper.suggestionScore = -1.0;
            }
          }

          target: suggestionProvider
        }

        // Score indicator strip along the bottom of the pad.
        // Width encodes the score magnitude, color encodes the score hue.
        // Entry: expand from center + fade in.
        // Exit: fade out + slight contract.
        // Score updates while active: width/color animate smoothly via Behavior.
        Rectangle {
          id: scoreStrip

          color: root.scoreToColor(padWrapper.suggestionScore)
          height: 5
          opacity: 0
          radius: 1.5
          scale: 0
          transformOrigin: Item.Center
          visible: padWrapper.suggestionScore >= 0 || exitAnim.running
          width: Math.max(8, padWrapper.width * padWrapper.suggestionScore)

          Behavior on color {
            ColorAnimation {
              duration: ZrythmTheme.animationDuration
              easing.type: ZrythmTheme.animationEasingType
            }
          }
          Behavior on width {
            NumberAnimation {
              duration: ZrythmTheme.animationDuration
              easing.type: ZrythmTheme.animationEasingType
            }
          }

          anchors {
            bottom: parent.bottom
            bottomMargin: 2
            horizontalCenter: parent.horizontalCenter
          }
        }

        // Detect score transitions and kick off entry/exit animations.
        Connections {
          function onSuggestionScoreChanged() {
            const newScore = padWrapper.suggestionScore;
            const oldScore = padWrapper.previousSuggestionScore;
            padWrapper.previousSuggestionScore = newScore;

            const becameActive = newScore >= 0 && oldScore < 0;
            const becameInactive = newScore < 0 && oldScore >= 0;

            if (becameActive) {
              exitAnim.stop();
              entryAnim.start();
            } else if (becameInactive) {
              entryAnim.stop();
              exitAnim.start();
            }
            // Score-only updates (>=0 → >=0) are handled by the
            // Behavior on width/color — nothing to do here.
          }

          target: padWrapper
        }

        ParallelAnimation {
          id: entryAnim

          ScaleAnimator {
            duration: ZrythmTheme.animationDuration
            easing.type: ZrythmTheme.animationEasingType
            from: 0
            target: scoreStrip
            to: 1
          }

          OpacityAnimator {
            duration: ZrythmTheme.animationDuration
            easing.type: ZrythmTheme.animationEasingType
            from: 0
            target: scoreStrip
            to: 1
          }
        }

        ParallelAnimation {
          id: exitAnim

          OpacityAnimator {
            duration: ZrythmTheme.animationDuration
            easing.type: ZrythmTheme.animationEasingType
            from: 1
            target: scoreStrip
            to: 0
          }

          ScaleAnimator {
            duration: ZrythmTheme.animationDuration
            easing.type: ZrythmTheme.animationEasingType
            from: 1
            target: scoreStrip
            to: 0.6
          }
        }

        // Hover actions button overlay (single corner button)
        Item {
          id: hoverOverlay

          anchors.fill: parent
          visible: padHoverHandler.hovered

          // More-actions button (top-right)
          ToolButton {
            font.pixelSize: 14
            opacity: 0.7
            text: "\u22ef"

            onClicked: padActionsMenu.popup()

            anchors {
              margins: 2
              right: parent.right
              top: parent.top
            }
          }
        }

        // Right-click anywhere on the pad opens the same actions menu
        TapHandler {
          acceptedButtons: Qt.RightButton

          onTapped: padActionsMenu.popup()
        }

        Menu {
          id: padActionsMenu

          MenuItem {
            text: qsTr("Edit\u2026")

            onTriggered: {
              editDialogLoader.active = true;
              const dialog = editDialogLoader.item as ChordSelectorDialog;
              dialog.editIndex = padWrapper.index;
              dialog.applyFromDescriptor(padWrapper.chordDescriptor);
              dialog.open();
            }
          }

          MenuItem {
            text: qsTr("Remove")

            onTriggered: root.chordPadBankController.removePad(padWrapper.index)
          }

          MenuSeparator {
          }

          MenuItem {
            enabled: padWrapper.chordDescriptor ? padWrapper.chordDescriptor.inversion > padWrapper.chordDescriptor.minInversion : false
            text: qsTr("Invert Backward")

            onTriggered: {
              if (padWrapper.chordDescriptor) {
                const d = padWrapper.chordDescriptor;
                root.chordPadBankController.editPad(padWrapper.index, d.rootNote, d.chordType, d.chordAccent, d.inversion - 1, d.hasBass, d.bassNote);
              }
            }
          }

          MenuItem {
            enabled: padWrapper.chordDescriptor ? padWrapper.chordDescriptor.inversion < padWrapper.chordDescriptor.maxInversion : false
            text: qsTr("Invert Forward")

            onTriggered: {
              if (padWrapper.chordDescriptor) {
                const d = padWrapper.chordDescriptor;
                root.chordPadBankController.editPad(padWrapper.index, d.rootNote, d.chordType, d.chordAccent, d.inversion + 1, d.hasBass, d.bassNote);
              }
            }
          }

          MenuSeparator {
          }

          MenuItem {
            text: qsTr("Transpose Up")

            onTriggered: {
              if (padWrapper.chordDescriptor) {
                const d = padWrapper.chordDescriptor;
                root.chordPadBankController.editPad(padWrapper.index, (d.rootNote + 1) % 12, d.chordType, d.chordAccent, d.inversion, d.hasBass, d.bassNote);
              }
            }
          }

          MenuItem {
            text: qsTr("Transpose Down")

            onTriggered: {
              if (padWrapper.chordDescriptor) {
                const d = padWrapper.chordDescriptor;
                root.chordPadBankController.editPad(padWrapper.index, (d.rootNote + 11) % 12, d.chordType, d.chordAccent, d.inversion, d.hasBass, d.bassNote);
              }
            }
          }
        }
      }
    }

    // "Add" pad at the end
    AbstractButton {
      height: 64
      width: 120

      background: Rectangle {
        border.color: root.palette.mid
        border.width: 1
        color: "transparent"
        radius: ZrythmTheme.toolButtonRadius
      }
      contentItem: Label {
        color: root.palette.mid
        font.pixelSize: 24
        horizontalAlignment: Text.AlignHCenter
        text: "+"
        verticalAlignment: Text.AlignVCenter
      }

      onClicked: root.chordPadBankController.addPad(MusicalScale.MusicalNote.C, MusicalScale.ChordType.Major, MusicalScale.ChordAccent.None, 0)
    }
  }

  Loader {
    id: editDialogLoader

    active: false

    sourceComponent: ChordSelectorDialog {
      id: editDialog

      chordTrack: root.chordTrack
      playheadTicks: root.session.project.transport.playhead.ticks

      onAccepted: {
        root.chordPadBankController.editPad(editDialog.editIndex, editDialog.tempRootNote, editDialog.tempChordType, editDialog.tempChordAccent, editDialog.tempInversion, editDialog.tempHasBass, editDialog.tempBassNote);
      }
      onClosed: {
        editDialogLoader.active = false;
      }
    }
  }
}
