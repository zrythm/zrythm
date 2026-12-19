// SPDX-FileCopyrightText: © 2019-2026 Alexandros Theodotou <alex@zrythm.org>
/* SPDX-License-Identifier: LicenseRef-ZrythmLicense */

#pragma once

#include <filesystem>

#include "bootstrap/plugin_manager.h"
#include "bootstrap/session.h"
#include "dsp/control_room.h"
#include "frontends/gui/backend/chord_preset_manager.h"
#include "frontends/gui/backend/device_manager.h"
#include "frontends/gui/backend/file_system_model.h"
#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/project_manager.h"
#include "frontends/gui/backend/translation_manager.h"
#include "utils/app_settings.h"
#include "utils/qt.h"
#include "utils/utf8_string.h"

#include <QApplication>
#include <QQmlApplicationEngine>

#include "operations/operation_environment.h"

class DirectoryManager;

namespace zrythm::dsp
{
class IHardwareAudioInterface;
}

namespace zrythm::frontends::scripting
{
class ScriptService;
}

namespace zrythm::bootstrap
{
class AppScope;
}

namespace zrythm::bootstrap::command_line
{
struct Request;
}

namespace zrythm::frontends::gui
{

class ProjectSession;
class ScriptRunner;

class ZrythmApplication final : public QApplication
{
  Q_OBJECT
  Q_PROPERTY (
    zrythm::utils::AppSettings * appSettings READ appSettings CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::ProjectManager * projectManager READ projectManager
      CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::bootstrap::PluginManager * pluginManager READ pluginManager CONSTANT
      FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::NotificationCenter * notificationCenter READ
      notificationCenter CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::ScriptRunner * scriptRunner READ scriptRunner
      CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::TranslationManager * translationManager READ
      translationManager CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::backend::DeviceManager * deviceManager READ
      deviceManager CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::FileSystemModel * fileSystemModel READ
      fileSystemModel CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::dsp::ControlRoom * controlRoom READ controlRoom CONSTANT FINAL)
  Q_PROPERTY (
    ChordPresetManager * chordPresetManager READ chordPresetManager CONSTANT
      FINAL)
  Q_PROPERTY (
    QString pendingProjectFile READ pendingProjectFile NOTIFY
      pendingProjectFileChanged FINAL)
  /** Whether the command line requested a project to open or to create. */
  Q_PROPERTY (
    bool startupProjectRequested READ startupProjectRequested CONSTANT FINAL)
  /** Whether the engine runs on the dummy audio and MIDI hardware. */
  Q_PROPERTY (bool dummyEngine READ dummyEngine CONSTANT FINAL)
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  ZrythmApplication (int &argc, char ** argv);
  ~ZrythmApplication () override;
  Q_DISABLE_COPY_MOVE (ZrythmApplication)

  void setup_ui ();
  void setup_ipc ();
  void launch_engine_process ();

  zrythm::utils::AppSettings *                     appSettings () const;
  zrythm::frontends::gui::ProjectManager *         projectManager () const;
  bootstrap::PluginManager *                       pluginManager () const;
  zrythm::frontends::gui::NotificationCenter *     notificationCenter () const;
  zrythm::frontends::gui::ScriptRunner *           scriptRunner () const;
  zrythm::frontends::gui::TranslationManager *     translationManager () const;
  zrythm::frontends::gui::backend::DeviceManager * deviceManager () const;
  zrythm::frontends::gui::FileSystemModel *        fileSystemModel () const;

  /**
   * @brief The hook that ends the application when a session operation
   * asks for it.
   *
   * The hook returns before the application ends: the quit starts on a
   * later event loop iteration, which leaves the caller time to send
   * the reply of the request that asked for it.
   */
  [[nodiscard]] zrythm::operations::QuitRequest quit_request () const;

  /**
   * @brief The hook that asks the application to open another project
   * in place of the open one when a session operation asks for it.
   *
   * The hook returns before the open project ends: the request is
   * queued, and the greeter handles it like a request of the user,
   * which asks about unsaved changes before it closes the project
   * window.
   */
  [[nodiscard]] bootstrap::Session::ProjectLoadRequest load_request ();

  /**
   * @brief The hook that runs the scripts of the app.run_script calls
   * of the sessions, with the script service of the application.
   */
  [[nodiscard]] operations::ScriptRunStarter script_run_starter () const;

  dsp::ControlRoom * controlRoom () const;

  bootstrap::AppScope &appScope () const;

  ChordPresetManager * chordPresetManager () const;

  DirectoryManager       &get_directory_manager () const;
  QQmlApplicationEngine * get_qml_engine () const;
  std::shared_ptr<frontends::gui::backend::DeviceManager>
                                get_device_manager () const;
  dsp::IHardwareAudioInterface &hw_audio_interface () const;

  /**
   * @brief Whether audio is processed through a dummy device and no
   * MIDI device is opened.
   */
  bool dummyEngine () const;

  QString pendingProjectFile () const;

  /**
   * @brief Whether the command line requested a project at startup.
   *
   * @return True when the command line holds --project, a project
   * argument or --new-project.
   */
  bool startupProjectRequested () const;

  /**
   * @brief Requests that the project at @p path be opened.
   *
   * A project file path resolves to its directory. An empty path is
   * ignored, and so is a request for the directory that is already
   * pending.
   */
  Q_INVOKABLE void setPendingProjectFile (const QString &path);

  /**
   * @brief Returns the project that a request asked to open, and forgets
   * the request.
   *
   * A request comes from the command line, from the operating system,
   * or from the user in the application. pendingProjectFile() gives an
   * empty string afterwards, until another request arrives.
   *
   * @return The directory of the project, or an empty string when no
   * request is pending.
   */
  Q_INVOKABLE QString takePendingProjectFile ();

private:
  /**
   * @brief Runs the application initialization performed by the
   * constructor.
   *
   * Called by the constructor inside a try block so startup failures are
   * reported (log and dialog) before the exception propagates.
   */
  void initialize ();

  /**
   * @brief Keeps what the application needs from the command line.
   *
   * A project to open becomes the pending project file. A project to
   * create is kept until the creation starts, and a script to run until
   * its run is queued or its project fails to load.
   */
  void apply_command_line (const bootstrap::command_line::Request &request);

  /**
   * @brief Makes @p directory the project to open.
   *
   * A directory that is already pending is ignored. Each change is
   * announced by pendingProjectFileChanged().
   */
  void set_pending_project_directory (const QString &directory);

  void post_exec_initialization ();
  void setup_device_manager ();

  /**
   * @brief Runs the script requested with --script when the requested
   * project is loaded, and drops it when the load or creation of that
   * project fails.
   *
   * The run is queued, so the script starts after the load returned and
   * the project window exists. The script runs once.
   */
  void setup_script_run ();

  /**
   * @brief Runs the script file @p script_file against the project of
   * @p session with the script runner, which shows the outcome.
   *
   * A run that fails, is stopped or cannot read the file sets the exit
   * status to EXIT_FAILURE.
   */
  void run_requested_script (
    ProjectSession              &session,
    const std::filesystem::path &script_file);

  /**
   * @brief Makes the application quit a fixed delay after startup.
   *
   * Startup ends when the project requested on the command line is
   * loaded or created, or its load or creation is refused, or with the
   * first event loop iteration when no project was requested. The
   * application quits with EXIT_FAILURE when startup has not ended
   * within the startup time limit.
   */
  void setup_quit_after_startup ();

  /**
   * @brief Ends startup for the quit after startup.
   *
   * Stops the startup time limit and starts the countdown to the quit.
   * Later calls do nothing.
   */
  void startupFinished ();

  /**
   * @brief Quits with EXIT_FAILURE because startup did not end within
   * the startup time limit.
   */
  void startupTimeLimitReached ();

  /**
   * @brief Quits when no work is in progress.
   *
   * The application leaves the event loop at once when neither project
   * work nor a script run is in progress, and otherwise when the last
   * one in progress ends. A quit that waits longer than the quit wait
   * limit ends the application anyway, with a warning and with
   * EXIT_FAILURE. Later requests do nothing.
   *
   * The exit status is EXIT_FAILURE when loading or creating a project
   * failed since startup, startup did not end within its time limit,
   * the script requested with --script did not run to its end, or work
   * is still in progress when a quit reaches the quit wait limit;
   * EXIT_SUCCESS otherwise.
   */
  void request_quit ();

  /**
   * @brief Lets the requested quit go on when no work is in progress.
   *
   * Work in progress is a script run of the script runner, or a
   * project creation, load or save. The call returns while the runner
   * runs: its runningChanged() makes the call again. Otherwise
   * finish_quit() runs when no project work is in progress, which is
   * at once when none is.
   */
  void quit_when_work_ends ();

  /** Leaves the event loop with the exit status. The first call ends
   * the application; later calls do nothing. */
  void finish_quit ();

protected:
  bool notify (QObject * receiver, QEvent * event) override;
  bool event (QEvent * event) override;

private Q_SLOTS:
  void onEngineOutput ();
  void onAboutToQuit ();

Q_SIGNALS:
  void pendingProjectFileChanged (const QString &path);

private:
  class Impl;
  std::unique_ptr<Impl> impl_;

  /**
   * Project directory pending to be opened, as requested on the command
   * line, by the operating system (eg, double-clicking a .zpj file), or
   * by the user in the application.
   *
   * Empty while no request is pending.
   */
  QString pending_project_file_;
};

} // namespace zrythm::frontends::gui
