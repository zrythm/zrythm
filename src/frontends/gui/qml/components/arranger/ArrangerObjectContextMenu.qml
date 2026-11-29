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
  required property ArrangerObjectSelectionOperator selectionOperator

  // Receives the cut, copy, paste, duplicate and delete requests, which
  // the window's global actions send as well.
  required property ViewContext viewContext

  // Values assigned each time the menu opens, in onAboutToShow.
  QtObject {
    id: lastOpen

    property bool colorEntryVisible: false
    property bool timebaseEntryVisible: false
    property point menuPos
  }

  // Read the entry visibility from the operator each time the menu opens:
  // as bindings, these calls would not track the selection content.
  onAboutToShow: {
    lastOpen.timebaseEntryVisible = root.selectionOperator.selectionHasTimebaseProviders(root.arrangerSelectionModel);
    lastOpen.colorEntryVisible = root.selectionOperator.selectionHasColorableObjects(root.arrangerSelectionModel);
    // The menu's x and y are relative to its parent item. Record its
    // position in overlay coordinates while it is open, for the color
    // picker.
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

    onTriggered: root.selectionOperator.toggleMute(root.arrangerSelectionModel)
  }

  MenuItem {
    text: qsTr("Color…")

    visible: lastOpen.colorEntryVisible

    // Opens the picker centered on the menu, with the same top edge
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
    title: qsTr("Timebase")
    visible: lastOpen.timebaseEntryVisible

    MenuItem {
      text: qsTr("Inherit from Track")

      onTriggered: root.selectionOperator.clearTimebaseOverride(root.arrangerSelectionModel)
    }

    MenuItem {
      text: qsTr("Musical")

      onTriggered: root.selectionOperator.setTimebaseOverride(root.arrangerSelectionModel, 0)
    }

    MenuItem {
      text: qsTr("Absolute")

      onTriggered: root.selectionOperator.setTimebaseOverride(root.arrangerSelectionModel, 1)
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
      colorPicker.pickedObject = root.selectionOperator.firstSelectedColorableObject(root.arrangerSelectionModel);
      colorPicker.pickedTrack = root.selectionOperator.firstSelectedColorableObjectTrack(root.arrangerSelectionModel);
    }
    onColorSelected: (picked) => {
      // A pick equal to the owning track's type default resets to
      // the default instead of pinning the mode-specific default
      if (colorPicker.pickedTrack && Qt.colorEqual(picked, TrackColors.defaultColor(colorPicker.pickedTrack.type, ZrythmTheme.darkMode)))
        root.selectionOperator.unsetColor(root.arrangerSelectionModel);
      else
        root.selectionOperator.setColor(root.arrangerSelectionModel, picked);
    }
    onUnsetRequested: () => root.selectionOperator.unsetColor(root.arrangerSelectionModel)
  }
}
