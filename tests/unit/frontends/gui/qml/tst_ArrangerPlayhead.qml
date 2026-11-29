// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtTest
import Zrythm
import ZrythmStyle

TestCase {
  id: test

  name: "ArrangerPlayhead"
  height: 300
  visible: true
  when: windowShown
  width: 400

  ArrangerPlayhead {
    id: playhead

    height: 200
    pxPerTick: 10
    recordingActive: false
    ticks: 100
  }

  // The component declares the line first, then the glow
  readonly property Rectangle line: playhead.children[0] as Rectangle
  readonly property Rectangle glow: playhead.children[1] as Rectangle

  function init(): void {
    playhead.height = 200;
    playhead.pxPerTick = 10;
    playhead.recordingActive = false;
    playhead.ticks = 100;
  }

  function test_lineIsCenteredOnThePlayheadPosition(): void {
    compare(test.line.width, 2);
    compare(playhead.x, 999);
    playhead.ticks = 0;
    compare(playhead.x, -1);
    playhead.pxPerTick = 20;
    playhead.ticks = 10;
    compare(playhead.x, 199);
  }

  function test_lineSpansTheHeightSetByTheParent(): void {
    compare(test.line.height, 200);
    playhead.height = 300;
    compare(test.line.height, 300);
  }

  function test_lineSitsAboveTheArrangerObjects(): void {
    compare(playhead.z, 1000);
  }

  function test_lineTakesTheRecordColorWhileRecording(): void {
    verify(Qt.colorEqual(test.line.color, test.palette.accent), "accent color at rest: " + test.line.color);
    playhead.recordingActive = true;
    verify(Qt.colorEqual(test.line.color, ZrythmTheme.recordColor), "record color while recording: " + test.line.color);
    playhead.recordingActive = false;
    verify(Qt.colorEqual(test.line.color, test.palette.accent), "accent color after recording: " + test.line.color);
  }

  function test_glowFallsOffOverSixPixelsPerSide(): void {
    compare(test.glow.width, 14);
    compare(test.glow.x, -6);
    compare(test.glow.height, test.line.height);
    compare(test.glow.z, test.line.z - 1);
    const stops = test.glow.gradient.stops;
    compare(stops.length, 3);
    compare(stops[0].position, 0);
    compare(stops[1].position, 0.5);
    compare(stops[2].position, 1);
    compare(stops[0].color.a, 0);
    compare(stops[2].color.a, 0);
    verify(Qt.colorEqual(stops[1].color, Qt.alpha(test.line.color, 0.2)), "middle stop: " + stops[1].color);
  }
}
