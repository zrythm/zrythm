# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_executable(zrythm_integration_tests
  engine_latency_test.cpp
  engine_rebuild_test.cpp
  test_plugins_scan_test.cpp
  plugin_integration_test.cpp
  port_observer_graph_test.cpp
  project_graph_change_test.cpp
  project_save_test.cpp
  project_serialization_roundtrip_test.cpp
  recording_pipeline_test.cpp
  schema_enum_lists_test.cpp
)

set_target_properties(zrythm_integration_tests PROPERTIES
  AUTOMOC OFF
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
)

target_link_libraries(zrythm_integration_tests PRIVATE
  GTest::gmock_main
  zrythm_bootstrap_lib
  zrythm_dsp_lib
  zrythm_services_lib
  zrythm_test_helpers_lib
  zrythm_project_test_helpers_lib
  zrythm_test_warning_suppressions_link_last
)

# Absolute path to the plugin scanner executable (with the platform's
# executable suffix), for tests that launch it as a subprocess
target_compile_definitions(zrythm_integration_tests PRIVATE
  TEST_PLUGIN_SCANNER_PATH="$<TARGET_FILE:plugin-scanner>"
)
add_dependencies(zrythm_integration_tests plugin-scanner)

zrythm_target_reuse_precompile_headers(zrythm_integration_tests zrythm_structure_project_unit_tests)

zrythm_discover_tests(zrythm_integration_tests)
