// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import ZrythmStyle
import ZrythmArrangement
import ZrythmGui
import Zrythm

Arranger {
  id: root

  readonly property ChordClip chordClip: clipEditor.clipObject as ChordClip
  required property ChordRowListModel chordRowModel
  required property ChordTrack chordTrack
  required property int rowHeight
  readonly property Track track: clipEditor.track

  // Emitted when the user draws on empty space (below all rows) and a chord
  // selector popup is needed to pick the new chord type.
  signal chordCreationRequested(double ticks)

  // Emitted when selected chord objects should change to the target row's chord.
  signal verticalChordChangeRequested(var targetDescriptor)

  beginObjectCreation: root.beginChordObjectCreation
  createObjectAt: root.createChordObjectAt
  createdObjectTypeAt: root.chordObjectTypeAt
  getObjectY: root.getChordObjectY
  moveSelectionsY: root.moveSelectionsByRow
  moveTemporaryObjectsY: root.moveTemporaryObjectsByRow

  function beginChordObjectCreation(coordinates: point): ChordObject {
    const obj = createChordObjectAt(coordinates);
    if (obj !== null) {
      root.currentAction = Arranger.CreatingResizingMovingR;
      root.selectSingleObject(root.chordClip.chordObjects, root.chordClip.chordObjects.rowCount() - 1);
      CursorManager.setResizeEndCursor();
      return obj;
    }

    // Empty zone (below all rows): ask the user to pick a chord type
    const tickPosition = coordinates.x / root.ruler.pxPerTick;
    root.chordCreationRequested(tickPosition - root.chordClip.position.ticks);
    return null;
  }

  function createChordObjectAt(coordinates: point): ChordObject {
    const row = Math.floor(coordinates.y / root.rowHeight);
    if (row < 0 || row >= root.chordRowModel.rowCount()) {
      return null;
    }

    const tickPosition = coordinates.x / root.ruler.pxPerTick;
    const localTickPosition = tickPosition - root.chordClip.position.ticks;
    const desc = root.chordRowModel.descriptorAtRow(row);
    return root.objectCreator.addChordObjectFromDescriptor(root.chordClip, localTickPosition, desc);
  }

  function chordObjectTypeAt(coordinates: point): int {
    const row = Math.floor(coordinates.y / root.rowHeight);
    return (row >= 0 && row < root.chordRowModel.rowCount()) ? ArrangerObject.ChordObject : -1;
  }

  function getChordObjectY(obj: ChordObject): real {
    return root.chordRowModel.rowForChordObject(obj) * root.rowHeight;
  }

  function moveSelectionsByRow(dy: real, prevY: real) {
    const prevRow = Math.floor(prevY / root.rowHeight);
    const currentRow = Math.floor((prevY + dy) / root.rowHeight);
    if (currentRow === prevRow)
      return;
    if (currentRow < 0 || currentRow >= root.chordRowModel.rowCount())
      return; // empty zone: no-op (keeps current data)

    const targetDesc = root.chordRowModel.descriptorAtRow(currentRow);
    root.verticalChordChangeRequested(targetDesc);
  }

  function moveTemporaryObjectsByRow(dy: real, prevY: real) {
    const prevRow = Math.floor(prevY / root.rowHeight);
    const currentRow = Math.floor((prevY + dy) / root.rowHeight);
    const deltaRows = currentRow - prevRow;
    root.dragState.dragDeltaY += deltaRows * root.rowHeight;
  }

  editorSettings: clipEditor.chordEditor
  enableYScroll: true
  scrollView.ScrollBar.horizontal.policy: ScrollBar.AsNeeded
  // Creation failure means the popup zone was clicked - no rubber-band
  // selection fallback
  selectionFallbackOnFailedCreation: false

  content: Repeater {
    id: chordObjectsRepeater

    anchors.fill: parent
    model: root.chordClip.chordObjects

    delegate: ArrangerObjectLoader {
      id: chordObjectLoader

      readonly property ChordObject chordObject: arrangerObject as ChordObject

      function _recomputeLayout() {
        const chordObj = chordObjectLoader.chordObject;
        const row = root.chordRowModel.rowForChordObject(chordObj);
        if (row < 0)
          return; // not yet grouped — keep the last layout until repopulated
        chordObjectLoader.y = row * root.rowHeight;

        // Chord objects have no length — derive width from next sibling or clip end
        const clip = chordObj.parentObject as ChordClip;
        let endTicks = chordObj.position.ticks;
        if (clip) {
          const myPos = chordObj.position.ticks;
          let nextPos = -1;
          const chordObjects = clip.chordObjects;
          for (let i = 0; i < chordObjects.rowCount(); i++) {
            const other = chordObjects.data(chordObjects.index(i, 0), ArrangerObjectListModel.ArrangerObjectPtrRole);
            const otherPos = other.position.ticks;
            if (otherPos > myPos + 1e-9 && (nextPos < 0 || otherPos < nextPos))
              nextPos = otherPos;
          }
          endTicks = nextPos >= 0 ? nextPos : clip.length.ticks;
        }
        chordObjectLoader.customWidth = Math.max((endTicks - chordObj.position.ticks) * root.ruler.pxPerTick, 2);
      }

      arrangerSelectionModel: root.arrangerSelectionModel
      customWidth: 2
      dragDeltaPx: root.dragState.dragDeltaPx
      dragDeltaY: root.dragState.dragDeltaY
      dragMode: root.dragState.dragMode
      height: root.rowHeight
      isLoopResize: root.dragState.isLoopResize
      model: chordObjectsRepeater.model
      pxPerTick: root.ruler.pxPerTick
      scrollViewWidth: root.scrollViewWidth
      scrollX: root.scrollX
      unifiedObjectsModel: root.unifiedObjectsModel

      sourceComponent: Component {
        ChordObjectView {
          id: chordObjectView

          arrangerObject: chordObjectLoader.arrangerObject
          chordTrack: root.chordTrack
          isSelected: chordObjectLoader.selectionTracker.isSelected
          objectCreator: root.objectCreator
          track: root.track
          undoStack: root.undoStack

          onHoveredChanged: {
            root.handleObjectHover(chordObjectView.hovered, chordObjectView);
          }
          onSelectionRequested: function (mouse) {
            root.handleObjectSelection(chordObjectsRepeater.model, chordObjectLoader.index, mouse);
          }
        }
      }

      Component.onCompleted: chordObjectLoader._recomputeLayout()
      onPxPerTickChanged: chordObjectLoader._recomputeLayout()

      Connections {
        function onContentChanged() {
          chordObjectLoader._recomputeLayout();
        }

        target: root.chordRowModel
      }
    }
  }

  // Handle drops from the chord pad panel.
  onCanvasDrop: drop => {
    if (!drop.formats.includes("application/x-zrythm-chord"))
      return;
    try {
      const payload = JSON.parse(drop.getDataAsString("application/x-zrythm-chord"));
      const hasBass = !!payload.hasBass;
      if (!payload || !Number.isFinite(payload.root) || !Number.isFinite(payload.type) || !Number.isFinite(payload.accent) || !Number.isFinite(payload.inversion) || (hasBass && !Number.isFinite(payload.bass)))
        return;
      const tickPosition = drop.x / root.ruler.pxPerTick;
      const localTickPosition = tickPosition - root.chordClip.position.ticks;
      root.objectCreator.addChordObjectFromFields(root.chordClip, localTickPosition, payload.root, payload.type, payload.accent, hasBass, hasBass ? payload.bass : MusicalScale.MusicalNote.C, payload.inversion);
      drop.accept(Qt.CopyAction);
    } catch (e) {
      // Malformed MIME data (stale/foreign drag source): ignore silently.
    }
  }
}
