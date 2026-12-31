# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_executable(zrythm_services_unit_tests
  clipboard_test.cpp
  file_import_test.cpp
  project_json_serializer_roundtrip_test.cpp
  project_json_serializer_structure_test.cpp
  project_json_serializer_validation_test.cpp
  project_loader_test.cpp
  project_saver_test.cpp
)

set_target_properties(zrythm_services_unit_tests PROPERTIES
  AUTOMOC ON
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
)

target_link_libraries(zrythm_services_unit_tests PRIVATE
  GTest::gmock_main
  zrythm_services_lib
  zrythm_test_helpers_lib
  zrythm_test_warning_suppressions_link_last
)

zrythm_target_reuse_precompile_headers(zrythm_services_unit_tests zrythm_structure_project_unit_tests)

zrythm_discover_tests(zrythm_services_unit_tests)
