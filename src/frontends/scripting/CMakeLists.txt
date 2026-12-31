# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

qt_add_library(zrythm_frontends_scripting_lib STATIC)

target_sources(zrythm_frontends_scripting_lib
  PRIVATE
    definition_files.cpp
    registry_bridge.cpp
    script_service.cpp
    script_watchdog.cpp
    typescript_definitions.cpp
  PUBLIC
    FILE_SET HEADERS
    BASE_DIRS ".."
    FILES
      definition_files.h
      registry_bridge.h
      script_service.h
      script_watchdog.h
      typescript_definitions.h
)

set_target_properties(zrythm_frontends_scripting_lib PROPERTIES
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
  VERIFY_INTERFACE_HEADER_SETS ${ZRYTHM_VERIFY_INTERFACE_HEADER_SETS}
)

zrythm_target_reuse_precompile_headers(zrythm_frontends_scripting_lib zrythm_operations_lib)

target_link_libraries(zrythm_frontends_scripting_lib
  PUBLIC
    zrythm_operations_lib
    zrythm::include_dirs
    zrythm::all_compile_options
    Qt6::Core
    Qt6::Qml
)

if(ZRYTHM_TESTS)
  add_subdirectory(dump)
endif()
