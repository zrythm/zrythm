// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <filesystem>
#include <fstream>
#include <list>
#include <memory>

#include "utils/io_utils.h"
#include "utils/utf8_string.h"

#include <QByteArray>
#include <QTemporaryDir>
#include <QtEnvironmentVariables>
#include <QtGlobal>

#include "helpers/scoped_env_var.h"

#include "capture/capture_environment.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace zrythm::capture
{

namespace
{

/** @brief Every variable that pin_environment removes. */
constexpr std::array kRemovedVariables{
  "QT_QUICK_BACKEND",
  "QSG_RHI_BACKEND",
  "QSG_RENDER_LOOP",
  "QT_QUICK_CONTROLS_STYLE",
  "QT_QUICK_CONTROLS_FALLBACK_STYLE",
  "QT_QUICK_CONTROLS_CONF",
  "QT_QPA_PLATFORMTHEME",
  "XDG_CURRENT_DESKTOP",
  "DESKTOP_SESSION",
  "QT_SCREEN_SCALE_FACTORS",
  "QT_SCALE_FACTOR_ROUNDING_POLICY",
  "QT_USE_PHYSICAL_DPI",
  "QT_DPI_ADJUSTMENT_POLICY",
};

/** @brief Every variable that pin_environment sets. */
constexpr std::array kSetVariables{
  "QT_QPA_PLATFORM",
  "QT_SCALE_FACTOR",
  "QT_AUTO_SCREEN_SCALE_FACTOR",
  "QT_ENABLE_HIGHDPI_SCALING",
  "QT_FONT_DPI",
  "QSG_DISTANCEFIELD_ANTIALIASING",
  "LANG",
  "LC_ALL",
  "FONTCONFIG_FILE",
  "ZRYTHM_FATAL_DIALOG",
  "ZRYTHM_SKIP_PLUGIN_SCAN",
  "QT_NO_GLIB",
  "HOME",
  "XDG_CONFIG_HOME",
  "XDG_DATA_HOME",
  "XDG_CACHE_HOME",
};

/** @brief Returns the value of @p path as a variable holds it. */
QByteArray
path_value (const std::filesystem::path &path)
{
  return utils::Utf8String::from_path (path).to_qstring ().toUtf8 ();
}

/** @brief The tests of pin_environment. Every variable that the function
 * touches goes back to its value of the test process when a test ends. */
class PinEnvironmentTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    for (const auto * name : kRemovedVariables)
      {
        // The guard records the value of the test process, which it puts
        // back when the test ends
        variables_.emplace_back (name);
        // A value of a desktop must not reach the run
        qputenv (name, "1");
      }
    for (const auto * name : kSetVariables)
      variables_.emplace_back (name);
    state_dir_ = utils::io::make_tmp_dir ();
    directories_ = make_state_directories (
      utils::Utf8String::from_qstring (state_dir_->path ()).to_path ());
  }

  std::list<test_helpers::ScopedEnvVar> variables_;
  std::unique_ptr<QTemporaryDir>        state_dir_;
  StateDirectories                      directories_;
};

TEST_F (PinEnvironmentTest, UsesThePlatformAndTheScaleOfTheGoldenImages)
{
  const auto pinned = pin_environment (directories_, "fonts.conf");

  ASSERT_TRUE (pinned) << pinned.error ().toStdString ();
  EXPECT_EQ (qgetenv ("QT_QPA_PLATFORM"), "xcb");
  EXPECT_EQ (qgetenv ("QT_SCALE_FACTOR"), "1");
  EXPECT_EQ (qgetenv ("QT_AUTO_SCREEN_SCALE_FACTOR"), "0");
  EXPECT_EQ (qgetenv ("QT_ENABLE_HIGHDPI_SCALING"), "0");
  EXPECT_EQ (qgetenv ("QT_FONT_DPI"), "96");
  EXPECT_EQ (qgetenv ("QSG_DISTANCEFIELD_ANTIALIASING"), "gray");
  EXPECT_EQ (qgetenv ("LANG"), "C.UTF-8");
  EXPECT_EQ (qgetenv ("LC_ALL"), "C.UTF-8");
  EXPECT_EQ (qgetenv ("ZRYTHM_FATAL_DIALOG"), "0");
  EXPECT_EQ (qgetenv ("ZRYTHM_SKIP_PLUGIN_SCAN"), "1");
  EXPECT_EQ (qgetenv ("QT_NO_GLIB"), "1");
}

TEST_F (PinEnvironmentTest, RemovesTheVariablesOfTheDesktop)
{
  const auto pinned = pin_environment (directories_, "fonts.conf");

  ASSERT_TRUE (pinned) << pinned.error ().toStdString ();
  for (const auto * name : kRemovedVariables)
    {
      EXPECT_FALSE (qEnvironmentVariableIsSet (name)) << name;
    }
}

TEST_F (PinEnvironmentTest, PointsTheRunAtItsFontConfigurationAndDirectories)
{
  const std::filesystem::path fonts{ "/capture/fonts.conf" };

  const auto pinned = pin_environment (directories_, fonts);

  ASSERT_TRUE (pinned) << pinned.error ().toStdString ();
  EXPECT_EQ (qgetenv ("FONTCONFIG_FILE"), path_value (fonts));
  EXPECT_EQ (qgetenv ("HOME"), path_value (directories_.home));
  EXPECT_EQ (
    qgetenv ("XDG_CONFIG_HOME"), path_value (directories_.home / ".config"));
  EXPECT_EQ (
    qgetenv ("XDG_DATA_HOME"),
    path_value (directories_.home / ".local" / "share"));
  EXPECT_EQ (
    qgetenv ("XDG_CACHE_HOME"), path_value (directories_.home / ".cache"));
  EXPECT_TRUE (std::filesystem::exists (directories_.home));
  EXPECT_TRUE (std::filesystem::exists (directories_.home / ".config"));
  EXPECT_TRUE (std::filesystem::exists (directories_.home / ".local" / "share"));
  EXPECT_TRUE (std::filesystem::exists (directories_.home / ".cache"));
}

TEST_F (PinEnvironmentTest, FailsWhenADirectoryIsNotCreated)
{
  const auto file =
    utils::Utf8String::from_qstring (state_dir_->filePath ("file")).to_path ();
  std::ofstream output{ file };
  output << "a file where the state directory should be";
  output.close ();
  const auto directories = make_state_directories (file);

  const auto pinned = pin_environment (directories, "fonts.conf");

  ASSERT_FALSE (pinned);
  EXPECT_THAT (
    pinned.error ().toStdString (),
    testing::HasSubstr (path_value (file / "home").toStdString ()));
}

TEST (MakeStateDirectories, LiesBelowTheStateDirectory)
{
  const std::filesystem::path state{ "/capture/state" };

  const auto directories = make_state_directories (state);

  EXPECT_EQ (directories.home, state / "home");
  EXPECT_EQ (directories.user_data, state / "user");
  EXPECT_EQ (directories.projects, state / "projects");
}

} // namespace
} // namespace zrythm::capture
