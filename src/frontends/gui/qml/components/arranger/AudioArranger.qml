// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import Zrythm
import ZrythmArrangement
import ZrythmGui
import ZrythmStyle

Arranger {
  id: root

  readonly property AudioClip audioClip: clipEditor.clipObject as AudioClip
  required property AudioClipEditor audioEditor
  /** Index of the transform entry selected in the stack panel, or -1 when none. */
  required property int selectedTransformEntryIndex
  readonly property real clipWidth: root.audioClip ? root.audioClip.timelineLengthTicks * root.ruler.pxPerTick : 0
  readonly property real sourceWidth: root.audioClip ? root.audioClip.sourceTimelineLengthTicks * root.ruler.pxPerTick : 0
  readonly property real clipX: root.audioClip ? root.audioClip.position.ticks * root.ruler.pxPerTick : 0
  readonly property real fadeInPx: root.audioClip && root.audioClip.fadeRange ? root.audioClip.fadeRange.fadeInLength.ticks * root.ruler.pxPerTick : 0
  readonly property real fadeOutPx: root.audioClip && root.audioClip.fadeRange ? root.audioClip.fadeRange.fadeOutLength.ticks * root.ruler.pxPerTick : 0
  // Editor waveform ink: the shared musical-content color over the
  // clip's own color where set, else the track color, so the editor
  // renders identically to in-clip waveforms (DESIGN.md "Clips")
  readonly property color waveformInk: ZrythmTheme.contentColor (
    root.audioClip && root.audioClip.color.useColor
      ? root.audioClip.color.color : TrackColors.effectiveColor(root.track, ZrythmTheme.darkMode),
      false)
  readonly property Track track: clipEditor.track

  getObjectY: root.getAudioObjectY
  moveSelectionsY: root.keepObjectsInPlace
  moveTemporaryObjectsY: root.keepObjectsInPlace

  // A different clip being edited invalidates the selected range
  onAudioClipChanged: {
    if (root.audioEditor) {
      root.audioEditor.selectionStartTick = -1;
      root.audioEditor.selectionEndTick = -1;
    }
    functionRangeOverlay.updateRelativeTicks();
    transformEntryOverlay.updateRelativeTicks();
  }

  // The audio editor shows no arranger objects that a drag can move.
  function getAudioObjectY(obj: ArrangerObject): real {
    return 0;
  }

  function keepObjectsInPlace(dy: real, prevY: real) {
  }

  editorSettings: audioEditor
  enableYScroll: false
  scrollView.ScrollBar.horizontal.policy: ScrollBar.AsNeeded

  content: Item {
    id: contentItem

    readonly property color fadeCurveColor: Qt.alpha(palette.text, 0.5)
    readonly property color fadeOverlayColor: Qt.alpha(palette.shadow, 0.25)

    anchors.fill: parent

    // Drag-selects the time range that audio functions apply to. Sits below
    // the fade controls, and takes only the Select tool's left button.
    MouseArea {
      id: rangeSelectionMouseArea

      property real dragStartTick: 0
      property real dragEndTick: 0
      property real pressX: 0
      property bool rangeDragActive: false

      // Selection spans the clip's full audio source, independently of its
      // bounds and loop points.
      readonly property real sourceLengthTicks: root.audioClip ? root.audioClip.sourceLengthTicks : 0

      function snappedContentTicks(ticks: real, startTicks: real): real {
        const bounded = Math.max(0, Math.min(ticks, rangeSelectionMouseArea.sourceLengthTicks));
        const snapped = root.shouldSnap ? root.snapGrid.snapWithStartTicks(bounded, startTicks) : bounded;
        return Math.max(0, Math.min(snapped, rangeSelectionMouseArea.sourceLengthTicks));
      }

      acceptedButtons: Qt.LeftButton
      anchors.fill: parent
      enabled: root.audioClip !== null && root.tool.effectiveToolValue === ArrangerTool.Select
      preventStealing: true

      onPressed: mouse => {
        pressX = mouse.x;
        dragStartTick = snappedContentTicks(root.ruler.contentTicksAt(mouse.x), 0);
        dragEndTick = dragStartTick;
        rangeDragActive = true;
        root.currentAction = Arranger.SelectingRange;
      }
      onPositionChanged: mouse => {
        if (!rangeDragActive)
          return;
        dragEndTick = snappedContentTicks(root.ruler.contentTicksAt(mouse.x), dragStartTick);
      }
      onReleased: mouse => {
        rangeDragActive = false;
        root.currentAction = Arranger.None;
        if (Math.abs(mouse.x - pressX) < Qt.styleHints.startDragDistance) {
          root.audioEditor.selectionStartTick = -1;
          root.audioEditor.selectionEndTick = -1;
        } else {
          root.audioEditor.selectionStartTick = Math.min(dragStartTick, dragEndTick);
          root.audioEditor.selectionEndTick = Math.max(dragStartTick, dragEndTick);
        }
      }
      onCanceled: {
        rangeDragActive = false;
        root.currentAction = Arranger.None;
      }
    }

    AudioClipWaveformCanvas {
      id: waveformCanvas

      audioClip: root.audioClip
      displayMode: AudioClipWaveformCanvas.UnwoundContent
      height: contentItem.height
      outlineColor: Qt.rgba (root.waveformInk.r, root.waveformInk.g, root.waveformInk.b, 200 / 255)
      tempoMap: root.tempoMap
      waveformColor: Qt.rgba (root.waveformInk.r, root.waveformInk.g, root.waveformInk.b, 80 / 255)
      width: root.sourceWidth
      x: root.clipX
      y: 0
    }

    Connections {
      function onMapChanged() {
        functionRangeOverlay.updateRelativeTicks();
        transformEntryOverlay.updateRelativeTicks();
      }

      target: root.audioClip?.contentWarp ?? null
    }

    // Highlights the time range that audio functions apply to, both while
    // dragging and after the range is committed
    Rectangle {
      id: functionRangeOverlay

      readonly property double startTick: rangeSelectionMouseArea.rangeDragActive ? Math.min(rangeSelectionMouseArea.dragStartTick, rangeSelectionMouseArea.dragEndTick) : root.audioEditor.selectionStartTick
      readonly property double endTick: rangeSelectionMouseArea.rangeDragActive ? Math.max(rangeSelectionMouseArea.dragStartTick, rangeSelectionMouseArea.dragEndTick) : root.audioEditor.selectionEndTick
      property double startRelativeTicks: 0
      property double endRelativeTicks: 0

      function updateRelativeTicks() {
        if (functionRangeOverlay.startTick < 0 || functionRangeOverlay.endTick <= functionRangeOverlay.startTick) {
          functionRangeOverlay.startRelativeTicks = 0;
          functionRangeOverlay.endRelativeTicks = 0;
          return;
        }
        const warp = root.audioClip ? root.audioClip.contentWarp : null;
        functionRangeOverlay.startRelativeTicks = warp ? warp.contentToTimelineTicksRelative(functionRangeOverlay.startTick) : functionRangeOverlay.startTick;
        functionRangeOverlay.endRelativeTicks = warp ? warp.contentToTimelineTicksRelative(functionRangeOverlay.endTick) : functionRangeOverlay.endTick;
      }

      border.color: palette.accent
      color: Qt.alpha(palette.accent, 0.12)
      height: parent.height
      visible: startTick >= 0 && endTick > startTick
      width: (endRelativeTicks - startRelativeTicks) * root.ruler.pxPerTick
      x: root.clipX + startRelativeTicks * root.ruler.pxPerTick
      y: 0

      Component.onCompleted: functionRangeOverlay.updateRelativeTicks()
      onEndTickChanged: functionRangeOverlay.updateRelativeTicks()
      onStartTickChanged: functionRangeOverlay.updateRelativeTicks()
    }

    // Highlights the content range of the transform entry selected in the
    // stack panel, in the entry's kind color. Dimmed when the entry is
    // disabled. Hidden when no entry is selected.
    Rectangle {
      id: transformEntryOverlay

      readonly property var selectedEntry: root.selectedTransformEntryIndex >= 0 && root.audioClip && root.selectedTransformEntryIndex < root.audioClip.audioTransformEntries.length ? root.audioClip.audioTransformEntries[root.selectedTransformEntryIndex] : null
      readonly property double startTick: selectedEntry ? selectedEntry.startTicks : 0
      readonly property double endTick: selectedEntry ? selectedEntry.endTicks : 0
      property double startRelativeTicks: 0
      property double endRelativeTicks: 0

      function updateRelativeTicks() {
        const warp = root.audioClip ? root.audioClip.contentWarp : null;
        transformEntryOverlay.startRelativeTicks = warp ? warp.contentToTimelineTicksRelative(transformEntryOverlay.startTick) : transformEntryOverlay.startTick;
        transformEntryOverlay.endRelativeTicks = warp ? warp.contentToTimelineTicksRelative(transformEntryOverlay.endTick) : transformEntryOverlay.endTick;
      }

      border.color: selectedEntry ? AudioTransformKindColors.kindColor (selectedEntry.kindId) : "transparent"
      color: Qt.alpha (border.color, 0.15)
      height: parent.height
      opacity: selectedEntry && selectedEntry.enabled ? 1 : ZrythmTheme.disabledOpacityFactor
      visible: endTick > startTick
      width: (endRelativeTicks - startRelativeTicks) * root.ruler.pxPerTick
      x: root.clipX + startRelativeTicks * root.ruler.pxPerTick
      y: 0

      Component.onCompleted: transformEntryOverlay.updateRelativeTicks()
      onEndTickChanged: transformEntryOverlay.updateRelativeTicks()
      onStartTickChanged: transformEntryOverlay.updateRelativeTicks()
    }

    FadeOverlayControl {
      curveOptsObj: root.audioClip ? root.audioClip.fadeRange.fadeInCurveOpts : null
      curvinessAction: Arranger.ResizingUpFadeIn
      fadePx: root.fadeInPx
      fadeType: FadeOverlayCanvas.FadeIn
      lengthAction: Arranger.ResizingLFade
      lengthObj: root.audioClip ? root.audioClip.fadeRange.fadeInLength : null
      x: root.clipX
      y: 0
    }

    FadeOverlayControl {
      curveOptsObj: root.audioClip ? root.audioClip.fadeRange.fadeOutCurveOpts : null
      curvinessAction: Arranger.ResizingUpFadeOut
      fadePx: root.fadeOutPx
      fadeType: FadeOverlayCanvas.FadeOut
      lengthAction: Arranger.ResizingRFade
      lengthObj: root.audioClip ? root.audioClip.fadeRange.fadeOutLength : null
      x: root.clipX + root.clipWidth - root.fadeOutPx
      y: 0
    }

    // Gain line (TODO: make it operational)
    Item {
      id: gainLine

      readonly property real gainY: root.audioClip ? (1.0 - root.audioClip.gain / 2.0) * height : 0

      height: parent.height
      visible: root.audioClip != null
      width: root.clipWidth
      x: root.clipX
      y: 0

      Rectangle {
        color: palette.accent
        height: 2
        width: parent.width
        y: gainLine.gainY

        Label {
          color: palette.text
          font.pixelSize: 10
          text: (20 * Math.log10(root.audioClip ? root.audioClip.gain : 1.0)).toFixed(1) + " dB"
          y: -height - 2
        }
      }
    }
  }

  component FadeOverlayControl: Item {
    id: fadeOverlayControl

    required property CurveOptions curveOptsObj
    required property int curvinessAction
    required property real fadePx
    required property int fadeType
    required property int lengthAction
    required property Position lengthObj
    // The edge of the clip the fade is at, as the fade operations name it
    readonly property int fadeDirection: fadeType === FadeOverlayCanvas.FadeIn ? ArrangerObjectController.FromStart : ArrangerObjectController.FromEnd

    height: contentItem.height
    width: Math.max(fadePx, 20)

    FadeOverlayCanvas {
      audioClip: root.audioClip
      curveColor: contentItem.fadeCurveColor
      fadeType: fadeOverlayControl.fadeType
      height: parent.height
      hovered: curvinessMouseArea.containsMouse || curvinessMouseArea.pressed || lengthMouseArea.containsMouse || lengthMouseArea.pressed
      overlayColor: contentItem.fadeOverlayColor
      pxPerTick: root.ruler.pxPerTick
      visible: fadeOverlayControl.fadePx > 0
      width: fadeOverlayControl.fadePx
      x: 0
      y: 0

      MouseArea {
        id: curvinessMouseArea

        property real startCurviness: 0
        property real startY: 0

        acceptedButtons: Qt.LeftButton
        height: parent.height / 2
        hoverEnabled: true
        preventStealing: true
        visible: fadeOverlayControl.fadePx > 0
        width: parent.width
        z: 1

        onEntered: () => {
          if (fadeOverlayControl.fadeType === FadeOverlayCanvas.FadeIn)
            CursorManager.setFadeInCursor();
          else
            CursorManager.setFadeOutCursor();
        }
        onExited: () => {
          if (!curvinessMouseArea.pressed)
            CursorManager.unsetCursor();
        }
        onPositionChanged: mouse => {
          if (!pressed)
            return;
          mouse.accepted = true;
          const dy = startY - mouse.y;
          fadeOverlayControl.curveOptsObj.curviness = Math.max(-1.0, Math.min(1.0, startCurviness + dy * 0.008));
        }
        onPressed: mouse => {
          mouse.accepted = true;
          startY = mouse.y;
          root.currentAction = fadeOverlayControl.curvinessAction;
          startCurviness = fadeOverlayControl.curveOptsObj.curviness;
        }
        onReleased: mouse => {
          mouse.accepted = true;
          const opts = fadeOverlayControl.curveOptsObj;
          const finalVal = opts.curviness;
          const algorithm = opts.algorithm;
          // Restore the pre-drag curviness so the edit starts from it
          opts.curviness = startCurviness;
          root.arrangerObjectController.setFadeCurve(root.audioClip, fadeOverlayControl.fadeDirection, algorithm, finalVal);
          root.currentAction = Arranger.None;
          CursorManager.unsetCursor();
        }
      }
    }

    Item {
      id: lengthHandle

      height: 12
      width: parent.width
      z: 2

      MouseArea {
        id: lengthMouseArea

        property real startContentX: 0
        property real startFadeTicks: 0

        acceptedButtons: Qt.LeftButton
        anchors.fill: parent
        cursorShape: Qt.SizeHorCursor
        enabled: fadeOverlayControl.lengthObj != null
        hoverEnabled: true
        preventStealing: true

        onPositionChanged: mouse => {
          if (!pressed)
            return;
          mouse.accepted = true;
          const currentContentX = lengthMouseArea.mapToItem(contentItem, mouse.x, 0).x;
          const dx = currentContentX - startContentX;
          const direction = fadeOverlayControl.fadeType === FadeOverlayCanvas.FadeIn ? 1 : -1;
          fadeOverlayControl.lengthObj.ticks = Math.max(0, startFadeTicks + direction * dx / root.ruler.pxPerTick);
        }
        onPressed: mouse => {
          mouse.accepted = true;
          startContentX = lengthMouseArea.mapToItem(contentItem, mouse.x, 0).x;
          root.currentAction = fadeOverlayControl.lengthAction;
          startFadeTicks = fadeOverlayControl.lengthObj.ticks;
        }
        onReleased: mouse => {
          mouse.accepted = true;
          const finalVal = fadeOverlayControl.lengthObj.ticks;
          // Restore the pre-drag length so the edit starts from it
          fadeOverlayControl.lengthObj.ticks = startFadeTicks;
          root.arrangerObjectController.resizeFade(root.audioClip, fadeOverlayControl.fadeDirection, finalVal - startFadeTicks);
          root.currentAction = Arranger.None;
        }
      }
    }
  }
}
