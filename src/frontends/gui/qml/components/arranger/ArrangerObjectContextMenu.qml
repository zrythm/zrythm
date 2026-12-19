// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick.Controls
import Zrythm
import ZrythmStyle

// Context menu of an arranger: the edit operations of the arranger's view
// context (cut, copy, paste, duplicate, delete), mute, and the color and
// timebase of the selected objects.
Menu {
  id: root

  // The selection the entries act on.
  required property ItemSelectionModel arrangerSelectionModel

  // Runs the object operations (mute, color, timebase).
  required property ArrangerObjectController arrangerObjectController

  // Receives the cut, copy, paste, duplicate and delete requests.
  required property ViewContext viewContext

  // Values assigned each time the menu opens, in onAboutToShow.
  QtObject {
    id: lastOpen

    property bool colorEntryVisible: false
    property bool timebaseEntryVisible: false
    property point menuPos
  }

  // The controller reports the entry visibility for the current selection
  // content, so read it each time the menu opens.
  onAboutToShow: {
    lastOpen.timebaseEntryVisible = root.arrangerObjectController.selectionHasTimebaseProviders(root.arrangerSelectionModel);
    lastOpen.colorEntryVisible = root.arrangerObjectController.selectionHasColorableObjects(root.arrangerSelectionModel);
    // Qt lists the entry of a sub-menu independently of the sub-menu's
    // own `visible`, which opens and closes the sub-menu popup. The
    // entry's visibility is assigned here.
    for (let i = 0; i < root.count; ++i) {
      if (root.menuAt(i) === timebaseMenu)
        root.itemAt(i).visible = lastOpen.timebaseEntryVisible;
    }
    // The menu's x and y are relative to its parent item. Record its
    // position in overlay coordinates for the color picker.
    lastOpen.menuPos = root.parent.mapToItem(Overlay.overlay, root.x, root.y);
  }

  MenuItem {
    text: qsTr("Cut")

    onTriggered: root.viewContext.cutRequested()
  }

  MenuItem {
    text: qsTr("Copy")

    onTriggered: root.viewContext.copyRequested()
  }

  MenuItem {
    text: qsTr("Paste")

    onTriggered: root.viewContext.pasteRequested()
  }

  MenuItem {
    text: qsTr("Duplicate")

    onTriggered: root.viewContext.duplicateRequested()
  }

  MenuItem {
    text: qsTr("Delete")

    onTriggered: root.viewContext.deleteRequested()
  }

  MenuSeparator {
  }

  MenuItem {
    text: qsTr("Toggle &Mute")

    onTriggered: root.arrangerObjectController.toggleMute(root.arrangerSelectionModel)
  }

  MenuItem {
    text: qsTr("Color…")

    visible: lastOpen.colorEntryVisible

    // Opens the picker centered on the menu, with the same top edge.
    onTriggered: {
      colorPicker.x = lastOpen.menuPos.x + (root.width - colorPicker.width) / 2
      colorPicker.y = lastOpen.menuPos.y
      colorPicker.open()
    }
  }

  MenuSeparator {
    visible: lastOpen.timebaseEntryVisible
  }

  Menu {
    id: timebaseMenu

    title: qsTr("Timebase")

    MenuItem {
      text: qsTr("Inherit from Track")

      onTriggered: root.arrangerObjectController.clearTimebaseOverride(root.arrangerSelectionModel)
    }

    MenuItem {
      text: qsTr("Musical")

      onTriggered: root.arrangerObjectController.setTimebaseOverride(root.arrangerSelectionModel, 0)
    }

    MenuItem {
      text: qsTr("Absolute")

      onTriggered: root.arrangerObjectController.setTimebaseOverride(root.arrangerSelectionModel, 1)
    }
  }

  // Color picker of the selected objects. Its parent is the window overlay,
  // so its position is in overlay coordinates.
  ColorPickerPopover {
    id: colorPicker

    property ArrangerObject pickedObject: null
    property Track pickedTrack: null

    parent: Overlay.overlay

    currentColor: colorPicker.pickedObject && colorPicker.pickedObject.color
                  ? colorPicker.pickedObject.color.color : "transparent"
    useColor: colorPicker.pickedObject && colorPicker.pickedObject.color
              ? colorPicker.pickedObject.color.useColor : false
    defaultColor: colorPicker.pickedTrack
                  ? TrackColors.effectiveColor(colorPicker.pickedTrack, ZrythmTheme.darkMode) : colorPicker.palette.button

    onAboutToShow: {
      colorPicker.pickedObject = root.arrangerObjectController.firstSelectedColorableObject(root.arrangerSelectionModel);
      colorPicker.pickedTrack = root.arrangerObjectController.firstSelectedColorableObjectTrack(root.arrangerSelectionModel);
    }
    onColorSelected: (picked) => {
      // A pick equal to the default color of the track's type unsets the
      // color, so the object follows the default color of the active theme
      // mode
      if (colorPicker.pickedTrack && Qt.colorEqual(picked, TrackColors.defaultColor(colorPicker.pickedTrack.type, ZrythmTheme.darkMode)))
        root.arrangerObjectController.unsetColor(root.arrangerSelectionModel);
      else
        root.arrangerObjectController.setColor(root.arrangerSelectionModel, picked);
    }
    onUnsetRequested: () => root.arrangerObjectController.unsetColor(root.arrangerSelectionModel)
  }
}
