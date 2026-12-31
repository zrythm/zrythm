# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

# Miscellaneous target helpers.

# Disables all compiler warnings for the given target (used for third-party
# code or generated code that we don't control).
function (zrythm_target_disable_warnings target)
  target_compile_options(${target} PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/w>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-w>
  )
endfunction ()

# Reuses the precompiled header artifact of SOURCE_TARGET for TARGET.
# Does nothing when precompiled headers are disabled globally, so that
# PCH-disabled configurations do not warn that the reuse is ignored.
function (zrythm_target_reuse_precompile_headers target source_target)
  if(NOT CMAKE_DISABLE_PRECOMPILE_HEADERS)
    target_precompile_headers(${target} REUSE_FROM ${source_target})
  endif ()
endfunction ()
