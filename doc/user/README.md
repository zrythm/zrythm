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
- [sphinxcontrib-svg2pdfconverter](https://pypi.org/project/sphinxcontrib-svg2pdfconverter/)
- [sphinx-notfound-page](https://pypi.org/project/sphinx-notfound-page/)

# Building
This is built using `cmake --build conanbuild/Debug --target manual_bundle`. The build directory must be configured with `-DZRYTHM_USER_MANUAL=ON`.

# Published site
The manual is published at `https://manual.zrythm.org/{language}/{slot}/{page}`, for example `https://manual.zrythm.org/en/next/editing/timeline.html`.

Each build declares the slot it is published to with the `ZRYTHM_MANUAL_SLOT` CMake variable, which is `next` by default. The version and language selectors in the sidebar link to the same page in the other languages and in the `stable` and `next` slots. They use the site URL, so they also work from the offline copies. The selectors link to slot names rather than version numbers, so a published build keeps working when the slots move.

To test a build through a local web server, pass the address of that server as `ZRYTHM_MANUAL_BASE_URL`, for example `-DZRYTHM_MANUAL_BASE_URL=http://127.0.0.1:8080/`. The default is `https://manual.zrythm.org/`.

Each build writes a `404.html` whose links point at `/{language}/{slot}/`. The web server must serve it for missing pages under that prefix.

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
