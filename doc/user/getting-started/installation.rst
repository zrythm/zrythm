.. SPDX-FileCopyrightText: © 2019-2022, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _installation:

Installation
============

Zrythm is installed from an installer or built from the source code.
The project publishes installers for GNU/Linux, macOS and Windows, and
source tarballs with a signature and a checksum.

.. _installers:

Installers
----------

Zrythm 2 is in alpha. Its builds are on the `v2 alpha download page
<https://www.zrythm.org/en/download-v2-alpha.html>`_. The `Download
<https://www.zrythm.org/en/download.html>`_ page offers the stable v1
releases: a free Basic plan and paid plans.

The v2 alpha page offers these files:

* GNU/Linux: an AppImage for x86_64 and one for aarch64
* macOS: a universal disk image for Apple Silicon and Intel
* Windows: signed installers for x64 and ARM64EC (experimental)

On GNU/Linux the AppImage is made executable and started from a
terminal:

.. code-block:: bash

   chmod +x Zrythm-*.AppImage
   ./Zrythm-*.AppImage

The Windows installer and the macOS disk image are opened with a double
click. The Windows installer copies Zrythm into the folder that is
chosen during the installation. The disk image holds the Zrythm
application and a link to the Applications folder; the application is
copied into that folder.

The built-in plugins are part of the application and are installed with
it.

Building from Source
--------------------

The source code is available in two forms:

* source tarballs from the `releases page
  <https://www.zrythm.org/releases/>`_, named
  :file:`zrythm-<version>.tar.xz`, where the version is written without
  the leading ``v``, with a detached GPG signature (:file:`.asc`) and a
  SHA-256 checksum (:file:`.sha256sum`)
* a clone of the `Git repository
  <https://gitlab.zrythm.org/zrythm/zrythm/>`_

The build steps and the profiles for GNU/Linux, macOS and Windows are in
:file:`README.md`, in the section Building From Source. Zrythm is built
with CMake, and Conan fetches most of the dependencies, including
Qt 6.12.
