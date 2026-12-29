# SPDX-FileCopyrightText: © 2021, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/custom.css
    COMMAND ${SASS_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/custom_css.scss ${CMAKE_CURRENT_BINARY_DIR}/custom.css
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/custom_css.scss
    COMMENT "Building custom.css"
)

set(copied_css_files)
foreach(css_file selectors.css notices.css)
  add_custom_command(
      OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${css_file}
      COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_CURRENT_SOURCE_DIR}/${css_file}
        ${CMAKE_CURRENT_BINARY_DIR}/${css_file}
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${css_file}
  )
  list(APPEND copied_css_files ${CMAKE_CURRENT_BINARY_DIR}/${css_file})
endforeach()

add_custom_target(custom_css_target
    DEPENDS
      ${CMAKE_CURRENT_BINARY_DIR}/custom.css
      ${copied_css_files}
)
