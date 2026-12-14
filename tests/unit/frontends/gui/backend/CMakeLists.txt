# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_executable(zrythm_frontends_gui_backend_unit_tests
  arranger_object_creator_test.cpp
  device_manager_test.cpp
  editor_arranger_objects_model_test.cpp
  mcp_settings_controller_test.cpp
  modular_project_model_test.cpp
  notification_center_test.cpp
  project_session_test.cpp
  script_runner_test.cpp
  selection_source_test.cpp
  timeline_arranger_objects_model_test.cpp
  transport_controller_test.cpp
  xdg_desktop_portal_test.cpp
)

set_target_properties(zrythm_frontends_gui_backend_unit_tests PROPERTIES
  AUTOMOC ON
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
)

target_link_libraries(zrythm_frontends_gui_backend_unit_tests PRIVATE
  GTest::gmock_main
  zrythm_frontends_gui_lib
  zrythm_test_helpers_lib
  zrythm_project_test_helpers_lib
  zrythm_test_warning_suppressions_link_last
)

zrythm_discover_tests(zrythm_frontends_gui_backend_unit_tests)
