# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_executable(zrythm_capture_unit_tests
  capture_environment_test.cpp
  figure_check_test.cpp
  figure_definition_test.cpp
  figure_image_test.cpp
  main.cpp
)

set_target_properties(zrythm_capture_unit_tests PROPERTIES
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
)

target_link_libraries(zrythm_capture_unit_tests PRIVATE
  GTest::gmock
  Qt6::Test
  zrythm_frontends_gui_lib
  zrythm_capture_lib
  zrythm_test_warning_suppressions_link_last
)

target_compile_definitions(zrythm_capture_unit_tests PRIVATE
  ZRYTHM_CAPTURE_SOURCE_DIR="${CMAKE_SOURCE_DIR}/tests/capture"
)

zrythm_discover_tests(zrythm_capture_unit_tests)
