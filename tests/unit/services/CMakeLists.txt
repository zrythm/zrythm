# SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
# SPDX-License-Identifier: LicenseRef-ZrythmLicense

add_executable(zrythm_services_unit_tests
  clipboard_test.cpp
)

set_target_properties(zrythm_services_unit_tests PROPERTIES
  AUTOMOC ON
  UNITY_BUILD ${ZRYTHM_UNITY_BUILD}
)

target_link_libraries(zrythm_services_unit_tests PRIVATE
  GTest::gmock_main
  zrythm_services_lib
  zrythm_test_helpers_lib
  zrythm_test_warning_suppressions_link_last
)

zrythm_discover_tests(zrythm_services_unit_tests)
