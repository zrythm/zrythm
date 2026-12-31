# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_executable(zrythm_frontends_gui_qquick_unit_tests
  chord_clip_canvas_test.cpp
  chord_row_list_model_test.cpp
  generic_plugin_ui_controller_test.cpp
  item_visibility_tracker_test.cpp
  live_waveform_canvas_item_test.cpp
  meter_processor_test.cpp
  port_observation_fixture.h
  qfuture_qml_wrapper_test.cpp
  qml_utils_test.cpp
  spectrum_analyzer_canvas_item_test.cpp
  timeline_position_tracker_test.cpp
  track_colors_test.cpp
  track_event_activity_provider_test.cpp
  unified_proxy_model_test.cpp
  waveform_peak_computation_test.cpp
)

set_target_properties(zrythm_frontends_gui_qquick_unit_tests PROPERTIES
  AUTOMOC ON
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
)

target_link_libraries(zrythm_frontends_gui_qquick_unit_tests PRIVATE
  GTest::gmock_main
  zrythm_frontends_gui_lib
  zrythm_test_helpers_lib
  zrythm_test_warning_suppressions_link_last
)

if(WIN32)
  # The build-tree deployment of zrythm puts the Qt plugins next to the test
  # and application binaries.
  add_dependencies(zrythm_frontends_gui_qquick_unit_tests zrythm)
  # Point Qt at the installation for the QML modules that zrythm does not
  # deploy, and use the software Quick backend for headless environments.
  zrythm_discover_tests(zrythm_frontends_gui_qquick_unit_tests PROPERTIES
    ENVIRONMENT "QML_IMPORT_PATH=${QT6_INSTALL_PREFIX}/${QT6_INSTALL_QML};QT_QUICK_BACKEND=software"
  )
else()
  zrythm_discover_tests(zrythm_frontends_gui_qquick_unit_tests)
endif()
