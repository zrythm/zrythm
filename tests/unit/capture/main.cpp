// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

/**
 * @file
 * The unit tests of the capture tool.
 *
 * Before the tests run, main() sets FONTCONFIG_FILE to tests/capture/fonts.conf,
 * the font configuration that the capture tool pins for its figures.
 */

#include <QByteArray>
#include <QtEnvironmentVariables>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

int
main (int argc, char ** argv)
{
  qputenv (
    "FONTCONFIG_FILE",
    QByteArrayLiteral (ZRYTHM_CAPTURE_SOURCE_DIR "/fonts.conf"));
  ::testing::InitGoogleMock (&argc, argv);
  return RUN_ALL_TESTS ();
}
