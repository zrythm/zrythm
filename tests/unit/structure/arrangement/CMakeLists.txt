# SPDX-FileCopyrightText: © 2025 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_executable(zrythm_structure_arrangement_unit_tests
  arranger_object_list_model_test.cpp
  arranger_object_all_test.cpp
  arranger_object_factory_test.cpp
  arranger_object_owner_test.h
  arranger_object_owner_test.cpp
  arranger_object_test.h
  arranger_object_test.cpp
  audio_clip_test.cpp
  audio_function_test.cpp
  audio_source_object_test.cpp
  audio_transform_entry_list_model_test.cpp
  audio_render_worker_test.cpp
  automation_function_test.cpp
  automation_point_test.cpp
  automation_clip_test.cpp
  chord_object_test.cpp
  chord_clip_test.cpp
  clip_test.cpp
  colored_object_test.cpp
  fadeable_object_test.cpp
  marker_test.cpp
  midi_control_event_test.cpp
  midi_note_test.cpp
  midi_clip_test.cpp
  midi_function_test.cpp
  clip_renderer_test.cpp
  muteable_object_test.cpp
  named_object_test.cpp
  scale_object_test.cpp
  tempo_object_test.cpp
  tempo_object_manager_test.cpp
  time_signature_object_test.cpp
  timeline_data_provider_test.cpp
  loop_segment_iterator_test.cpp
)

set_target_properties(zrythm_structure_arrangement_unit_tests PROPERTIES
  AUTOMOC ON
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
)

target_link_libraries(zrythm_structure_arrangement_unit_tests PRIVATE
  GTest::gmock_main
  zrythm_arrangement_lib
  zrythm_test_helpers_lib
  zrythm_test_warning_suppressions_link_last
)

zrythm_discover_tests(zrythm_structure_arrangement_unit_tests)
