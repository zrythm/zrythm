<!---
SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
SPDX-License-Identifier: FSFAP
-->

# Visual testing

A visual test renders a control and checks the pixels it draws. The visual
tests are QML tests in
[`tests/unit/frontends/gui/qml/`](../../tests/unit/frontends/gui/qml/) and
run with the other QML tests. They guard the style templates against a
change that makes a control draw nothing, or draw differently from its
golden image in the dark theme or in the light theme.

## Kinds of checks

A visual test makes two kinds of checks on a captured image.

- A **paint contract** computes a value from the capture and compares it
  with what the control must draw. One example is the share of the pixels
  that differ from the background of the window. A paint contract stores
  no file.
- A **golden image** is the captured image of a control at rest. It is
  committed in the repository, and the test compares a new capture with
  it pixel by pixel.

## Parts

```mermaid
flowchart LR
    TEST["tst_&lt;Name&gt;Visual.qml"]
    BASE["VisualTestCase<br/>verifyPainted, verifyGolden, writeGolden"]
    UTILS["TestUtils<br/>paintedShare, compareWithGolden, writeGolden"]
    CAP["capture_item<br/>waits for the active window, renders it and keeps the pixels under the item"]
    GOLDEN["goldens/&lt;name&gt;.png"]

    TEST -->|"calls"| BASE
    BASE -->|"calls"| UTILS
    UTILS -->|"captures"| CAP
    CAP -->|"pixels"| UTILS
    UTILS -->|"compares with"| GOLDEN
    UTILS -->|"writes with ZRYTHM_UPDATE_GOLDENS=1"| GOLDEN
```

- `VisualTestCase` is the root of a visual test.
  `verifyPainted(item, minShare)` fails when less than `minShare` of the
  pixels of an item differ from the background of the window.
  `verifyGolden(item, name)` fails when the pixels of an item differ from
  the golden image `name`. `writeGolden(item, name)` writes the golden
  image, and it fails when `TestUtils.goldenUpdatesEnabled` is false. Each
  helper makes one verification, so `expectFail()` before a call of a
  helper marks a failure of the helper as expected.
- `TestUtils` is the C++ side of the helpers. It is a singleton of the
  module `QmlTests`, declared in
  [`test_utils.h`](../../tests/unit/frontends/gui/qml/test_utils.h). A test
  file that calls `TestUtils` imports `QmlTests`. The capture code is in
  [`tests/helpers/`](../../tests/helpers/):
  `visual_capture.h` captures an item, compares it with a golden image and
  saves images to files, `visual_comparison.h` measures pixels, and
  `golden_image.h` encodes an image in the golden image format and extracts
  the compressed image data of a golden image file.
- `VisualTestWindow` hosts one control. It is 800x600 and its background
  is `#FF00FF`. No color of the themes equals that color, so a pixel with
  the background color was not painted by the control. Its `probe` is an
  item without a visual. A test moves the probe to the rectangle that it
  measures, in window coordinates, for example to the rectangle of an open
  popup.

A capture renders the whole window and keeps the pixels under the item, at
the place of the item in the window. A part of the item must lie inside the
window. The window of the item must be shown, and the capture waits until it
is the active window: with the offscreen platform plugin, a shown window
that is not a tooltip becomes the active window through an event that the
event loop processes. The capture has the device pixel ratio of the frame of
the window; with the offscreen platform plugin the ratio is 1 unless the
environment sets `QT_SCALE_FACTOR`. The Qt Quick software renderer renders a
capture in the call, so a test does not wait for a frame.

## Rules

- Host the control in a `VisualTestWindow`. The tests run with the
  offscreen platform plugin and the Qt Quick software renderer.
- A capture needs the window of the item to be the active window. The
  capture waits for the activation and fails when the window is not shown
  or does not become the active window.
- Read only properties of the stock control and pixels. Do not read
  `background`, `contentItem` or `handle` of a style template.
- Put pixel checks in `tst_<Name>Visual.qml`. The style templates share
  one table-driven file, `tst_StyleTemplatesVisual.qml`. A test of the
  behavior of a component stays in `tst_<Component>.qml`.
- A visual test declares `pragma ComponentBehavior: Bound`, because its
  `Component` objects read ids of the test, such as `root.green`.
- The tests use the dark theme with the default accent of the
  application, `ZrythmTheme.accentToken` set to `"zrythm-orange"`. A
  test that needs the light theme sets `ZrythmTheme.darkMode` to
  `false`; the theme derives the accent color of the mode. A test that
  changes the theme restores `darkMode` and `accentToken` in
  `cleanup()`.
- The software renderer does not draw shader effects, such as the layer
  effect of an item. A control that draws a required part of itself with a
  shader effect fails its paint contract in the visual tests.
- Paint contracts run on every system. Golden images are compared and
  written on GNU/Linux only: Zrythm bundles its font, but each Qt build
  rasterizes the glyphs with the font engine of its system (FreeType on
  GNU/Linux, CoreText on macOS), so the pixels of text differ.
  `verifyGolden` and `writeGolden` skip the test function on the other
  systems.
- On GNU/Linux, the QML tests use only the fonts that Zrythm bundles.
  `qml_test_main.cpp` sets `FONTCONFIG_FILE` to `fonts.conf` next to the
  tests, which lists no font directory.
- A visual test uses `init()` and `cleanup()` as any other test does.
- `TestUtils.goldenRoot` is the directory of the golden images, by default
  `goldens/` in the directory of the tests. A test that writes golden
  images which are not committed sets the directory to a temporary one in
  `init()` and restores it in `cleanup()`.

## Golden images

A golden image is a PNG file under
[`tests/unit/frontends/gui/qml/goldens/`](../../tests/unit/frontends/gui/qml/goldens/).
The name of a golden image is a path relative to that directory, without
the file extension. Each slash in the name starts a subdirectory, for
example `style/Button-resting-dark`.

The golden images of the style templates cover the rows of the paint
contracts in `tst_StyleTemplatesVisual.qml`, each in the dark theme and in
the light theme: `style/<tag>-resting-<theme>` for a control at rest, and
`style/<tag>-open-<theme>` for an open popup. `<tag>` is the tag of the row
in `test_paints_data()` or `test_popup_paints_data()`, and `<theme>` is
`dark` or `light`. The file compares the images in `test_matches_golden`
and writes them in `test_write_golden_images`.

The file format keeps a small change in the image a small change in the
file:

- The image is 8-bit RGB.
- The zlib stream restarts at every row of the image.
- Each row uses the PNG filter that gives the fewest compressed bytes, and
  zlib runs at level 9.

A change in one row changes the bytes of that row and can change the bytes
of the row below it, because a filter can use the row above. The other
rows keep their bytes, so the change in the file is as small as the change
in the image.

A golden image may have at most 480 000 pixels, the number of pixels of an
800x600 image, and it may take at most 512 KB.
A test captures a control or a panel. [`golden_image.h`](../../tests/helpers/golden_image.h)
has the limits and the encoder.

`compareWithGolden` reports a mismatch when the capture differs in more
pixels than the maximum share, where a pixel differs when one color channel
differs by more than the channel tolerance. Both values are 0, and they are
the constants `kGoldenMaxDifferingShare` and `kGoldenChannelTolerance` in
`visual_comparison.h`. `verifyGolden` fails on a mismatch. When the capture
differs, the helper saves it in the difference directory under the path of
the golden image. The difference directory is `zrythm-visual-tests` in the
temporary directory of the user, and the message names the path.

To write or to regenerate golden images, run the tests with
`ZRYTHM_UPDATE_GOLDENS=1`. `TestUtils.writeGolden` writes nothing while
`TestUtils.goldenUpdatesEnabled` is false. A test that writes golden images
which are not committed, such as a test of the helpers, sets the property
to `true` in `init()` and restores it in `cleanup()`. A test function that
writes golden images skips when the variable is not 1:

```qml
function test_write_golden_images() {
  if (!TestUtils.goldenUpdatesEnabled)
    skip("Set ZRYTHM_UPDATE_GOLDENS=1 to write the golden images");

  writeGolden(button, "style/Button-resting-dark");
}
```

A run that writes golden images also runs the comparisons of the test file
against the images on disk. The rows that fail in that run are the images
that the run changes.
