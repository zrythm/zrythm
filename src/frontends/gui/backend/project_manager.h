// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <filesystem>
#include <functional>

#include "bootstrap/active_session_manager.h"
#include "controllers/clipboard.h"
#include "frontends/gui/backend/project_session.h"
#include "frontends/gui/backend/recent_projects_model.h"
#include "frontends/gui/qquick/qfuture_qml_wrapper.h"

#include <QtQmlIntegration/qqmlintegration.h>

// DEPRECATED - do not use in new code
#define PROJECT \
  (zrythm::frontends::gui::ProjectManager::get_instance () \
     ->activeSession () \
     ->project ())

namespace zrythm::frontends::gui
{

/**
 * @brief Opens and creates the projects of the GUI through a
 * bootstrap::ActiveSessionManager, and exposes the active session, the
 * templates and the recent projects to QML.
 */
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
   * Initializes the array of project templates.
   */
  void init_templates ();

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
   * @brief Creates a toplevel window for the given plugin
   *
   * This method can be used as a PluginHostWindowFactory.
   *
   * @return The window, or nullptr if no usable windowing connection is
   * available (e.g., no X server under a Wayland session).
   */
  std::unique_ptr<plugins::PluginHostWindow>
  create_window_for_plugin (plugins::Plugin &plugin) const;

  utils::AppSettings &app_settings_;

  /** Project template directories. */
  TemplateList templates_;

  RecentProjectsModel * recent_projects_model_ = nullptr;

  /** Application-wide object clipboard shared by all project sessions.
   *
   * Must stay declared before the active session manager: members die
   * in reverse declaration order, so its sessions (whose operators
   * hold a reference to the clipboard) are destroyed before the
   * clipboard itself. */
  utils::QObjectUniquePtr<controllers::Clipboard> clipboard_;

  /** Opens and creates the projects, and owns the active session. */
  utils::QObjectUniquePtr<bootstrap::ActiveSessionManager>
    active_session_manager_;
};

} /// namespace zrythm::frontends::gui
