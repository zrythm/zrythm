# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

qt_add_library(zrythm_bootstrap_lib STATIC)

target_sources(zrythm_bootstrap_lib
  PRIVATE
    app_scope.h
)

set_target_properties(zrythm_bootstrap_lib PROPERTIES
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
)

target_link_libraries(zrythm_bootstrap_lib
  PUBLIC
    zrythm_utils_lib
    zrythm::include_dirs
    zrythm::all_compile_options
)
