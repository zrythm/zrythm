// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <memory>

#include "bootstrap/command_line.h"
#include "engine/control_room.h"

#include <QObject>

/**
 * @addtogroup bootstrap
 *
 * @{
 */

namespace zrythm::utils
{
class AppSettings;
class UserDirectories;
}

class DirectoryManager;

namespace zrythm::frontends::scripting
{
class ScriptService;
}

namespace zrythm::bootstrap
{

class AppScope;
class PluginManager;

/**
 * @brief The objects a host needs before it runs, and the services that
 * need no user interface.
 *
 * The core verifies the installation, makes the user directories of the
 * command line, starts the log and owns the settings, the directory
 * manager, the application scope, the control room, the plugin manager,
 * the script service, the JUCE message thread and the bridge that
 * dispatches the JUCE events inside the event loop of the host.
 * Everything it owns dies with the core. The accessors hand out mutable
 * references: a host and its objects use the services directly.
 *
 * A host creates the core after it parsed its command line: the parser
 * ends the process for --help and --version without destroying
 * objects.
 *
 * A host creates and destroys the core on the thread that runs its
 * event loop: that thread becomes the JUCE message thread and
 * dispatches the JUCE events.
 */
class ApplicationCore final : public QObject
{
  Q_OBJECT

public:
  /**
   * @param request The command line of the host.
   * @param rt_faders_provider Returns the channel faders the control room
   *   scans for Listen state during each processing cycle.
   * @param parent Parent object.
   *
   * @throw ZrythmException When the installation is incomplete, the user
   *   data directory cannot be used, a location cannot be given, or the
   *   log cannot be started.
   * @throw std::runtime_error When a metronome sample cannot be read.
   */
  ApplicationCore (
    const command_line::Request                &request,
    engine::ControlRoom::RealtimeFadersProvider rt_faders_provider,
    QObject *                                   parent = nullptr);
  ~ApplicationCore () override;
  Q_DISABLE_COPY_MOVE (ApplicationCore)

  /** Directories of the settings, data and caches of this run. */
  [[nodiscard]] const utils::UserDirectories        &user_directories () const;
  [[nodiscard]] utils::AppSettings                  &app_settings () const;
  [[nodiscard]] DirectoryManager                    &directory_manager () const;
  [[nodiscard]] AppScope                            &app_scope () const;
  [[nodiscard]] engine::ControlRoom                 &control_room () const;
  [[nodiscard]] PluginManager                       &plugin_manager () const;
  [[nodiscard]] frontends::scripting::ScriptService &script_service () const;

private:
  /** Stores the control room settings in the settings and follows
   * their changes. */
  void connect_control_room_to_settings ();

  class Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace zrythm::bootstrap

/**
 * @}
 */
