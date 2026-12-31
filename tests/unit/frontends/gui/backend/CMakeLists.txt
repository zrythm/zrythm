# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_executable(zrythm_frontends_gui_backend_unit_tests
  arranger_object_creator_test.cpp
  arranger_object_controller_test.h
  arranger_object_controller_test.cpp
  arranger_object_controller_shell_test.cpp
  bundled_fonts_test.cpp
  chord_pad_bank_controller_test.cpp
  clip_controller_test.cpp
  device_manager_test.cpp
  editor_arranger_objects_model_test.cpp
  file_importer_test.cpp
  gesture_controller_test.cpp
  mcp_settings_controller_test.cpp
  modular_project_model_test.cpp
  notification_center_test.cpp
  operation_reporter_test.cpp
  parameter_controller_test.cpp
  plugin_importer_test.cpp
  plugin_controller_test.cpp
  port_connection_controller_test.cpp
  project_session_test.cpp
  script_runner_test.cpp
  selection_source_test.cpp
  timeline_arranger_objects_model_test.cpp
  track_collection_controller_test.cpp
  track_controller_test.cpp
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
  zrythm_arranger_test_helpers_lib
  zrythm_plugin_test_helpers_lib
  zrythm_test_warning_suppressions_link_last
)

if(WIN32)
  # The test binary starts QGuiApplication on the offscreen platform. The
  # build-tree deployment of zrythm puts the Qt plugins next to the test and
  # application binaries.
  add_dependencies(zrythm_frontends_gui_backend_unit_tests zrythm)
endif()

zrythm_discover_tests(zrythm_frontends_gui_backend_unit_tests)
