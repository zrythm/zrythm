# SPDX-FileCopyrightText: © 2025 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

qt_add_library(zrythm_undo_lib STATIC)

target_sources(zrythm_undo_lib
  PRIVATE
    engine_cooperation.cpp
    undo_stack.cpp
  PUBLIC
    FILE_SET HEADERS
    BASE_DIRS ".."
    FILES
    engine_cooperation.h
    journal.h
    undo_stack.h
)

set_target_properties(zrythm_undo_lib PROPERTIES
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
  VERIFY_INTERFACE_HEADER_SETS ${ZRYTHM_VERIFY_INTERFACE_HEADER_SETS}
)

zrythm_target_reuse_precompile_headers(zrythm_undo_lib zrythm_commands_lib)

target_link_libraries(zrythm_undo_lib
  PUBLIC
    ${zrythm_link_libs}
    zrythm_commands_lib
    zrythm_dsp_lib
    zrythm::include_dirs
    zrythm::all_compile_options
    Qt6::Core
)

qt_add_qml_module(zrythm_undo_lib
  URI ZrythmUndo
  VERSION 1.0
  OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/ZrythmUndo
)
set_target_properties(zrythm_undo_libplugin PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)
