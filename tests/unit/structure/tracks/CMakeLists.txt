# SPDX-FileCopyrightText: © 2025 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_executable(zrythm_structure_tracks_unit_tests
  arranger_object_owner_lookup_test.cpp
  automation_track_test.cpp
  automation_tracklist_test.cpp
  channel_test.cpp
  channel_send_routing_test.cpp
  channel_send_test.cpp
  channel_subgraph_builder_test.cpp
  channel_subgraph_builder_test.h
  chord_track_test.cpp
  clip_playback_data_provider_test.cpp
  clip_quantization_test.cpp
  detached_lanes_test.cpp
  mock_track.h
  piano_roll_track_test.cpp
  playback_cache_activity_aggregator_test.cpp
  playback_cache_activity_tracker_test.cpp
  singleton_tracks_test.cpp
  track_collection_test.cpp
  track_collection_test.h
  track_color_test.cpp
  track_factory_test.cpp
  tracklist_test.cpp
  track_lane_test.cpp
  track_lane_list_test.cpp
  track_processor_test.cpp
  track_routing_test.cpp
  track_test.cpp
)

set_target_properties(zrythm_structure_tracks_unit_tests PROPERTIES
  AUTOMOC ON
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
)

target_link_libraries(zrythm_structure_tracks_unit_tests PRIVATE
  GTest::gmock_main
  zrythm_structure_tracks_lib
  zrythm_test_helpers_lib
  zrythm_plugin_test_helpers_lib
  zrythm_test_warning_suppressions_link_last
)

zrythm_discover_tests(zrythm_structure_tracks_unit_tests)
