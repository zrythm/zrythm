#!/usr/bin/env bash
# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense
#
# Regenerates conan.lock by resolving dependencies for all CI platform/profile
# combinations and merging them into a single lockfile. Runs inside an isolated
# temporary CONAN_HOME populated from this checkout so cached recipes in
# ~/.conan2 cannot affect resolution.
#
# Prerequisites:
#   git submodule update --init --recursive
#
# Usage:
#   ./tools/regen_conan_lockfile.sh

set -euo pipefail

LOCKFILE="conan.lock"
LOCK_OUT="$(mktemp -t conan_lock.XXXXXX.lock)"
CONAN_HOME="$(mktemp -d -t conan_lock_home.XXXXXX)"
export CONAN_HOME
trap 'rm -rf "$LOCK_OUT" "$CONAN_HOME"' EXIT

conan config install conan
conan remote remove conancenter 2>/dev/null || true
conan remote add conan-local-index "${PWD}/ext/conan-center-index"
python3 tools/export_conan_recipes.py

run() {
  local host="$1" build="$2" extra="${3:-}"
  echo ">>> Resolving -pr:h ${host} -pr:b ${build} ${extra}"
  conan lock create . \
    -pr:h "$host" -pr:b "$build" \
    --lockfile="$LOCKFILE" --lockfile-out="$LOCK_OUT" \
    --build=missing $extra
  cp "$LOCK_OUT" "$LOCKFILE"
}

echo "=== Regenerating $LOCKFILE ==="

# Remove existing lockfile so the first conan lock create resolves fresh
# (Conan auto-discovers conan.lock as default --lockfile input)
rm -f "$LOCKFILE"

# Base: Linux GCC
conan lock create . -pr:h gcc_debug   -pr:b gcc_release   --lockfile-out="$LOCKFILE" --build=missing
conan lock create . -pr:h gcc_release -pr:b gcc_release   --lockfile="$LOCKFILE" --lockfile-out="$LOCK_OUT" --build=missing
cp "$LOCK_OUT" "$LOCKFILE"

# Linux Clang
run clang_debug    gcc_release
run clang_release  gcc_release

# Linux aarch64
run gcc_debug_aarch64   gcc_release_aarch64
run gcc_release_aarch64 gcc_release_aarch64

# macOS (adds qt as build_require due to cross-building with bundled_libs)
run appleclang_debug    appleclang_build
run appleclang_release  appleclang_build

# Windows (x64)
run msvc_debug    msvc_release
run msvc_release  msvc_release

# Windows (ARM64EC)
run msvc_arm64ec_debug    msvc_arm64ec_build
run msvc_arm64ec_release  msvc_arm64ec_build

# Sanitizer profiles (whole-chain instrumentation)
run clang_tsan  gcc_release

echo "=== Done. $LOCKFILE updated. ==="
