// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQml.Models
import Qt.labs.synchronizer
import Zrythm
import ZrythmStyle

SplitView {
  id: root

  required property PlaybackCacheActivityAggregator cacheActivityAggregator
  required property FileDialog importFileDialog
  readonly property Project project: session.project
  readonly property int rulerHeight: 24
  required property ProjectSession session
  readonly property int tempoMapLaneHeight: 24
  readonly property int tempoMapLaneSpacing: 1
  required property TrackSelectionModel trackSelectionModel

  // Height of the area under the last track of the unpinned track list,
  // where dropped files and plugins are imported as new tracks.
  readonly property real tracklistDropAreaHeight: 120

  // The maximum scroll position of the unpinned track list and of the
  // timeline.
  readonly property real unpinnedMaxScrollY: Math.max(
    root.unpinnedTracksHeight + root.tracklistDropAreaHeight - unpinnedTracklist.height, 0)

  // Sum of the heights of the tracks shown by the unpinned track list and by
  // the timeline. The sum is the height of a column with one item per track;
  // Qt updates that height after each completed change to the tracks. The
  // contentHeight of a ListView estimates the delegates it has not created
  // and changes while the list is scrolled.
  readonly property real unpinnedTracksHeight: unpinnedTrackHeightsColumn.implicitHeight

  readonly property TrackCollectionController trackCollectionController: root.session.trackCollectionController

  orientation: Qt.Horizontal

  // The views show the stored scroll position when they are created, so the
  // tracks are measured before the first frame.
  Component.onCompleted: unpinnedTrackHeightsColumn.ensurePolished()

  // Limits the scroll position of the timeline to the scroll range of the
  // track list and of the timeline.
  Binding {
    property: "maxScrollY"
    restoreMode: Binding.RestoreValue
    target: root.session.uiState.timeline
    value: root.unpinnedMaxScrollY
  }

  Connections {
    function onTracksMoved(rows) {
      // Re-select moved tracks at their new rows. Their selection is lost
      // because moves are implemented as remove + reinsert, which invalidates
      // the persistent indices of the removed rows. Selections of tracks
      // that were not moved survive via QPersistentModelIndex row updates.
      for (const row of rows)
        root.trackSelectionModel.select(root.project.tracklist.collection.index(row, 0), ItemSelectionModel.Select);
    }

    target: root.project.tracklist.collection
  }

  ColumnLayout {
    id: leftPane

    SplitView.minimumWidth: 120
    SplitView.preferredWidth: 200
    spacing: 1

    TracklistHeader {
      id: tracklistHeader

      Layout.fillWidth: true
      Layout.maximumHeight: root.rulerHeight
      Layout.minimumHeight: root.rulerHeight
      importFileDialog: root.importFileDialog
      trackCollectionController: root.session.trackCollectionController
      tracklist: root.project.tracklist
    }

    Loader {
      id: tempoMapLegendLoader

      Layout.fillWidth: true
      Layout.preferredHeight: active ? (item as TempoMapLegend).implicitHeight : 0
      active: tracklistHeader.tempoMapVisible
      clip: true

      Behavior on Layout.preferredHeight {
        animation: ZrythmTheme.propertyAnimation
      }
      sourceComponent: TempoMapLegend {
        id: tempoMapLegend

        labelHeights: root.tempoMapLaneHeight
        spacing: root.tempoMapLaneSpacing
        tempoMap: root.project.tempoMap
      }
    }

    TracklistView {
      id: pinnedTracklist

      Layout.fillWidth: true
      Layout.preferredHeight: contentHeight
      audioEngine: root.project.engine
      parameterController: root.session.parameterController
      pinned: true
      pluginImporter: root.session.pluginImporter
      portObservationManager: root.project.portObservationManager
      trackCollectionController: root.trackCollectionController
      trackSelectionModel: root.trackSelectionModel
      tracklist: root.project.tracklist
    }

    TracklistView {
      id: unpinnedTracklist

      Layout.fillHeight: true
      Layout.fillWidth: true
      audioEngine: root.project.engine
      parameterController: root.session.parameterController
      pinned: false
      pluginImporter: root.session.pluginImporter
      portObservationManager: root.project.portObservationManager
      trackCollectionController: root.trackCollectionController
      trackSelectionModel: root.trackSelectionModel
      tracklist: root.project.tracklist

      footer: TracklistDropArea {
        id: tracklistDropArea

        height: root.tracklistDropAreaHeight
        width: unpinnedTracklist.width

        onFilesDropped: filePaths => {
          root.session.fileImporter.importFiles(filePaths, 0, null);
        }
        onPluginDescriptorDropped: descriptor => {
          root.session.pluginImporter.importPluginToNewTrack(descriptor);
        }
      }

      Synchronizer {
        sourceObject: root.session.uiState.timeline
        sourceProperty: "y"
        targetObject: unpinnedTracklist
        targetProperty: "contentY"
      }
    }

    // Holds one item per track of the unpinned track list, as high as that
    // track. The height of the column is the sum of the track heights.
    Item {
      id: unpinnedTrackHeights

      visible: false

      ColumnLayout {
        id: unpinnedTrackHeightsColumn

        spacing: 0

        Repeater {
          model: unpinnedTracklist.model

          delegate: Item {
            id: trackHeight

            required property Track track

            Layout.preferredHeight: trackHeight.track.fullVisibleHeight
          }
        }
      }
    }
  }

  Loader {
    id: clipLauncherLoader

    SplitView.preferredWidth: tracklistHeader.clipLauncherVisible ? 400 : 0
    active: tracklistHeader.clipLauncherVisible
    visible: active

    sourceComponent: ClipLauncherView {
      clipLauncher: root.project.clipLauncher
      clipPlaybackService: root.project.clipPlaybackService
      fileImporter: root.session.fileImporter
      objectCreator: root.session.arrangerObjectCreator
      rulerHeight: root.rulerHeight
      timeline: root.session.uiState.timeline
      trackCollection: root.project.tracklist.collection
      tracklist: root.project.tracklist
    }
  }

  Loader {
    id: timelineLoader

    SplitView.fillHeight: true
    SplitView.fillWidth: true
    SplitView.minimumWidth: 200
    active: tracklistHeader.timelineVisible
    visible: active

    sourceComponent: ColumnLayout {
      id: timelinePane

      readonly property ArrangerObjectController arrangerObjectController: root.session.arrangerObjectController
      readonly property TimelineArrangerObjectsModel unifiedObjectsModel: root.session.timelineArrangerObjects

      spacing: 1

      Ruler {
        id: timelineRuler

        Layout.fillWidth: true
        Layout.preferredHeight: root.rulerHeight
        playbackCacheCompleteCount: root.cacheActivityAggregator.cacheCompleteCount
        playbackCachePendingCount: root.cacheActivityAggregator.cachePendingCount
        editorSettings: root.session.uiState.timeline
        snapGrid: root.session.uiState.snapGridTimeline
        tempoMap: root.project.tempoMap
        transport: root.project.transport
        transportController: root.session.transportController
      }

      Loader {
        id: tempoMapArrangerLoader

        Layout.fillWidth: true
        Layout.preferredHeight: active ? tempoMapLegendLoader.height : 0
        active: tracklistHeader.tempoMapVisible
        visible: active

        Behavior on Layout.preferredHeight {
          animation: ZrythmTheme.propertyAnimation
        }
        sourceComponent: TempoMapArranger {
          id: tempoMapArranger

          anchors.fill: parent
          arrangerSelectionModel: timelineArrangerSelectionModel
          clipEditor: root.session.uiState.clipEditor
          editorSettings: root.session.uiState.timeline
          laneHeight: root.tempoMapLaneHeight
          laneSpacing: root.tempoMapLaneSpacing
          gestureController: root.session.gestureController
          objectCreator: root.session.arrangerObjectCreator
          ruler: timelineRuler
          arrangerObjectController: timelinePane.arrangerObjectController
          snapGrid: root.session.uiState.snapGridTimeline
          tempoMap: root.project.tempoMap
          tempoObjectManager: root.project.tempoObjectManager
          tool: root.session.uiState.tool
          transport: root.project.transport
          transportController: root.session.transportController
          undoStack: root.session.undoStack
          unifiedObjectsModel: timelinePane.unifiedObjectsModel
        }
      }

      Timeline {
        id: pinnedTimelineArranger

        Layout.fillWidth: true
        Layout.maximumHeight: pinnedTracklist.height
        Layout.minimumHeight: pinnedTracklist.height
        arrangerSelectionModel: timelineArrangerSelectionModel
        clipEditor: root.session.uiState.clipEditor
        fileImporter: root.session.fileImporter
        gestureController: root.session.gestureController
        objectCreator: root.session.arrangerObjectCreator
        pinned: true
        pluginImporter: root.session.pluginImporter
        ruler: timelineRuler
        arrangerObjectController: timelinePane.arrangerObjectController
        snapGrid: root.session.uiState.snapGridTimeline
        tempoMap: root.project.tempoMap
        timeline: root.session.uiState.timeline
        tool: root.session.uiState.tool
        tracklist: root.project.tracklist
        trackSelectionModel: root.trackSelectionModel
        transport: root.project.transport
        transportController: root.session.transportController
        undoStack: root.session.undoStack
        unifiedObjectsModel: timelinePane.unifiedObjectsModel
      }

      ItemSelectionModel {
        id: timelineArrangerSelectionModel

        function getObjectFromUnifiedIndex(unifiedIndex: var): ArrangerObject {
          const sourceIndex = unifiedObjectsModel.mapToSource(unifiedIndex);
          return sourceIndex.data(ArrangerObjectListModel.ArrangerObjectPtrRole);
        }

        model: unifiedObjectsModel

        onCurrentChanged: (current, previous) => {
          if (current) {
            const arrangerObject = getObjectFromUnifiedIndex(current);
            if (ArrangerObjectHelper.isClip(arrangerObject)) {
              root.session.uiState.clipEditor.setClip(arrangerObject, root.project.tracklist.getTrackForTimelineObject(arrangerObject));
            }
          }
        }
        onSelectionChanged: (selected, deselected) => {
          if (deselected.length > 0) {
            deselected.forEach(deselectedRange => {
              const arrangerObject = getObjectFromUnifiedIndex(deselectedRange.topLeft);
              if (ArrangerObjectHelper.isClip(arrangerObject)) {
                root.session.uiState.clipEditor.unsetClip();
              }
            });
          }
        }
      }

      SelectionFeed {
        model: timelineArrangerSelectionModel
        scope: Operations.SelectionScope.Timeline
        source: root.session.selectionSource
      }

      Timeline {
        id: unpinnedTimelineArranger

        Layout.fillHeight: true
        Layout.fillWidth: true
        arrangerSelectionModel: timelineArrangerSelectionModel
        clipEditor: root.session.uiState.clipEditor
        fileImporter: root.session.fileImporter
        gestureController: root.session.gestureController
        objectCreator: root.session.arrangerObjectCreator
        pinned: false
        pluginImporter: root.session.pluginImporter
        ruler: timelineRuler
        arrangerObjectController: timelinePane.arrangerObjectController
        snapGrid: root.session.uiState.snapGridTimeline
        tempoMap: root.project.tempoMap
        timeline: root.session.uiState.timeline
        tool: root.session.uiState.tool
        tracklist: root.project.tracklist
        trackSelectionModel: root.trackSelectionModel
        transport: root.project.transport
        transportController: root.session.transportController
        undoStack: root.session.undoStack
        unifiedObjectsModel: timelinePane.unifiedObjectsModel

        // The scroll range of the timeline ends where the scroll range of the
        // track list ends.
        arrangerContentHeight: root.unpinnedMaxScrollY + unpinnedTimelineArranger.height
      }

      TimelineMinimap {
        id: timelineMinimap

        Layout.fillWidth: true
        Layout.preferredHeight: 32
        editorSettings: root.session.uiState.timeline
        ruler: timelineRuler
        scrollViewWidth: unpinnedTimelineArranger.scrollViewWidth
        tracklist: root.project.tracklist
      }
    }
  }
}
