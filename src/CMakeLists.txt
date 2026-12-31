# SPDX-FileCopyrightText: © 2019-2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

qt_add_library(zrythm_frontends_gui_lib STATIC)

# each executable/library has its own subdirectory
add_subdirectory(utils)
add_subdirectory(dsp)
add_subdirectory(plugins)
add_subdirectory(structure)
add_subdirectory(commands)
add_subdirectory(undo)
add_subdirectory(services)
add_subdirectory(operations)
add_subdirectory(frontends/mcp)
add_subdirectory(frontends/scripting)
add_subdirectory(bootstrap)

target_include_directories(zrythm_frontends_gui_lib
  PUBLIC
    # C++ headers in QML modules must be available as toplevel includes
    # https://bugreports.qt.io/browse/QTBUG-87221
    ${CMAKE_CURRENT_SOURCE_DIR}/frontends/gui/backend
)

# create a plugin so that types get exposed to QML
# Note: this needs to be in the same directory as the qt_add_library() call
qt_add_qml_module(zrythm_frontends_gui_lib
  URI ZrythmGui
  VERSION 1.0
  DEPENDENCIES
    QtCore # Needed for QAbstractItemModel-derived types
    QtQuick # Needed for value types like QColor used in Q_PROPERTY declarations
    CanvasPainter # This has no effect at the moment
  IMPORTS
    QtQuick # For QColor and other value types referenced by Q_PROPERTY declarations
    TARGET zrythm_utils_lib
    TARGET zrythm_dsp_lib
    TARGET zrythm_bootstrap_lib
    TARGET zrythm_arrangement_lib
    TARGET zrythm_structure_scenes_lib
    TARGET zrythm_structure_tracks_lib
    TARGET zrythm_structure_project_lib
    TARGET zrythm_plugins_lib
    TARGET zrythm_commands_lib
    TARGET zrythm_undo_lib
    TARGET zrythm_operations_lib
    TARGET zrythm_frontends_mcp_lib
  OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/ZrythmGui
)
set_target_properties(zrythm_frontends_gui_libplugin PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)

add_subdirectory(frontends/gui)
add_subdirectory(frontends/headless)

target_sources(zrythm_frontends_gui_lib PRIVATE globals.cpp)
if(MSVC)
  # some files are too big - this increases the section limit in object files
  target_compile_options(zrythm_frontends_gui_lib PRIVATE /bigobj)
endif()

if(WIN32)
  # There are problems if added to zrythm_srcs directly
  target_sources(zrythm_frontends_gui_lib PRIVATE ${win_res})
endif()

set_target_properties(zrythm_frontends_gui_lib PROPERTIES
  OUTPUT_NAME zrythm_frontends_gui_lib
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
  VERIFY_INTERFACE_HEADER_SETS ${ZRYTHM_VERIFY_INTERFACE_HEADER_SETS}
)
target_compile_definitions(zrythm_frontends_gui_lib PRIVATE $<$<BOOL:${ZRYTHM_DEBUG_QML}>:QT_QML_DEBUG>)
target_link_libraries(zrythm_frontends_gui_lib
  PUBLIC
    zrythm_bootstrap_lib
    zrythm_frontends_mcp_lib
    zrythm_frontends_scripting_lib
    zrythm_operations_lib
    zrythm_services_lib
    zrythm_structure_project_lib
    zrythm_undo_lib
    zrythm::include_dirs
    zrythm::all_compile_options
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Qml
    Qt6::Concurrent
    Qt6::CanvasPainter
    Qt6::GuiPrivate
)
zrythm_target_reuse_precompile_headers(zrythm_frontends_gui_lib zrythm_undo_lib)

# libX11 for the X11 plugin host window (native plugin embedding on
# GNU/Linux); already a runtime requirement via JUCE (which dlopens it)
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(X11 REQUIRED)
  target_link_libraries(zrythm_frontends_gui_lib PRIVATE X11::X11)
endif ()

# add resource file with icon
if(WIN32)
  set(_rc_file "${CMAKE_CURRENT_BINARY_DIR}/app_icon.rc")
  file(WRITE ${_rc_file} "IDI_ICON1 ICON \"${ZRYTHM_ICO_FILE}\"\n")
  target_sources(zrythm PRIVATE ${_rc_file})
endif()

target_sources(zrythm PRIVATE main.cpp)
# Qt ships the SVG image format plugin with Qt Svg. The executable links
# the module so that the deployment tools ship the plugin.
target_link_libraries(zrythm PRIVATE
  zrythm_frontends_gui_lib
  zrythm_frontends_gui_qml_lib
  Qt6::Svg
)
zrythm_target_reuse_precompile_headers(zrythm zrythm_frontends_gui_lib)

if(OS_GNU)
  add_dependencies(zrythm appdata-xml desktop-file)
endif()

if(WIN32)
  if(MSVC)
    target_link_options(zrythm PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
  endif()
endif()

# FIXME: temporarily disabled - not currently used and causes Windows PCH memory issues
# add_subdirectory(engine-process)
add_dependencies(zrythm plugin-scanner)

install(
  TARGETS
    zrythm
    zrythm-headless
  RUNTIME
    COMPONENT Runtime
    # put helper executables inside the main zrythm app bundle on MacOS
    DESTINATION $<IF:$<PLATFORM_ID:Darwin>,$<TARGET_BUNDLE_DIR_NAME:zrythm>/Contents/MacOS,${CMAKE_INSTALL_BINDIR}>
  BUNDLE
    COMPONENT Runtime
    DESTINATION .
  LIBRARY
    COMPONENT Runtime
    NAMELINK_COMPONENT Development
  ARCHIVE
    COMPONENT Development
    DESTINATION lib/static
  FILE_SET HEADERS
    COMPONENT Development
)

if(APPLE)
  # The plugin scanner is an app bundle nested in the app bundle's Helpers
  # directory.
  install(
    TARGETS plugin-scanner
    RUNTIME
      COMPONENT Runtime
      DESTINATION $<TARGET_BUNDLE_DIR_NAME:zrythm>/${ZRYTHM_PLUGIN_SCANNER_BUNDLE_DIR}/Contents/MacOS
  )
  install(
    FILES "${ZRYTHM_PLUGIN_SCANNER_INFO_PLIST}"
    COMPONENT Runtime
    DESTINATION $<TARGET_BUNDLE_DIR_NAME:zrythm>/${ZRYTHM_PLUGIN_SCANNER_BUNDLE_DIR}/Contents
    RENAME Info.plist
  )
else()
  install(
    TARGETS plugin-scanner
    RUNTIME
      COMPONENT Runtime
      DESTINATION ${CMAKE_INSTALL_BINDIR}
  )
endif()

if(MSVC)
  set(_targets_to_install_pdb_for zrythm plugin-scanner zrythm-headless)
  foreach(_target ${_targets_to_install_pdb_for})
    install(
      FILES $<TARGET_PDB_FILE:${_target}>
      COMPONENT Runtime
      DESTINATION ${CMAKE_INSTALL_BINDIR}
      CONFIGURATIONS Debug RelWithDebInfo
    )
  endforeach()
endif()
