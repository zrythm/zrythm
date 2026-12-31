# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_executable(zrythm_operations_unit_tests
  arranger_property_operations_test.cpp
  audio_transform_operations_test.cpp
  chord_pad_operations_test.cpp
  clipboard_operations_test.cpp
  import_operations_test.cpp
  job_tracker_test.cpp
  midi_and_automation_function_operations_test.cpp
  operations_test_helpers.h
  operations_test.cpp
  param_types_test.cpp
  registry_dump_test.cpp
)

set_target_properties(zrythm_operations_unit_tests PROPERTIES
  AUTOMOC ON
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
)

target_link_libraries(zrythm_operations_unit_tests PRIVATE
  GTest::gmock_main
  zrythm_operations_lib
  zrythm_test_helpers_lib
  zrythm_arranger_test_helpers_lib
  zrythm_plugin_test_helpers_lib
  zrythm_test_warning_suppressions_link_last
)

zrythm_target_reuse_precompile_headers(zrythm_operations_unit_tests zrythm_structure_project_unit_tests)

zrythm_discover_tests(zrythm_operations_unit_tests)
