<!---
SPDX-FileCopyrightText: © 2019-2021, 2026 Alexandros Theodotou <alex@zrythm.org>
SPDX-License-Identifier: FSFAP
-->

Zrythm User Manual
==================

# Dependencies
- [Sphinx doc](http://sphinx-doc.org/)
- [furo](https://pypi.org/project/furo/) theme for HTML output
- sphinx-intl
- [sphinx-copybutton](https://pypi.org/project/sphinx-copybutton/)
- [sphinx-design](https://pypi.org/project/sphinx-design/) for tabs
- [sphinxcontrib-svg2pdfconverter](https://pypi.org/project/sphinxcontrib-svg2pdfconverter/)
- [sphinx-notfound-page](https://pypi.org/project/sphinx-notfound-page/)

# Building
This is built using `cmake --build conanbuild/Debug --target manual_bundle`. The build directory must be configured with `-DZRYTHM_USER_MANUAL=ON`. The figures of the interface chapter are captured first, see [Figures](#figures).

# Figures
The figures of the interface chapter are images of the real application, and they are not stored in git. The capture tool makes them from the definitions in `tests/capture/figures`, and it compares each one with a golden image that is stored in git. `doc/dev/visual_testing.md` describes the definitions and the rules of a figure.

The targets of the manual capture the figures when the build directory is configured with the manual and with the capture tool. The default preset sets the capture tool with the tests, and `-DZRYTHM_USER_MANUAL=ON` enables the manual. The capture runs under Xvfb on GNU/Linux, so it needs `xvfb-run`. It writes the images to `doc/user/_static/img` in the build directory and reuses the ones that are already there and unchanged. It runs again when the capture tool, a figure definition, a figure script, the font configuration of the tool or a golden image changes, or when an image is missing. When a figure gets another image name, or when its definition is removed, the image with the old name stays in that directory. Configure with `-DZRYTHM_MANUAL_FIGURES=OFF` to build the manual from the images that are already in that directory.

`cmake --build conanbuild/Debug --target manual_figures` captures the figures without building the manual. The target exists on GNU/Linux when the capture tool is enabled and at least one figure names an image for the manual.

In CI, the `update-manual:next` job sets `ZRYTHM_MANUAL_FIGURES=ON`, so its build of the manual captures the figures first.

The source tarball of a release carries the images in `doc/user/_static/img`, so the manual can be built from the tarball with `-DZRYTHM_MANUAL_FIGURES=OFF`, without capturing the figures again.

# Published site
The manual is published at `https://manual.zrythm.org/{language}/{slot}/{page}`, for example `https://manual.zrythm.org/en/next/editing/timeline.html`.

The `stable` slot holds the manual of the last release and the `next` slot holds the manual of the development version. Each build declares its slot with the `ZRYTHM_MANUAL_SLOT` CMake variable, which is `next` by default.

The `manual_bundle` target writes the pages of every language to `_rendered/{language}/{slot}/`. The `update-manual:next` CI job uploads them to the web root for the `master` branch and for tags, and the `update-manual:stable` job does the same for the `manual-v1` branch. The `manual-v1` branch carries the manual of v1.0.0 on top of the current build system, so that job passes `ZRYTHM_MANUAL_VERSION=v1.0.0` to set the version the manual shows.

The version and language selectors in the sidebar link to the same page in the other languages and in the other slot. They use the site URL, so they also work from the offline copies, and they link to slot names, so a published build keeps working when the slots move. To test a build through a local web server, pass the address of that server as `ZRYTHM_MANUAL_BASE_URL`, for example `-DZRYTHM_MANUAL_BASE_URL=http://127.0.0.1:8080/`.

Each build in the `next` slot shows a banner above the page. Its text is in `_templates/partials/announcement.html`, and its link goes to the same page in the `stable` slot.

The web server follows three rules for the site to work:
- `/` redirects to `/en/stable/`, and `/{language}/` redirects to `/{language}/stable/`.
- `/{language}/{page}` redirects to `/{language}/stable/{page}`. Links published before the slots existed have this form.
- A missing page under `/{language}/{slot}/` returns the `404.html` of that slot with status 404. Each build writes this file, and its links point at `/{language}/{slot}/`.

# Tips
- To reference the ``Plugin Ports`` section in the
file `plugin-info.rst`, use

    :ref:`plugins-files/plugins/plugin-info:Plugin Ports`

- To reference `editing/clip-editors/ruler.rst`,
depending on where the current document is use

    :doc:`../editing/clip-editors/ruler`

- To reference a specific subsection anywhere, add
`.. _audio-bus-track:` right before it, and
reference it with

    :ref:`audio-bus-track`

- To use zrythm-dark icons, use

    |icon_zoom-in|


Generally, prefer the 3rd option because files may
move around, unless the reference needs to be
more specific.

# License
This manual is licensed under the GNU Free Documentation License, version 1.3 or later. See the
[index.rst](index.rst) file for details.

The full text of the license can be found in the
root of this distribution.
