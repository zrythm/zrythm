# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

qt_add_library(zrythm_services_lib STATIC)

target_sources(zrythm_services_lib
  PRIVATE
    clipboard.cpp
    file_import.cpp
    project_file.cpp
    project_serialization.cpp
  PUBLIC
    FILE_SET HEADERS
    BASE_DIRS ".."
    FILES
      clipboard.h
      file_import.h
      project_file.h
      project_serialization.h
)

set_target_properties(zrythm_services_lib PROPERTIES
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
  VERIFY_INTERFACE_HEADER_SETS ${ZRYTHM_VERIFY_INTERFACE_HEADER_SETS}
)

zrythm_target_reuse_precompile_headers(zrythm_services_lib zrythm_undo_lib)

target_link_libraries(zrythm_services_lib
  PUBLIC
    ${zrythm_link_libs}
    zrythm_dsp_lib
    zrythm_undo_lib
    zrythm::include_dirs
    zrythm::all_compile_options
    Qt6::Core
  PRIVATE
    Qt6::Concurrent
    zrythm_plugins_lib
)
