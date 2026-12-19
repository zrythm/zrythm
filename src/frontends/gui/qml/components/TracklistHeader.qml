// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

import QtQuick.Controls
import QtQuick.Dialogs
import ZrythmGui
import Zrythm
import ZrythmStyle

ZrythmToolBar {
  id: root

  property alias clipLauncherVisible: clipLauncherVisibleButton.checked
  property alias tempoMapVisible: tempoMeterButton.checked
  property alias timelineVisible: timelineVisibleButton.checked
  required property FileDialog importFileDialog
  required property TrackCollectionController trackCollectionController
  required property Tracklist tracklist

  leftItems: [
    ToolButton {
      icon.source: ResourceManager.getIconUrl("zrythm-dark", "add.svg")

      onClicked: {
        addMenu.popup();
      }

      ToolTip {
        text: qsTr("Add track")
      }

      Menu {
        id: addMenu

        MenuItem {
          text: qsTr("Add _MIDI Track")

          onTriggered: root.trackCollectionController.addTrack(Track.Midi)
        }

        MenuItem {
          text: qsTr("Add Audio Track")

          onTriggered: root.trackCollectionController.addTrack(Track.Audio)
        }

        MenuSeparator {
        }

        MenuItem {
          text: qsTr("Import File…")

          onTriggered: root.importFileDialog.open()
        }

        MenuSeparator {
        }

        MenuItem {
          text: qsTr("Add Audio FX Track")

          onTriggered: root.trackCollectionController.addTrack(Track.AudioBus)
        }

        MenuItem {
          text: qsTr("Add MIDI FX Track")

          onTriggered: root.trackCollectionController.addTrack(Track.MidiBus)
        }

        MenuSeparator {
        }

        MenuItem {
          text: qsTr("Add Audio Group Track")

          onTriggered: root.trackCollectionController.addTrack(Track.AudioGroup)
        }

        MenuItem {
          text: qsTr("Add MIDI Group Track")

          onTriggered: root.trackCollectionController.addTrack(Track.MidiGroup)
        }

        MenuSeparator {
        }

        MenuItem {
          text: qsTr("Add Folder Track")

          onTriggered: root.trackCollectionController.addTrack(Track.Folder)
        }
      }
    },
    ToolButton {
      id: clipLauncherVisibleButton

      checkable: true
      checked: false
      icon.source: ResourceManager.getIconUrl("gnome-icon-library", "mouse-keys-symbolic.svg")

      ToolTip {
        text: qsTr("Clip Launcher")
      }
    },
    ToolButton {
      id: timelineVisibleButton

      checkable: true
      checked: true
      icon.source: ResourceManager.getIconUrl("gnome-icon-library", "ruler-angled-symbolic.svg")

      ToolTip {
        text: qsTr("Timeline")
      }
    }
  ]
  rightItems: [
    ToolButton {
      id: tempoMeterButton

      checkable: true
      checked: false
      ToolTip {
      text: qsTr("BPM & Time Signature")
      }

      icon.source: ResourceManager.getIconUrl("zrythm-dark", "bpm-time-signature.svg")
    }
  ]
}
