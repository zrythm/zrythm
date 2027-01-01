// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <expected>
#include <filesystem>
#include <system_error>
#include <utility>

#include "utils/utf8_string.h"

#include <QString>
#include <QtEnvironmentVariables>
#include <QtGlobal>

#include "capture/capture_environment.h"

namespace zrythm::capture
{

namespace
{

using namespace Qt::StringLiterals;

/** @brief Returns @p path as text, for a message. */
QString
describe_path (const std::filesystem::path &path)
{
  return utils::Utf8String::from_path (path).to_qstring ();
}

/** @brief Returns the text of an error of the file system. */
QString
describe_error (const std::error_code &error)
{
  return utils::Utf8String::from_utf8_encoded_string (error.message ())
    .to_qstring ();
}

/**
 * @brief Creates @p directory and the directories on the way to it.
 *
 * @return Nothing, or the reason when the directory was not created.
 */
std::expected<void, QString>
make_directory (const std::filesystem::path &directory)
{
  std::error_code error;
  std::filesystem::create_directories (directory, error);
  if (error)
    {
      return std::unexpected (u"The directory %1 was not created: %2"_s.arg (
        describe_path (directory), describe_error (error)));
    }
  return {};
}

/** @brief Sets @p name to the text of @p path. */
void
put_path (const char * name, const std::filesystem::path &path)
{
  qputenv (name, utils::Utf8String::from_path (path).to_qstring ().toUtf8 ());
}

} // namespace

StateDirectories
make_state_directories (const std::filesystem::path &state_dir)
{
  const auto home = state_dir / "home";
  return StateDirectories{
    .home = home,
    .user_data = state_dir / "user",
    .projects = state_dir / "projects",
  };
}

std::expected<void, QString>
pin_environment (
  const StateDirectories      &directories,
  const std::filesystem::path &fontconfig_file)
{
  qputenv ("QT_QPA_PLATFORM", "xcb");
  qunsetenv ("QT_QUICK_BACKEND");
  qunsetenv ("QSG_RHI_BACKEND");
  qunsetenv ("QSG_RENDER_LOOP");
  qunsetenv ("QT_QUICK_CONTROLS_STYLE");
  qunsetenv ("QT_QUICK_CONTROLS_FALLBACK_STYLE");
  qunsetenv ("QT_QUICK_CONTROLS_CONF");
  qunsetenv ("QT_QPA_PLATFORMTHEME");
  qunsetenv ("XDG_CURRENT_DESKTOP");
  qunsetenv ("DESKTOP_SESSION");
  // A scale of the screen, of the fonts or of the device pixel ratio
  // changes the size of every pixel of the capture
  qputenv ("QT_SCALE_FACTOR", "1");
  qunsetenv ("QT_SCREEN_SCALE_FACTORS");
  qputenv ("QT_AUTO_SCREEN_SCALE_FACTOR", "0");
  qputenv ("QT_ENABLE_HIGHDPI_SCALING", "0");
  qunsetenv ("QT_SCALE_FACTOR_ROUNDING_POLICY");
  qunsetenv ("QT_USE_PHYSICAL_DPI");
  qunsetenv ("QT_DPI_ADJUSTMENT_POLICY");
  qputenv ("QT_FONT_DPI", "96");
  // The text of Qt Quick has gray edges: its pixels have no color
  // fringes, and the mode is the same under every graphics API
  qputenv ("QSG_DISTANCEFIELD_ANTIALIASING", "gray");
  qputenv ("LANG", "C.UTF-8");
  qputenv ("LC_ALL", "C.UTF-8");
  put_path ("FONTCONFIG_FILE", fontconfig_file);
  qputenv ("ZRYTHM_FATAL_DIALOG", "0");
  qputenv ("ZRYTHM_SKIP_PLUGIN_SCAN", "1");
  qputenv ("QT_NO_GLIB", "1");

  const auto paths = std::array{
    std::pair{ "HOME",            directories.home                      },
    std::pair{ "XDG_CONFIG_HOME", directories.home / ".config"          },
    std::pair{ "XDG_DATA_HOME",   directories.home / ".local" / "share" },
    std::pair{ "XDG_CACHE_HOME",  directories.home / ".cache"           },
  };
  for (const auto &[name, path] : paths)
    {
      if (const auto made = make_directory (path); !made)
        return std::unexpected (made.error ());
      put_path (name, path);
    }
  return {};
}

} // namespace zrythm::capture
