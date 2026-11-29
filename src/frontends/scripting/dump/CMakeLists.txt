# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

# Writes the definition files of the operations (doc/dev/scripting_frontend.md)
add_executable(zrythm-operation-dump
  main.cpp
)
target_link_libraries(zrythm-operation-dump PRIVATE
  zrythm_frontends_scripting_lib
)
set_target_properties(zrythm-operation-dump PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)
