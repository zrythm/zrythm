# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

# The parts of the capture tool that need no application: the figure
# definitions, the environment of a run, the image operations and the
# comparison with the golden images. The unit tests of the tool link this
# library and the GUI library for the font of the callouts.
add_library(zrythm_capture_lib STATIC)

target_sources(zrythm_capture_lib
  PRIVATE
    capture/capture_environment.cpp
    capture/capture_messages.h
    capture/figure_check.cpp
    capture/figure_definition.cpp
    capture/figure_image.cpp
  PUBLIC
    FILE_SET HEADERS
    FILES
      capture/capture_environment.h
      capture/figure_check.h
      capture/figure_definition.h
      capture/figure_image.h
)

target_link_libraries(zrythm_capture_lib
  PUBLIC
    Qt6::Quick
    ZLIB::ZLIB
    zrythm_utils_lib
)
target_include_directories(zrythm_capture_lib
  PUBLIC
    "${CMAKE_SOURCE_DIR}/tests"
)
set_target_properties(zrythm_capture_lib PROPERTIES
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
  VERIFY_INTERFACE_HEADER_SETS ${ZRYTHM_VERIFY_INTERFACE_HEADER_SETS}
)

# The capture tool. The executable has two roles: without
# --capture-one it runs every figure in a child process of its own and
# compares the images, and with --capture-one it is that child, which
# runs the real application for one figure.
qt_add_executable(zrythm-capture
  main.cpp
  capture/app_capture.cpp
  capture/app_capture.h
)

target_link_libraries(zrythm-capture PRIVATE
  Qt6::Svg
  Qt6::Test
  zrythm_capture_lib
  zrythm_frontends_gui_lib
  zrythm_frontends_gui_qml_lib
)

target_compile_definitions(zrythm-capture PRIVATE
  ZRYTHM_CAPTURE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  ZRYTHM_CAPTURE_MANUAL_DIR="${CMAKE_BINARY_DIR}/doc/user/_static/img"
)

zrythm_target_reuse_precompile_headers(zrythm-capture zrythm_frontends_gui_lib)

# The executable runs the application, so it loads the QML files that the
# static module Zrythm holds. The module of the executable imports that
# module, which adds its build directory to the QML import paths of the
# executable. The QML import scan of an executable covers the source
# directory of the executable alone, so the directory that holds the QML
# files of the application is an extra root path of the scan. The scan
# decides which static QML plugins the executable links.
qt_add_qml_module(zrythm-capture
  URI ZrythmCapture
  VERSION 1.0
  IMPORTS
    TARGET zrythm_frontends_gui_qml_lib
)
set_target_properties(zrythm-capture PROPERTIES
  QT_QML_IMPORT_SCANNER_EXTRA_ROOT_PATHS
    "${CMAKE_SOURCE_DIR}/src/frontends/gui"
)

# The application starts the plugin scanner when a scan runs
add_dependencies(zrythm-capture plugin-scanner)

# The images of the manual are made by the tool and are not stored in git.
# The manual reads them from its image directory in the build tree, so the
# rule below writes them there before the manual is built. The wrapper
# script runs under Xvfb, so the rule exists on GNU/Linux alone.
if(OS_GNU)
  set(manual_image_dir "${CMAKE_BINARY_DIR}/doc/user/_static/img")
  file(GLOB_RECURSE figure_definitions CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/figures/*.json")
  file(GLOB_RECURSE figure_scripts CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/figures/*.js")
  file(GLOB_RECURSE figure_goldens CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/goldens/*.png")
  # The image of a figure is a rule output, so the name of the image is
  # read when CMake configures. A definition whose image name changes
  # must configure again.
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${figure_definitions})
  set(manual_images)
  foreach(definition IN LISTS figure_definitions)
    file(READ "${definition}" definition_text)
    string(JSON manual_file ERROR_VARIABLE error GET "${definition_text}" "manual")
    if(NOT error)
      list(APPEND manual_images "${manual_image_dir}/${manual_file}")
    endif()
  endforeach()

  if(manual_images)
    add_custom_command(
      OUTPUT ${manual_images}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/capture_manual_figures.sh"
        "${CMAKE_BINARY_DIR}" "${manual_image_dir}"
      # The tool keeps the bytes of an image that is already correct, so
      # the touch command makes every output newer than the rule
      COMMAND "${CMAKE_COMMAND}" -E touch ${manual_images}
      DEPENDS zrythm-capture ${figure_definitions} ${figure_scripts}
        ${figure_goldens} "${CMAKE_CURRENT_SOURCE_DIR}/fonts.conf"
        "${CMAKE_CURRENT_SOURCE_DIR}/capture_manual_figures.sh"
      COMMENT "Capturing the figures of the manual"
      VERBATIM
    )
    add_custom_target(manual_figures DEPENDS ${manual_images})
  endif()
endif()
