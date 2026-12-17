# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

qt_add_library(zrythm_bootstrap_lib STATIC)

target_sources(zrythm_bootstrap_lib
  PRIVATE
    active_session_manager.cpp
    application_core.cpp
    command_line.cpp
    juce_event_loop_bridge.cpp
    plugin_collections.cpp
    plugin_manager.cpp
    plugin_protocol_paths.cpp
    recording_materializer.cpp
    session.cpp
    verify_installation.cpp
  PUBLIC
    FILE_SET HEADERS
    BASE_DIRS ".."
    FILES
      active_session_manager.h
      app_scope.h
      application_core.h
      command_line.h
      juce_event_loop_bridge.h
      plugin_collections.h
      plugin_manager.h
      plugin_protocol_paths.h
      recording_materializer.h
      recording_mode.h
      session.h
      verify_installation.h
)

set_target_properties(zrythm_bootstrap_lib PROPERTIES
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
  VERIFY_INTERFACE_HEADER_SETS ${ZRYTHM_VERIFY_INTERFACE_HEADER_SETS}
)

# The generated QML type registration includes the header of each QML
# type by its base name (QTBUG-87221)
target_include_directories(zrythm_bootstrap_lib
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_precompile_headers(zrythm_bootstrap_lib REUSE_FROM zrythm_plugins_lib)

target_link_libraries(zrythm_bootstrap_lib
  PUBLIC
    ${zrythm_link_libs}
    zrythm_plugins_lib
    zrythm_utils_lib
    zrythm_engine_lib
    zrythm_frontends_scripting_lib
    zrythm_frontends_mcp_lib
    zrythm_operations_lib
    zrythm_structure_tracks_lib
    zrythm_undo_lib
    Qt6::Core
    zrythm::include_dirs
    zrythm::all_compile_options
  PRIVATE
    zrythm_services_lib
    zrythm_structure_project_lib
    Qt6::Concurrent
)

# Metronome click samples, read by ApplicationCore
qt_add_resources(zrythm_bootstrap_lib "metronome_samples"
  PREFIX "/bootstrap"
  BASE "${CMAKE_SOURCE_DIR}/data/samples/klick"
  FILES
    "${CMAKE_SOURCE_DIR}/data/samples/klick/square_emphasis.wav"
    "${CMAKE_SOURCE_DIR}/data/samples/klick/square_normal.wav"
)

# create a plugin so that types get exposed to QML
qt_add_qml_module(zrythm_bootstrap_lib
  URI ZrythmBootstrap
  VERSION 1.0
  IMPORTS
    TARGET zrythm_plugins_lib
  OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/ZrythmBootstrap
)
set_target_properties(zrythm_bootstrap_libplugin PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)
