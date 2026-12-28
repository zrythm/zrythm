# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

qt_add_executable(zrythm_frontends_gui_qml_unit_tests qml_test_main.cpp)

# The QML tests use the C++ types of these modules through the components
# and the fixtures. The imports give qmllint the type information.
qt_add_qml_module(zrythm_frontends_gui_qml_unit_tests
  URI QmlTests
  VERSION 1.0
  IMPORTS
    TARGET zrythm_arrangement_lib
    TARGET zrythm_bootstrap_lib
    TARGET zrythm_commands_lib
    TARGET zrythm_docking
    TARGET zrythm_dsp_lib
    TARGET zrythm_frontends_gui_lib
    TARGET zrythm_frontends_gui_qml_lib
    TARGET zrythm_frontends_mcp_lib
    TARGET zrythm_operations_lib
    TARGET zrythm_plugins_lib
    TARGET zrythm_style
    TARGET zrythm_structure_project_lib
    TARGET zrythm_structure_scenes_lib
    TARGET zrythm_structure_tracks_lib
    TARGET zrythm_undo_lib
    TARGET zrythm_utils_lib
  SOURCES
    arranger_object_test_fixture.h
    arranger_object_test_fixture.cpp
    project_session_test_fixture.h
    project_session_test_fixture.cpp
    test_utils.h
    test_utils.cpp
)

# The test binary loads the QML tests from this directory when they run.
# The module lists them only so that qmllint checks them: they get no
# bytecode and no qmldir entries.
file(GLOB QML_TEST_FILES
  RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
  CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.qml")
qt_target_qml_sources(zrythm_frontends_gui_qml_unit_tests
  QML_FILES ${QML_TEST_FILES}
  NO_CACHEGEN
  NO_QMLDIR_TYPES
)

target_link_libraries(zrythm_frontends_gui_qml_unit_tests PRIVATE
  Qt6::QuickTest
  ZLIB::ZLIB
  zrythm_arrangement_lib
  zrythm_bootstrap_lib
  zrythm_dsp_lib
  zrythm_frontends_gui_lib
  zrythm_frontends_mcp_lib
  zrythm_project_test_helpers_lib
  zrythm_services_lib
  zrythm_utils_lib
)

target_include_directories(zrythm_frontends_gui_qml_unit_tests PRIVATE
  "${CMAKE_SOURCE_DIR}/tests"
)

target_compile_definitions(zrythm_frontends_gui_qml_unit_tests PRIVATE
  QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)

# Qt Quick Test always shows a window and waits for it to become exposed.
# On headless CI (Windows Session 0, etc.) the expose event never arrives
# and the test hangs until the ctest timeout. The offscreen QPA plugin
# treats windows as exposed immediately.
# See https://doc.qt.io/qt-6/qtquicktest-index.html
add_test(
  NAME zrythm_frontends_gui_qml_unit_tests
  COMMAND zrythm_frontends_gui_qml_unit_tests -platform offscreen
)

if(WIN32)
  add_dependencies(zrythm_frontends_gui_qml_unit_tests zrythm)

  add_custom_command(TARGET zrythm_frontends_gui_qml_unit_tests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:zrythm_frontends_gui_qml_unit_tests> $<TARGET_FILE_DIR:zrythm_frontends_gui_qml_unit_tests>
    COMMAND_EXPAND_LISTS
  )

  # DLLs are copied next to the exe (above), so Qt resolves plugin and QML
  # paths relative to that directory rather than the real Qt installation.
  # Point Qt back at the installation so it finds the offscreen plugin and
  # Qt-provided QML modules (e.g. QtTest) that `zrythm` doesn't deploy.
  set_tests_properties(zrythm_frontends_gui_qml_unit_tests PROPERTIES
    ENVIRONMENT "QT_PLUGIN_PATH=${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS};QML_IMPORT_PATH=${QT6_INSTALL_PREFIX}/${QT6_INSTALL_QML}"
  )
endif()
