// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <filesystem>
#include <functional>

#include "controllers/clipboard.h"
#include "frontends/gui/backend/project_session.h"
#include "frontends/gui/backend/recent_projects_model.h"
#include "frontends/gui/qquick/qfuture_qml_wrapper.h"

#include <QFutureWatcher>
#include <QtQmlIntegration/qqmlintegration.h>

// DEPRECATED - do not use in new code
#define PROJECT \
  (zrythm::frontends::gui::ProjectManager::get_instance () \
     ->activeSession () \
     ->project ())

namespace zrythm::structure::project
{
class Project;
}

namespace zrythm::frontends::gui
{

class ProjectManager : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  Q_PROPERTY (
    zrythm::frontends::gui::RecentProjectsModel * recentProjects READ
      getRecentProjects CONSTANT)
  Q_PROPERTY (
    zrythm::frontends::gui::ProjectSession * activeSession READ activeSession
      WRITE setActiveSession NOTIFY activeSessionChanged)
  Q_PROPERTY (
    zrythm::controllers::Clipboard * clipboard READ clipboard CONSTANT FINAL)
  QML_UNCREATABLE ("")

public:
  ProjectManager (utils::AppSettings &app_settings, QObject * parent = nullptr);

  /**
   * @brief What the directory parent-directory/name contains on disk.
   */
  enum SaveTargetState
  {
    /** The name is rejected by file name validation. */
    InvalidName,
    /** The directory does not exist. */
    NonExistent,
    /** The directory exists and is empty. */
    Empty,
    /** The directory holds a project file. */
    ContainsProjectFile,
    /** The directory holds unrelated files, or is not a directory. */
    OtherContent,
    /** The directory could not be inspected. */
    Unknown,
  };
  Q_ENUM (SaveTargetState)

  using Template = std::filesystem::path;
  using TemplateList = std::vector<Template>;
  using ProjectLoadResult =
    std::variant<utils::QObjectUniquePtr<ProjectSession>, QString>;

  static ProjectManager * get_instance ();

  /**
   * @brief Gets a copy of the list of project templates.
   */
  TemplateList get_templates () const;

  /**
   * @brief Get the next available untitled project name for the given directory.
   *
   * @param directory Direcctory to check for untitled projects.
   */
  Q_INVOKABLE static QString
  getNextAvailableProjectName (const QUrl &directory, const QString &name);

  /**
   * @brief Returns whether the given text works as a project name.
   *
   * @see utils::io::is_valid_file_name
   */
  Q_INVOKABLE static bool isValidProjectName (const QString &name);

  /**
   * @brief Reports what the directory parent-directory/name contains.
   *
   * @param parent_directory Directory the project directory would be
   * created in.
   * @param name Project name.
   * @return The target directory's SaveTargetState. A parent that is
   * not an absolute local path reports Unknown.
   */
  Q_INVOKABLE static SaveTargetState
  classifySaveTarget (const QUrl &parent_directory, const QString &name);

  /**
   * @brief Creates a new project in a directory named after the project
   * name, inside the given parent directory.
   *
   * With a template directory, the project starts from the project saved
   * in that directory: its contents become the contents of the new
   * project, which gets the given name and an identity of its own. The
   * UI state saved in the template is restored like after a project
   * load, open plugin windows included. The template directory is only
   * read.
   *
   * On a refusal (a project is open, another project load or creation is
   * in progress, invalid name, unusable parent, a target the project
   * must not write to, or a template directory that is relative or
   * holds no project file), projectLoadingFailed is emitted
   * synchronously.
   *
   * @param directory Directory to create the project directory in.
   * @param name Project name, used as the project directory's name and
   * as the project's title.
   * @param templateDirectory Absolute path of the directory of the
   * project to start from, or empty for a blank project.
   * @return True when project creation started, false when the call was
   * refused.
   */
  Q_INVOKABLE bool createNewProject (
    const QUrl    &directory,
    const QString &name,
    const QString &templateDirectory = {});

  /**
   * @brief Loads a project from the specified directory.
   *
   * @param filepath The project directory path.
   * @return A QFutureQmlWrapper that resolves to the loaded project path on
   * success, or nullptr when the call was refused: a project is open, or
   * another project load or creation is already in progress.
   */
  Q_INVOKABLE qquick::QFutureQmlWrapper * loadProject (const QString &filepath);

  RecentProjectsModel * getRecentProjects () const;

  ProjectSession * activeSession () const;

  /**
   * @brief Makes @p project the active session, or clears the active
   * session when @p project is null.
   *
   * A non-null @p project requires that no session is active: a new
   * session becomes active only after the previous one is cleared.
   */
  void setActiveSession (ProjectSession * project);

  /**
   * @brief Returns the application-wide object clipboard shared by all
   * project sessions.
   */
  controllers::Clipboard * clipboard () const;

  /**
   * @brief Whether a project creation, a project load or a save of the
   * active project is in progress.
   */
  [[nodiscard]] bool is_project_work_in_progress () const;

  /**
   * @brief Calls @p callback when no project work is in progress.
   *
   * The callback runs at once, on the calling thread, when no project
   * creation, project load or save is in progress. Otherwise it runs on
   * the thread of @p context when the last one in progress ends, and it
   * does not run after @p context is destroyed.
   *
   * @param context The object whose thread runs the callback. It must
   * not be null.
   * @param callback The function to call.
   */
  void call_when_project_work_ends (
    QObject *              context,
    std::function<void ()> callback);

Q_SIGNALS:
  void projectLoaded (ProjectSession * project);
  void projectLoadingFailed (const QString &errorMessage);

  /**
   * @brief A project creation, a project load or a save ended, and no
   * project work is in progress any more.
   */
  void projectWorkEnded ();

  /**
   * @brief Emitted after a project with failed plugin instantiations
   * finished loading.
   *
   * @param title Aggregated, translated title with the plugin count.
   * @param detail One line per failed plugin (name and error).
   */
  void pluginsFailedToLoad (const QString &title, const QString &detail);
  void activeSessionChanged (ProjectSession * project);

private:
  /**
   * @brief Collects the plugins of @p project whose instantiation
   * failed and emits @ref pluginsFailedToLoad for them, if any.
   */
  void report_plugins_failed_to_load (structure::project::Project &project);

  /**
   * Initializes the array of project templates.
   */
  void init_templates ();

  /** Reports a stage of a project load or creation. */
  using StageReporter = std::function<void (int value, const QString &text)>;

  /**
   * @brief Creates a session whose project lives in @p project_dir.
   *
   * Main thread only.
   *
   * @throw ZrythmException if no audio device is open.
   */
  [[nodiscard]] utils::QObjectUniquePtr<ProjectSession>
  make_session (const std::filesystem::path &project_dir);

  /**
   * @brief Makes @p session, which lives in @p project_dir, the active
   * session.
   *
   * The session is prepared like a loaded project: the generic plugin
   * UIs are attached, the audio graph is rebuilt and the engine is
   * started before the session becomes active and projectLoaded is
   * emitted.
   *
   * @param report_stage Reports the graph and engine stages when given.
   * @return True when @p session became active. False when a project
   * became active in the meantime: projectLoadingFailed is emitted and
   * @p session is destroyed.
   *
   * A step of the preparation that throws destroys @p session before
   * the exception propagates.
   *
   * Main thread only.
   */
  bool adopt_session (
    utils::QObjectUniquePtr<ProjectSession> session,
    const std::filesystem::path            &project_dir,
    const StageReporter                    &report_stage);

  /**
   * @brief Creates a session with a blank project.
   *
   * Must be called from another thread than the main thread: the
   * session is built on the main thread.
   *
   * @param project_dir Directory of the project to create.
   * @param name The name/title of the project.
   * @throw ZrythmException if an error occurred.
   */
  utils::QObjectUniquePtr<ProjectSession> create_default (
    const std::filesystem::path &project_dir,
    const utils::Utf8String     &name);

  /**
   * @brief Creates a toplevel window for the given plugin
   *
   * This method can be used as a PluginHostWindowFactory.
   *
   * @return The window, or nullptr if no usable windowing connection is
   * available (e.g., no X server under a Wayland session).
   */
  std::unique_ptr<plugins::PluginHostWindow>
  create_window_for_plugin (plugins::Plugin &plugin) const;

  /**
   * @brief Whether a project load or creation is in progress.
   *
   * A request for a load or a creation is refused while one is in
   * progress.
   */
  bool is_project_operation_in_progress () const
  {
    return !load_future_.isFinished () || !creation_future_.isFinished ();
  }

private:
  /**
   * @brief Emits projectWorkEnded() when no project work is in
   * progress.
   *
   * Runs after a project creation, a project load or a save ended.
   */
  void report_project_work_may_have_ended ();

  utils::AppSettings &app_settings_;

  /** Project template directories. */
  TemplateList templates_;

  RecentProjectsModel * recent_projects_model_ = nullptr;

  /** Application-wide object clipboard shared by all project sessions.
   *
   * Must stay declared before any session member: members die in reverse
   * declaration order, so sessions (whose operators hold a reference to
   * the clipboard) are destroyed before the clipboard itself. */
  utils::QObjectUniquePtr<controllers::Clipboard> clipboard_;

  /**
   * @brief Currently active project session.
   */
  utils::QObjectUniquePtr<ProjectSession> active_session_;

  /**
   * @brief Future watcher for when a project is loaded (or fails to load).
   *
   * This is used to notify the UI when the project is loaded.
   */
  QFutureWatcher<ProjectLoadResult> project_watcher_;

  /**
   * @brief Future of the project load currently in progress, if any.
   *
   * A load request is refused while this future is running.
   */
  QFuture<QString> load_future_;

  /**
   * @brief Future of the project creation currently in progress, if any.
   *
   * A load and a creation request are refused while this future or
   * @ref load_future_ is in progress.
   */
  QFuture<void> creation_future_;

  /**
   * @brief Report the end of the creation and the load in progress.
   *
   * The last step of a future chain cannot see its own future as
   * finished, so the end of the chain is read from the finished() of
   * a watcher.
   */
  QFutureWatcher<void>    creation_watcher_;
  QFutureWatcher<QString> load_watcher_;
};

} /// namespace zrythm::frontends::gui
