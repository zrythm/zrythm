// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <filesystem>

#include "plugins/out_of_process_scanner.h"

#include <gtest/gtest.h>

namespace zrythm::plugins::discovery
{
namespace
{

TEST (OutOfProcessScannerTest, ScannerOutsideBundleIsNextToTheExecutable)
{
  EXPECT_EQ (
    get_plugin_scanner_executable_path (u8"/opt/zrythm/bin/zrythm"),
    std::filesystem::path (u8"/opt/zrythm/bin/plugin-scanner"));
}

TEST (OutOfProcessScannerTest, ScannerInsideBundleIsNestedInTheHostBundle)
{
  EXPECT_EQ (
    get_plugin_scanner_executable_path (
      u8"/Applications/Zrythm.app/Contents/MacOS/zrythm"),
    std::filesystem::path (
      u8"/Applications/Zrythm.app/Contents/Helpers/plugin-scanner.app/"
      u8"Contents/MacOS/plugin-scanner"));
}

} // namespace
} // namespace zrythm::plugins::discovery
