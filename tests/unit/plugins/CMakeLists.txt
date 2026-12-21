# SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_executable(zrythm_plugins_unit_tests
  clap_plugin_test.cpp
  clap_speaker_arrangement_test.cpp
  faust_plugin_test.cpp
  faust_synth_voice_test.cpp
  host_window_units_test.cpp
  juce_plugin_test.cpp
  lv2_discovery_test.cpp
  lv2_plugin_test.cpp
  lv2_ui_event_ring_test.cpp
  lv2_urid_map_test.cpp
  lv2_worker_queue_test.cpp
  out_of_process_scanner_test.cpp
  modulators/modulator_engines_test.cpp
  modulators/modulator_macro_test.cpp
  plugin_test.cpp
  plugin_catalog_test.cpp
  plugin_configuration_test.cpp
  plugin_descriptor_test.cpp
  plugin_factory_test.cpp
  plugin_group_test.cpp
  plugin_host_window_test.cpp
  plugin_identity_test.cpp
  plugin_instantiation_test.cpp
  plugin_parameter_list_model_test.cpp
  plugin_preset_list_model_test.cpp
  plugin_protocol_test.cpp
  plugin_run_loop_test.cpp
  plugin_scan_manager_test.cpp
  plugin_transport_context_test.cpp
  vst3_channel_mapping_test.cpp
  vst3_speaker_arrangement_test.cpp
  vst3_event_validation_test.cpp
  vst3_plugin_test.cpp
)

set_target_properties(zrythm_plugins_unit_tests PROPERTIES
  AUTOMOC OFF
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
)

target_link_libraries(zrythm_plugins_unit_tests PRIVATE
  GTest::gmock_main
  zrythm_plugins_lib
  zrythm_test_helpers_lib
  zrythm_test_warning_suppressions_link_last
)

zrythm_discover_tests(zrythm_plugins_unit_tests)
