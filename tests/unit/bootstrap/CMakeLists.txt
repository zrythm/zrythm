# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_executable(zrythm_bootstrap_unit_tests
  active_session_manager_test.cpp
  command_line_test.cpp
  juce_event_loop_bridge_test.cpp
  plugin_manager_test.cpp
  plugin_protocol_paths_test.cpp
  recording_materializer_test.cpp
  session_test.cpp
)

set_target_properties(zrythm_bootstrap_unit_tests PROPERTIES
  AUTOMOC ON
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
)

target_link_libraries(zrythm_bootstrap_unit_tests PRIVATE
  GTest::gmock_main
  zrythm_bootstrap_lib
  zrythm_test_helpers_lib
  zrythm_project_test_helpers_lib
  zrythm_test_warning_suppressions_link_last
)

zrythm_discover_tests(zrythm_bootstrap_unit_tests)
