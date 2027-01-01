# SPDX-FileCopyrightText: © 2019-2020, 2024, 2026, 2027 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

if(NOT ZRYTHM_USER_MANUAL)
  return()
endif()

find_program(SPHINX_BUILD_EXECUTABLE NAMES "sphinx-build" "sphinx-build-3" REQUIRED)
find_program(SPHINX_INTL_EXECUTABLE "sphinx-intl" REQUIRED)
find_program(SASS_EXECUTABLE "sass" REQUIRED)

if(NOT SPHINX_BUILD_EXECUTABLE OR NOT SPHINX_INTL_EXECUTABLE OR NOT SASS_EXECUTABLE)
  message(FATAL_ERROR "sphinx-build/sphinx-intl/sass not found - user manual cannot be built")
endif()

# Construct the paths based on the Gettext installation directory
get_filename_component(GETTEXT_BIN_DIR ${GETTEXT_MSGMERGE_EXECUTABLE} DIRECTORY)

set(MSGATTRIB_EXECUTABLE ${GETTEXT_BIN_DIR}/msgattrib)
set(MSGUNIQ_EXECUTABLE ${GETTEXT_BIN_DIR}/msguniq)
set(MSGGREP_EXECUTABLE ${GETTEXT_BIN_DIR}/msggrep)

find_program(MSGATTRIB_EXECUTABLE msgattrib REQUIRED)
find_program(MSGUNIQ_EXECUTABLE msguniq REQUIRED)
find_program(MSGGREP_EXECUTABLE msggrep REQUIRED)

set(SPHINX_BUILDDIR ${CMAKE_CURRENT_BINARY_DIR}/_build)
set(SPHINX_BUILD_OPTS)
if(ZRYTHM_STRICT_SPHINX_OPTS)
  set(SPHINX_BUILD_OPTS -E -W -T)
endif()

# Directory under each language that this build is published to
set(ZRYTHM_MANUAL_SLOT "next" CACHE STRING
  "Directory under each language that the built manual is published to")

# Base URL that the built manual is published at
set(ZRYTHM_MANUAL_BASE_URL "https://manual.zrythm.org/" CACHE STRING
  "Base URL that the built manual is published at")

# Version that the built manual shows instead of the version of the
# sources
set(ZRYTHM_MANUAL_VERSION "" CACHE STRING
  "Version that the built manual shows instead of the version of the sources")

if(ZRYTHM_MANUAL_VERSION)
  string(REGEX MATCH "^v([0-9]+)\\.([0-9]+)" _ "${ZRYTHM_MANUAL_VERSION}")
  if(NOT CMAKE_MATCH_1)
    message(FATAL_ERROR
      "ZRYTHM_MANUAL_VERSION must start with a version such as v1.0, "
      "got '${ZRYTHM_MANUAL_VERSION}'")
  endif()
  set(ZRYTHM_VERSION_STRING_FULL "${ZRYTHM_MANUAL_VERSION}")
  set(ZRYTHM_VERSION_MAJOR "${CMAKE_MATCH_1}")
  set(ZRYTHM_VERSION_MINOR "${CMAKE_MATCH_2}")
endif()

# Language codes and names as a Python list for conf.py
set(manual_languages)
foreach(lang_pair ${language_mappings})
  string(REPLACE "/" ";" lang_list ${lang_pair})
  list(GET lang_list 0 lang_code)
  list(GET lang_list 1 lang_name)
  list(APPEND manual_languages "('${lang_code}', '${lang_name}')")
endforeach()
string(JOIN ", " manual_languages ${manual_languages})

set(html_templates
  partials/announcement.html
  partials/selectors.html
  notfound/404.html
)

add_subdirectory(locale)

set(src_rst_files
  index.rst
  appendix/environment.rst
  appendix/files-and-directories.rst
  appendix/gnu-free-documentation-license.rst
  appendix/intro.rst
  chords-and-scales/chord-pad.rst
  chords-and-scales/chord-track.rst
  chords-and-scales/intro.rst
  clip-launcher/intro.rst
  clip-launcher/playback.rst
  clip-launcher/scenes-and-slots.rst
  configuration/device-setup.rst
  configuration/intro.rst
  configuration/preferences.rst
  configuration/shortcuts.rst
  contributing/intro.rst
  contributing/overview.rst
  contributing/reporting-bugs.rst
  credits/intro.rst
  editing/audio-editor.rst
  editing/automation-editor.rst
  editing/chord-editor.rst
  editing/clip-operations.rst
  editing/clips.rst
  editing/common-operations.rst
  editing/edit-tools.rst
  editing/editors.rst
  editing/intro.rst
  editing/piano-roll.rst
  editing/snap-grid.rst
  editing/timeline.rst
  exporting/audio-and-midi.rst
  exporting/intro.rst
  getting-started/faq.rst
  getting-started/getting-plugins.rst
  getting-started/intro.rst
  getting-started/installation.rst
  getting-started/running-zrythm.rst
  getting-started/system-requirements.rst
  glossary/intro.rst
  invoking-from-command-line/intro.rst
  mixing/intro.rst
  mixing/mixer.rst
  mixing/monitor-section.rst
  mixing/routing.rst
  mixing/signal-flow.rst
  modular-panel/connections.rst
  modular-panel/intro.rst
  modular-panel/racks-and-modulators.rst
  playback-and-recording/bpm-and-time-signatures.rst
  playback-and-recording/intro.rst
  playback-and-recording/loop-points-and-markers.rst
  playback-and-recording/recording.rst
  playback-and-recording/timebase.rst
  playback-and-recording/transport-controls.rst
  plugins-files/intro.rst
  plugins-files/audio-midi-files/file-browser.rst
  plugins-files/audio-midi-files/overview.rst
  plugins-files/plugins/inspector-page.rst
  plugins-files/plugins/plugin-browser.rst
  plugins-files/plugins/plugin-slots.rst
  plugins-files/plugins/plugin-types.rst
  plugins-files/plugins/plugin-window.rst
  plugins-files/plugins/scanning.rst
  projects/creating-projects.rst
  projects/intro.rst
  projects/opening-projects.rst
  projects/project-folder.rst
  projects/saving-projects.rst
  scripting/intro.rst
  scripting/overview.rst
  scripting/scripts.rst
  scripting/mcp-server.rst
  theming/intro.rst
  theming/overview.rst
  tracks/automation.rst
  tracks/channel-sends.rst
  tracks/inspector-page.rst
  tracks/intro.rst
  tracks/track-types.rst
  tracks/creating-tracks.rst
  tracks/overview.rst
  tracks/track-lanes.rst
  tracks/track-operations.rst
  tracks/tracklist.rst
  zrythm-interface/intro.rst
  zrythm-interface/main-toolbar.rst
  zrythm-interface/menus.rst
  zrythm-interface/notifications.rst
  zrythm-interface/overview.rst
  zrythm-interface/panels.rst
  zrythm-interface/status-bar.rst
  zrythm-interface/transport-bar.rst
)

set(built_rst_files)
foreach(src_rst_file ${src_rst_files})
  configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/${src_rst_file}
    ${CMAKE_CURRENT_BINARY_DIR}/${src_rst_file}
    @ONLY
  )
  list(APPEND built_rst_files ${CMAKE_CURRENT_BINARY_DIR}/${src_rst_file})
endforeach()

# The pages of the operations reference are generated from the registry
# dump of the operations (data/scripting/operations.json, written by
# zrythm-operation-dump) into scripting/ of the build directory
set(operations_reference_dir ${CMAKE_CURRENT_BINARY_DIR}/scripting)
set(operations_reference_stamp ${operations_reference_dir}/api.stamp)
add_custom_command(
  OUTPUT ${operations_reference_stamp}
  COMMAND ${CMAKE_COMMAND} -E rm -rf ${operations_reference_dir}/api
  COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/gen_operations_reference.py
    ${CMAKE_CURRENT_SOURCE_DIR}/../../data/scripting/operations.json
    ${operations_reference_dir}
  COMMAND ${CMAKE_COMMAND} -E touch ${operations_reference_stamp}
  DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/gen_operations_reference.py
    ${CMAKE_CURRENT_SOURCE_DIR}/../../data/scripting/operations.json
  COMMENT "Generating the pages of the operations reference"
  VERBATIM
)
add_custom_target(operations_reference
  DEPENDS ${operations_reference_stamp}
)

set(built_html_templates)
foreach(html_template ${html_templates})
  configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/_templates/${html_template}
    ${CMAKE_CURRENT_BINARY_DIR}/_templates/${html_template}
    COPYONLY
  )
  list(APPEND built_html_templates ${CMAKE_CURRENT_BINARY_DIR}/_templates/${html_template})
endforeach()

add_subdirectory(_static)

configure_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/conf.py.in
  ${CMAKE_CURRENT_BINARY_DIR}/conf.py
  @ONLY
)

# Create targets for each lang/format combination
set(HTML_MANUALS)
set(SINGLEHTML_MANUALS)
foreach(LANG ${locales_list})
  foreach(FORMAT devhelp html singlehtml latex epub)
    set(NAME ${FORMAT}-manual-${LANG})
    set(OUTPUT_DIR ${SPHINX_BUILDDIR}/${LANG}/${FORMAT})

    add_custom_target(${NAME}
      BYPRODUCTS ${OUTPUT_DIR}
      # COMMAND ${CMAKE_COMMAND} -E make_directory ${OUTPUT_DIR}
      COMMAND ${SPHINX_BUILD_EXECUTABLE}
        ${SPHINX_BUILD_OPTS}
        -D "language=${LANG}"
        -b "${FORMAT}" "${CMAKE_CURRENT_BINARY_DIR}"
        "${OUTPUT_DIR}"
      DEPENDS custom_css_target copy_locales_targets
      SOURCES ${built_rst_files} ${built_html_templates} ${CMAKE_CURRENT_BINARY_DIR}/conf.py
    )
    add_dependencies(${NAME} operations_reference)

    # The target reads the images of the figures from the image directory of
    # the manual in the build tree, where the target manual_figures of the
    # capture tool writes them.
    if(ZRYTHM_MANUAL_FIGURES AND TARGET manual_figures)
      add_dependencies(${NAME} manual_figures)
    endif()

    if(FORMAT STREQUAL "html")
      list(APPEND HTML_MANUALS ${NAME})
    elseif(FORMAT STREQUAL "singlehtml")
      list(APPEND SINGLEHTML_MANUALS ${NAME})
    endif()

    if(ZRYTHM_USER_MANUAL)
      install(CODE "
        if(EXISTS \"${OUTPUT_DIR}\")
          file(INSTALL DESTINATION \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DOCDIR}\" TYPE DIRECTORY FILES \"${OUTPUT_DIR}\")
        endif()
      ")
    endif()
  endforeach()
endforeach()

# Link check
add_custom_target(sphinx_linkcheck
  COMMAND ${SPHINX_BUILD_EXECUTABLE} -b linkcheck
    ${SPHINX_BUILD_OPTS}
    ${CMAKE_CURRENT_BINARY_DIR}
    ${SPHINX_BUILDDIR}/linkcheck
  DEPENDS ${HTML_MANUALS}
)

# Generate POT files (in the build directory)
#
# Note that the .pot files are not saved in git.
# They are only created temporarily and used to update the .po files.
add_custom_target(manual_gettext_gen_pot
  COMMAND ${SPHINX_BUILD_EXECUTABLE}
    -M gettext "${CMAKE_CURRENT_BINARY_DIR}" "${SPHINX_BUILDDIR}"
  DEPENDS ${built_rst_files}
)
add_dependencies(manual_gettext_gen_pot operations_reference)

# Update PO files
foreach(LANG ${locales_list})
  if(NOT ${LANG} STREQUAL "en")
    set(PO_FILE ${CMAKE_CURRENT_SOURCE_DIR}/locale/${LANG}/LC_MESSAGES/zrythm-manual.po)

    add_custom_target(${LANG}-intl-update
      COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_SOURCE_DIR}/locale/${LANG}/LC_MESSAGES
      COMMAND ${MSGUNIQ_EXECUTABLE} --use-first --output=${PO_FILE} ${PO_FILE} || true
      COMMAND ${MSGATTRIB_EXECUTABLE} --clear-obsolete --output=${PO_FILE} ${PO_FILE} || true
      COMMAND ${SPHINX_INTL_EXECUTABLE} update -p
        ${SPHINX_BUILDDIR}/gettext
        -l ${LANG}
        -d ${CMAKE_CURRENT_SOURCE_DIR}/locale
      DEPENDS manual_gettext_gen_pot
    )

    list(APPEND SPHINX_INTL_UPDATE_TARGETS ${LANG}-intl-update)
  endif()
endforeach()

add_custom_target(manual_gettext_post
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/post_process_po.py
    "${CMAKE_CURRENT_SOURCE_DIR}" "${MSGGREP_EXECUTABLE}"
  DEPENDS ${SPHINX_INTL_UPDATE_TARGETS}
)

# Bundle manual
add_custom_target(manual_bundle
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/bundle_manual.sh
    "${locales_str}"
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}/_rendered"
    "${SPHINX_BUILDDIR}"
    "${CMAKE_CURRENT_BINARY_DIR}/bundled_manual.zip"
    "${CMAKE_CURRENT_BINARY_DIR}/bundled_manual.temp"
    "${ZRYTHM_MANUAL_SLOT}"
  DEPENDS manual_gettext_post ${HTML_MANUALS} ${SINGLEHTML_MANUALS}
)

add_custom_target(manual_gettext
  DEPENDS manual_gettext_post
)

# The gettext run reads the images of the manual, like the format targets
if(ZRYTHM_MANUAL_FIGURES AND TARGET manual_figures)
  add_dependencies(manual_gettext_gen_pot manual_figures)
endif()

add_custom_target(manual_help
  COMMAND ${SPHINX_BUILD_EXECUTABLE} -M help
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}"
)
