# SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

qt_add_library(zrythm_engine_lib STATIC)

target_sources(zrythm_engine_lib
  PRIVATE
    control_room.h
    control_room.cpp
)

set_target_properties(zrythm_engine_lib PROPERTIES
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
)

target_include_directories(zrythm_engine_lib
  PUBLIC
    # C++ headers in QML modules must be available as toplevel includes
    # https://bugreports.qt.io/browse/QTBUG-87221
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_precompile_headers(zrythm_engine_lib REUSE_FROM zrythm_structure_tracks_lib)

target_link_libraries(zrythm_engine_lib
  PUBLIC
    ${zrythm_link_libs}
    zrythm_dsp_lib
    zrythm_structure_tracks_lib
    zrythm::include_dirs
    zrythm::all_compile_options
)

# create a plugin so that types get exposed to QML
qt_add_qml_module(zrythm_engine_lib
  URI ZrythmEngine
  VERSION 1.0
  IMPORTS
    TARGET zrythm_dsp_lib
  OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/ZrythmEngine
)
set_target_properties(zrythm_engine_libplugin PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)
