#!/usr/bin/env bash
# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense
#
# Captures the figures of the user manual with the capture tool of a build
# directory and writes them to a directory of images of the manual.
#
# Usage: capture_manual_figures.sh BUILD_DIR MANUAL_DIR [TOOL_OPTION]...
#
# BUILD_DIR is a configured build directory, and MANUAL_DIR is the
# directory that receives the images. The remaining arguments go to the
# capture tool, for example --only interface/toolbar. The tool compares
# every figure with its golden image and exits with a failure when a
# figure differs from its golden image or has none.

set -euo pipefail

if [ "$#" -lt 2 ]; then
  echo "Usage: $0 BUILD_DIR MANUAL_DIR [TOOL_OPTION]..." >&2
  exit 2
fi

build_dir="$1"
manual_dir="$2"
shift 2

tool="$build_dir/products/bin/zrythm-capture"
if [ ! -x "$tool" ]; then
  echo "$0: $tool is not built" >&2
  exit 1
fi
if ! command -v xvfb-run > /dev/null; then
  echo "$0: xvfb-run is not installed. The figures are captured under Xvfb, like their golden images." >&2
  exit 1
fi

mkdir -p "$manual_dir"

# The tool needs the libraries and the Qt plugins of the build.
source "$build_dir/generators/conanrun.sh"

# The capture uses the software renderer of Mesa, like the golden images.
export LIBGL_ALWAYS_SOFTWARE=1
# Xvfb aborts with an EGL vendor for a GPU when the machine has no GPU
# device, so it gets the vendor of Mesa.
mesa_egl_vendor=/usr/share/glvnd/egl_vendor.d/50_mesa.json
if [ -f "$mesa_egl_vendor" ]; then
  export __EGL_VENDOR_LIBRARY_FILENAMES="$mesa_egl_vendor"
fi

# Xvfb does not create the directory of its socket.
mkdir -p /tmp/.X11-unix
xvfb_log="$(mktemp)"
trap 'rm -f "$xvfb_log"' EXIT
status=0
xvfb-run -a -e "$xvfb_log" -s "-screen 0 1600x1000x24" \
  "$tool" --update-manual --manual-dir "$manual_dir" "$@" || status=$?
if [ "$status" -ne 0 ] && [ -s "$xvfb_log" ]; then
  echo "The output of Xvfb:" >&2
  cat "$xvfb_log" >&2
fi
exit "$status"
