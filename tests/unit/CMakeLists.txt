# SPDX-FileCopyrightText: © 2024-2025 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_subdirectory(utils)
if(ZRYTHM_CAPTURE_TOOL)
  add_subdirectory(capture)
endif()
add_subdirectory(dsp)
add_subdirectory(plugins)
add_subdirectory(structure)
add_subdirectory(commands)
add_subdirectory(undo)
add_subdirectory(services)
add_subdirectory(operations)

add_subdirectory(frontends/gui)
add_subdirectory(frontends/mcp)
add_subdirectory(frontends/scripting)
add_subdirectory(bootstrap)
