# SPDX-FileCopyrightText: © 2025 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

qt_add_library(zrythm_structure_scenes_lib STATIC)

target_link_libraries(zrythm_structure_scenes_lib
  PUBLIC
    zrythm_structure_tracks_lib
    zrythm::all_compile_options
    Qt6::Core
    Qt6::Gui
    Qt6::QmlModels
)
target_sources(zrythm_structure_scenes_lib
  PRIVATE
    clip_launcher.cpp
    clip_playback_service.cpp
    clip_slot.cpp
    scene.cpp
  PUBLIC
    FILE_SET HEADERS
    BASE_DIRS "../.."
    FILES
      clip_launcher.h
      clip_playback_service.h
      clip_slot.h
      scene.h
)
set_target_properties(zrythm_structure_scenes_lib PROPERTIES
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
  VERIFY_INTERFACE_HEADER_SETS ${ZRYTHM_VERIFY_INTERFACE_HEADER_SETS}
)

zrythm_target_reuse_precompile_headers(zrythm_structure_scenes_lib zrythm_structure_tracks_lib)

qt_add_qml_module(zrythm_structure_scenes_lib
  URI ZrythmScenes
  VERSION 1.0
  DEPENDENCIES
    QtCore # Needed for QAbstractItemModel-derived types
  IMPORTS
    TARGET zrythm_utils_lib
    TARGET zrythm_dsp_lib
    TARGET zrythm_arrangement_lib
    TARGET zrythm_structure_tracks_lib
  OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/ZrythmScenes
)
set_target_properties(zrythm_structure_scenes_libplugin PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)
