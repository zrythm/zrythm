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
The capture tool in [`tests/capture/`](../../tests/capture/) does the
same for the figures of the manual: it runs the real application for each
figure and compares the image of the figure with its golden image. It also
writes the image of the figure in the manual, which has no golden image.
See [Figures of the manual](#figures-of-the-manual).

## Kinds of checks

A visual test makes two kinds of checks on a captured image.

- A **paint contract** computes a value from the capture and compares it
  with what the control must draw. One example is the share of the pixels
  that the control painted. A pixel is painted when its alpha channel is
  above 0. A paint contract stores no file.
- A **golden image** is the captured image of a control at rest. It is
  committed in the repository, and the test compares a new capture with
  it pixel by pixel.

## Parts

```mermaid
flowchart LR
    TEST["tst_&lt;Name&gt;Visual.qml"]
    BASE["VisualTestCase<br/>verifyPainted, verifyGolden, writeGolden"]
    UTILS["TestUtils<br/>paintedShare, compareWithGolden, writeGolden"]
    CAP["capture_item<br/>waits for the active window, takes the frame of the window and keeps the pixels under the item"]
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
  pixels of an item are painted, that is, have an alpha channel above 0.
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
- `VisualTestWindow` hosts one control. It is 800x600 and its color is
  transparent. Its `probe` is an item without a visual. A test moves the
  probe to the rectangle that it measures, in window coordinates, for
  example to the rectangle of an open popup.

A capture takes the frame of the window with `QQuickWindow::grabWindow()`
and keeps the pixels under the item, at the place of the item in the
window. The Qt Quick software renderer renders the frame in the call, so a
test does not wait for a frame. The window has the color `transparent`,
which gives it an alpha channel, so a pixel that no item paints has an
alpha channel of 0. The capture fails when the color of the window is not
fully transparent or its frame has no alpha channel. The popups of the tests
are items of the window (the default `popupType`), so a capture includes an
open popup. A part of the item must lie inside the window. The window of the
item must be shown, and the capture waits until it is the active window:
with the offscreen platform plugin, a shown window that is not a tooltip
becomes the active window through an event that the event loop processes.
The capture has the device pixel ratio of the frame of the window; with
the offscreen platform plugin the ratio is 1 unless the environment sets
`QT_SCALE_FACTOR`.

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

- The image is 8-bit RGBA. Pixels that no item paints are transparent.
- The zlib stream restarts at every row of the image.
- Each row uses the PNG filter that gives the fewest compressed bytes, and
  zlib runs at level 9.

A change in one row changes the bytes of that row and can change the bytes
of the row below it, because a filter can use the row above. The other
rows keep their bytes, so the change in the file is as small as the change
in the image.

A golden image of a QML test may have at most 480 000 pixels, the number of
pixels of an 800x600 image, and it may take at most 512 KB. The golden
images of the figures of the manual have other limits, see
[The run of a figure](#the-run-of-a-figure).
A test captures a control or a panel. [`golden_image.h`](../../tests/helpers/golden_image.h)
has the limits and the encoder.

`compareWithGolden` reports a mismatch when the capture differs in more
pixels than the maximum share, where a pixel differs when one channel (red,
green, blue or alpha) differs by more than the channel tolerance. Both
values are 0, and they are the constants `kGoldenMaxDifferingShare` and
`kGoldenChannelTolerance` in `visual_comparison.h`. `verifyGolden` fails on
a mismatch. When the capture differs, the helper saves it in the difference
directory under the path of the golden image. The difference directory is
`zrythm-visual-tests` in the temporary directory of the user, and the
message names the path.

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

## Figures of the manual

The figures of the user manual are images of the real application. The
capture tool makes them and guards them. For each figure it starts the
real application in a child process of its own, puts the project in the
state of the figure, takes the image of the project window, and compares
a reduced copy of the image with the golden image of the figure. The
image in the manual is the capture at full size. A build of the manual
makes it with the tool, and it is not stored in git. The tool is the
executable `zrythm-capture`. The CMake option `ZRYTHM_CAPTURE_TOOL`
builds it, and the default preset sets the option with the tests.

```mermaid
flowchart LR
    DEF["figures/&lt;name&gt;.json<br/>and &lt;name&gt;.js"]
    PARENT["zrythm-capture<br/>one child process per figure"]
    CHILD["ZrythmApplication<br/>--dummy --new-project"]
    IMG["the image of the figure"]
    GOLDEN["goldens/&lt;name&gt;.png"]
    MANUAL["&lt;build&gt;/doc/user/_static/img/&lt;manual&gt;"]

    DEF -->|"names the state"| PARENT
    PARENT -->|"starts"| CHILD
    CHILD -->|"writes"| IMG
    IMG -->|"reduced by 2 and compared with"| GOLDEN
    IMG -->|"reduced by 2 and written with --update-goldens"| GOLDEN
    IMG -->|"at full size, written with --update-manual"| MANUAL
```

### A figure

A figure is one definition file,
`tests/capture/figures/<name>.json`, and, when the figure needs a project
state, one script `<name>.js` next to it. `<name>` is the path of the file
below `figures/`, for example `interface/toolbar`. The definition holds:

- `title`: the text that `--list` prints.
- `manual`: the file name of the image of the figure in
  `doc/user/_static/img/`. A figure without the key has no image in the
  manual.
- `window`: the size of the project window, `width` and `height` in
  pixels, at most 3840x2160 pixels in total. The default is 1280x720.
- `settings`: the values of properties of `AppSettings` that the
  application reads at its start, for example `"themeMode": "Light"`. The
  application starts with the default settings and these values, in a user
  data directory of its own.
- `properties`: the values of properties of the items of the project
  window, by object name, for example
  `"dspLoadIndicator": { "fixedLoad": 35 }`. They are written once the
  window exists, before the script and the steps. A property that a
  binding sets keeps the written value until something sets it again.
  An object name that no item has is an error.
- `script`: the name of the script file that puts the project in its
  state, relative to the directory of the definition, for example
  `"menu-edit.js"`. The file must exist, or the definition is refused. The
  script runs through the operation `app.run_script`, so it uses the
  surface of the scripting frontend, and it ends before the first step
  runs.
- `steps`: the actions on the project window, in their order. `click`,
  `doubleClick`, `rightClick`, `press`, `move` and `release` take a
  position `[x, y]` in window coordinates; `drag` takes a start and an end
  position and presses, moves and releases; `holdDrag` takes the same two
  positions and keeps the button pressed at the end while the image is
  taken (the drag is cancelled after that), so it must be the last step;
  `key` takes a key sequence such as `"Ctrl+S"`; `wait` takes a time in
  milliseconds, at most 60000; `notify` takes a message for the
  notification center, with its `severity` (`info`, `success`, `warning`
  or `error`), its `title`, and its optional `detail`, `tag` and `count`
  (a whole number from 1 to 99); `waitFor` takes an `item`
  (an object name), a `property` and a number `atLeast`, and waits until
  the property holds at least that number on every item with the object
  name. The pointer of the screen stands at the position of the last
  action. The window shows a new frame after each action that is not a
  wait or a waitFor.
- `settle`: the time in milliseconds before the image is taken, at most
  60000. A figure with an animation needs a time longer than the
  animation. A held drag uses this time between its last move and its
  image.
- `pointer`: a position in window coordinates. The image draws a pointer
  arrow with its tip there. The position lies inside the image.
- `grab`: the part of the window that the image holds, `x`, `y`, `width`
  and `height` in window coordinates. Without it the image holds the whole
  window.
- `band`: the height in pixels of a band that the image appends below the
  part of the window that it holds, a whole number from 0 to 1000. The band
  has the color of the top left pixel of that part. The default is 0.
  Callouts and the pointer may lie in the band.
- `zoom`: the factor by which the image is enlarged, a whole number from
  1 to 8. The default is 1. The image, including the band, may have at
  most 3840x2160 pixels, so a zoom is possible only for a part of the
  window that is small enough.
- `callouts`: the numbers that the image draws, each with a `number` from
  1 to 99 and a position `at` in window coordinates, for example
  `{ "number": 1, "at": [640, 30] }`. Every number is used once, and every
  position lies inside the image.
- `tolerance`: the difference from the golden image that still counts as
  equal: `channel` is the largest difference of one channel (red, green,
  blue or alpha), and `share` is the largest share of pixels that may
  differ by more than that. The defaults are 4 and 0.0001. The images of
  the figures are opaque, so their alpha channel is always 255.

The image also holds the windows that lie over the project window, for
example an open menu or a dialog, at their place on the screen.

### The run of a figure

The child process sets the environment so that a capture has the same
pixels on every system: the xcb platform, a scale factor of 1, a font DPI
of 96, gray antialiasing of the text of Qt Quick
(`QSG_DISTANCEFIELD_ANTIALIASING=gray`, so the edges of the glyphs have
no color fringes), the locale `C.UTF-8`, the font configuration
`fonts.conf` of the tool (no font directory, so only the bundled fonts;
no hinting, so the letters of a text have the same distances in every
run), and a home directory and XDG directories of its own below a
temporary state directory. It starts the application with `--dummy` and
`--new-project`,
skips the plugin scan, waits for the project window, sets its size, writes
the properties, runs the script and the steps, waits for the settle time,
waits until no asynchronous loader of the interface creates an item, and
takes the image of the window with `QQuickWindow::grabWindow()`. The caret
of a text input does not blink: the tool sets the cursor flash time to 0,
so a focused text input shows its caret. No tooltip is open: the tool
closes every tooltip before the settle time and before the image is
taken.

The parent process compares the image with the golden image
`tests/capture/goldens/<name>.png`: it reduces the image by 2, and the
golden image has the golden image format with a limit of 3840x2160 pixels
and 4 MiB. With `--update-manual` it also writes the image at full size
as the image of the figure in the manual,
`<manual-dir>/<manual>`, when the figure passed and that file is missing
or different. A figure that differs from its golden image does not
change the manual. The
default manual directory is `doc/user/_static/img` in the build tree. The
image in the manual has no golden image. The parent process prints
`PASS`, `FAIL` or `UPDATED` for each figure, with the last lines of the
log of a failed child process, and it exits with status 1 when a figure
failed.

### Running the tool

The tool needs an X server. On a machine with a desktop it shows the
project window on the display. Under Xvfb the screen must be at least as
large as the largest window of a figure:

```bash
source conanbuild/Debug/generators/conanrun.sh
xvfb-run -a -s "-screen 0 1600x1000x24" ./conanbuild/Debug/products/bin/zrythm-capture
```

`--only a,b` runs the named figures, `--list` prints the names and the
titles, and `--captures-dir <directory>` keeps the image and the log of
each run. `--update-goldens` writes the golden images that are missing or
different, and `--update-manual` writes the images in the manual at full
size, the ones that are missing or different.

The script `tests/capture/capture_manual_figures.sh BUILD_DIR MANUAL_DIR`
runs the tool under Xvfb with a screen of 1600x1000, with `--update-manual`
and the manual directory. The CMake target `manual_figures` runs that
script with the build directory and the image directory of the manual in
the build tree, and the format targets of the manual depend on it while
the option `ZRYTHM_MANUAL_FIGURES` is ON. The target captures the figures
again when the tool, a figure definition, a figure script, `fonts.conf` or
a golden image changes, or when an image is missing. A figure whose image
name changes writes its new image; the image with the old name stays in
the directory. The CI job `update-manual:next` sets
`ZRYTHM_MANUAL_FIGURES` to `ON`, so its build of the manual runs the script
before it builds the manual.

Make the golden images under Xvfb with the software renderer of Mesa, as
the CI job does. A GPU draws text and edges differently from the software
renderer.

### Rules

- A figure shows a state that is stable while the image is taken: every
  value in the part of the window that the image holds is at rest or is
  held at a fixed point. A figure that shows a playing transport, a
  blinking label or a toast on its way out is captured at a fixed point.
  A state that an animation reaches needs a settle time longer than the
  animation.
- An asynchronous loader of the interface has created its item when the
  image is taken. After the settle time, the tool waits until no loader
  creates an item. When a loader created an item after the settle time,
  the settle time runs again, so that the animations of the item end. A
  loader that creates an item for more than 10 seconds fails the figure.
- A control that shows a measured value takes a fixed value through
  `properties`.
- A control that blinks is captured at a fixed point of its cycle: a
  `waitFor` step waits until the property that the blink drives is at
  least a value near its top.
- No tooltip opens during a run. A tooltip opens when the pointer rests
  on a control that has one for its delay: 700 ms, or 500 ms on the tab
  of a dock panel. The pointer rests on the control of the last step
  until the image is taken, so the tool closes every tooltip before the
  settle time and before the image is taken. A tooltip covers parts of
  the window, so a figure cannot show one.
- A pointer action at `[0, 0]` is refused. QTest takes the origin as no
  position and uses the center of the window instead.
- Look at a capture before you regenerate its golden image. A run with
  `--update-goldens` writes every golden image that differs, so it also
  accepts a change that nobody has seen.
- The golden image of a figure is the capture reduced by 2: each pixel of
  the golden image is the mean of a square of 2x2 pixels of the capture.
  A square at the right or bottom edge takes the mean of its pixels
  inside the image. The golden image has about a quarter of the pixels of
  the capture. The golden images have 8-bit RGBA pixels with an alpha
  channel of 255, so the 29 figures of the interface chapter take about
  0.3 MB in git.
- The golden images of the QML tests are at full size. They check
  details of one pixel of a control.
