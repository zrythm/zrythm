# SPDX-FileCopyrightText: © 2019-2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

if(NOT ZRYTHM_TESTS)
  return()
endif()

include(GoogleTest)
# Registers the tests of TARGET_NAME with CTest. The other arguments are
# those of gtest_discover_tests() that gtest_add_tests() also knows on
# Windows: TEST_PREFIX, TEST_SUFFIX, WORKING_DIRECTORY, EXTRA_ARGS and
# PROPERTIES.
function(zrythm_discover_tests TARGET_NAME)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "PROPERTIES")
  # Disable per-target QT_TESTCASE_SOURCEDIR/BUILDDIR so that test targets with
  # identical precompiled header content can reuse each other's PCH via
  # REUSE_FROM (the compiler rejects PCH reuse when macros differ).
  # No tests use QFINDTESTDATA() so these values are unused.
  set_target_properties(${TARGET_NAME} PROPERTIES
    QT_SKIP_DEFAULT_TESTCASE_DIRS TRUE
  )
  # see https://discourse.cmake.org/t/googletest-crash-when-using-cmake-xcode-arm64/5766/11
  # Ad-hoc signing is required on Apple Silicon to run freshly-built test
  # binaries (gtest_discover_tests executes them at build time). The Xcode
  # generator doesn't auto-sign, and even Ninja builds benefit from a clean
  # re-sign after linking against conan-provided dylibs.
  if(APPLE)
    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
      COMMAND codesign -f -s - "$<TARGET_FILE:${TARGET_NAME}>"
      COMMENT "Ad-hoc signing ${TARGET_NAME} POST_BUILD"
    )
  endif()

  if(WIN32)
    # gtest_add_tests() takes no PROPERTIES: the properties are set on
    # the test names it returns
    gtest_add_tests(TARGET ${TARGET_NAME} ${arg_UNPARSED_ARGUMENTS}
      TEST_LIST test_names)
    if(arg_PROPERTIES)
      set_tests_properties(${test_names} PROPERTIES ${arg_PROPERTIES})
    endif()
  else()
    gtest_discover_tests(${TARGET_NAME}
      # Default of 5s is too short on mac; the QML test binary pulls in the
      # largest Qt dylibs (Quick/Qml) whose cold-start (dyld load + signature
      # validation) can exceed 10s on a loaded macOS runner.
      DISCOVERY_TIMEOUT 60
      XML_OUTPUT_DIR "${CMAKE_BINARY_DIR}/test_results"
      ${ARGN}
    )
  endif()
endfunction()

add_library(zrythm_test_helpers_lib STATIC)

target_sources(zrythm_test_helpers_lib
  PRIVATE
    helpers/scoped_juce_qapplication.cpp
  PUBLIC
    FILE_SET HEADERS
    FILES
      helpers/test_plugin_finder.h
      helpers/file_import_test_helpers.h
      helpers/graph_wiring.h
      helpers/in_memory_settings_backend.h
      helpers/mock_hardware_audio_interface.h
      helpers/mock_plugin_host_window.h
      helpers/mock_qobject.h
      helpers/mock_uuid_object.h
      helpers/mock_settings_backend.h
      helpers/project_json_comparators.h
      helpers/qt_helpers.h
      helpers/scoped_env_var.h
      helpers/scoped_qcoreapplication.h
      helpers/scoped_juce_qapplication.h
      helpers/scoped_working_directory.h
    )
target_link_libraries(zrythm_test_helpers_lib
  PUBLIC
    GTest::gmock_main
    zrythm::include_dirs
    ${zrythm_link_libs}
    zrythm::all_compile_options
    zrythm_utils_lib
    Qt6::Test
)
target_include_directories(zrythm_test_helpers_lib
  INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_compile_definitions(zrythm_test_helpers_lib
  INTERFACE
    TEST_WAV_FILE_PATH="${CMAKE_SOURCE_DIR}/tests/test.wav"
    TEST_MIDI_FILES_DIR="${CMAKE_SOURCE_DIR}/tests"
    ZRYTHM_SCHEMAS_DIR="${CMAKE_SOURCE_DIR}/data/schemas"
)

target_precompile_headers(zrythm_test_helpers_lib
  PUBLIC
    $<$<COMPILE_LANGUAGE:CXX>:<gtest/gtest.h>>
    $<$<COMPILE_LANGUAGE:CXX>:<gmock/gmock.h>>
    $<$<COMPILE_LANGUAGE:CXX>:<QSignalSpy>>
    $<$<COMPILE_LANGUAGE:CXX>:"dsp/tempo_map.h">
)

set_target_properties(zrythm_test_helpers_lib PROPERTIES
  VERIFY_INTERFACE_HEADER_SETS ${ZRYTHM_VERIFY_INTERFACE_HEADER_SETS}
)

# Plugin-derived test doubles. Every Q_OBJECT header of a library is moc'd
# into one object linked by all of its consumers, so these live in their own
# library and only the suites that use them build zrythm_plugins_lib.
add_library(zrythm_plugin_test_helpers_lib STATIC)
target_sources(zrythm_plugin_test_helpers_lib
  PUBLIC
    FILE_SET HEADERS
    FILES
      helpers/sidechain_test_plugin.h
)
target_link_libraries(zrythm_plugin_test_helpers_lib
  PUBLIC
    zrythm_plugins_lib
)
target_include_directories(zrythm_plugin_test_helpers_lib
  INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)
set_target_properties(zrythm_plugin_test_helpers_lib PROPERTIES
  VERIFY_INTERFACE_HEADER_SETS ${ZRYTHM_VERIFY_INTERFACE_HEADER_SETS}
)

# The parts of a project that operations on arranger objects need: the
# tempo object manager, the object factory and the clip launcher. They
# need the arrangement and scene libraries, so only the suites that
# use them link this library.
add_library(zrythm_arranger_test_helpers_lib STATIC)
target_sources(zrythm_arranger_test_helpers_lib
  PUBLIC
    FILE_SET HEADERS
    FILES
      helpers/arranger_object_parts.h
      helpers/ramp_audio_source.h
)
target_link_libraries(zrythm_arranger_test_helpers_lib
  PUBLIC
    zrythm_arrangement_lib
    zrythm_structure_scenes_lib
)
target_include_directories(zrythm_arranger_test_helpers_lib
  INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)
set_target_properties(zrythm_arranger_test_helpers_lib PROPERTIES
  VERIFY_INTERFACE_HEADER_SETS ${ZRYTHM_VERIFY_INTERFACE_HEADER_SETS}
)

# Test fixture that constructs a full Project. It needs
# zrythm_structure_project_lib (and transitively zrythm_plugins_lib), so only
# the suites that use ProjectTestFixture link this library.
add_library(zrythm_project_test_helpers_lib STATIC)
target_sources(zrythm_project_test_helpers_lib
  PUBLIC
    FILE_SET HEADERS
    FILES
      helpers/project_fixture.h
)
target_link_libraries(zrythm_project_test_helpers_lib
  PUBLIC
    zrythm_test_helpers_lib
    zrythm_structure_project_lib
)
target_include_directories(zrythm_project_test_helpers_lib
  INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)
set_target_properties(zrythm_project_test_helpers_lib PROPERTIES
  VERIFY_INTERFACE_HEADER_SETS ${ZRYTHM_VERIFY_INTERFACE_HEADER_SETS}
)

# Test targets must link this as their LAST library: gcc applies the last
# -W flag in the compile command, so these options must sort after the
# warning flags carried by zrythm::all_compile_options (-Wall and the
# strict -Werror=inline re-enable -Winline after an earlier -Wno-inline).
# gtest-style implicitly-inline fixture members make -Winline pure noise in
# test code. Benchmarks do not link this and keep the warnings, where
# inlining failures affect measured loops.
add_library(zrythm_test_warning_suppressions_link_last INTERFACE)
if(compiler_gnulike)
  target_compile_options(zrythm_test_warning_suppressions_link_last INTERFACE
    -Wno-inline)
endif()

add_subdirectory(unit)
add_subdirectory(benchmarks)

add_subdirectory(test_plugins)

# Pass the plugin search paths to the tests
# Derive the VST3 search path from the SDK's own SMTG_PLUGIN_PACKAGE_PATH
# property: on GNU/Linux and macOS Ninja the bundles are at VST3/<config>/, but
# on Windows with SMTG_CUSTOM_BINARY_LOCATION they are directly at VST3/.
get_target_property(vst3_pkg_path test_gain_vst3 SMTG_PLUGIN_PACKAGE_PATH)
get_filename_component(vst3_search_path "${vst3_pkg_path}" DIRECTORY)
# One plugin per VST3 fixture bundle: each bundle exposes one audio
# module class (the scan drops non-plugin classes, e.g. the dual
# fixture's controller class)
list(LENGTH zrythm_test_vst3_fixture_targets vst3_plugins_count)
# One bundle per CLAP fixture, except the synth bundle which contains both
# note dialect variants of the synth (2 plugins)
list(LENGTH zrythm_test_clap_fixture_targets clap_plugins_count)
math(EXPR clap_plugins_count "${clap_plugins_count} + 1")
target_compile_definitions(zrythm_test_helpers_lib
  PUBLIC
    TEST_VST3_SEARCH_PATHS="${vst3_search_path}"
    TEST_CLAP_SEARCH_PATHS="${CMAKE_CURRENT_BINARY_DIR}/test_plugins/CLAP/$<CONFIG>"
    TEST_VST3_PLUGINS_COUNT=${vst3_plugins_count}
    TEST_CLAP_PLUGINS_COUNT=${clap_plugins_count}
)
target_compile_definitions(zrythm_test_helpers_lib
  PUBLIC
    TEST_LV2_SEARCH_PATHS="${CMAKE_CURRENT_BINARY_DIR}/test_plugins/lv2/$<CONFIG>"
    # eg-amp, eg-enum, eg-fifths, eg-sampler, cv-state, sigabrt,
    # state-files, test-instrument and broken contain 1 plugin each;
    # eg-amp also holds the float-window amp (2 plugins); pos-probe
    # contains 2; plumbing contains 23; test-instrument.preset contains
    # only a preset (no plugins)
    TEST_LV2_BUNDLES_COUNT=12
    TEST_LV2_PLUGINS_COUNT=35
)

# Ensure test plugins are built before running tests
add_dependencies(zrythm_test_helpers_lib zrythm_test_plugins)

add_subdirectory(integration)

if(ZRYTHM_E2E_TESTS)
  add_subdirectory(e2e)
endif()

if(ZRYTHM_CAPTURE_TOOL)
  add_subdirectory(capture)
endif()
