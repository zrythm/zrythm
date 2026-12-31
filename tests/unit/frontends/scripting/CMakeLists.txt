# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_executable(zrythm_frontends_scripting_unit_tests
  definition_files_test.cpp
  scripting_test.cpp
  typescript_definitions_test.cpp
)

# The directory of the committed definition files, see doc/dev/scripting_frontend.md
target_compile_definitions(zrythm_frontends_scripting_unit_tests PRIVATE
  ZRYTHM_SCRIPTING_DIR="${CMAKE_SOURCE_DIR}/data/scripting"
)

set_target_properties(zrythm_frontends_scripting_unit_tests PROPERTIES
  AUTOMOC ON
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
)

target_link_libraries(zrythm_frontends_scripting_unit_tests PRIVATE
  GTest::gmock_main
  Qt6::Qml
  Qt6::Test
  zrythm_frontends_scripting_lib
  zrythm_test_helpers_lib
  zrythm_arranger_test_helpers_lib
  zrythm_test_warning_suppressions_link_last
)

zrythm_target_reuse_precompile_headers(zrythm_frontends_scripting_unit_tests zrythm_operations_unit_tests)

zrythm_discover_tests(zrythm_frontends_scripting_unit_tests)
