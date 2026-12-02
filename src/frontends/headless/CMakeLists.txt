# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

# The host without a display: a console program on a QCoreApplication
# that links the bootstrap only
add_executable(zrythm-headless
  main.cpp
  headless_host.h
  headless_host.cpp
)

target_link_libraries(zrythm-headless PRIVATE
  zrythm_bootstrap_lib
)
