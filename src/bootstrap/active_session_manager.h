// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
#include <filesystem>
#include <functional>
#include <optional>

#include "bootstrap/session.h"
#include "utils/qt.h"

#include <QFuture>
#include <QFutureWatcher>
#include <QObject>
#include <QString>

/**
 * @addtogroup bootstrap
 *
 * @{
 */

namespace zrythm::structure::project
{
class Project;
}

namespace zrythm::utils
{
class Utf8String;
}

namespace zrythm::bootstrap
{

/**
 * @brief Opens and creates the projects of a host, and tracks the
 * project work in progress.
 *
 * The manager owns the active session. It refuses a load or a creation
 * while a project is open or another one is in progress, and it
 * replaces the active session with another project on request. The
 * file steps of a load run on a pool thread; the steps that build a
 * session run on the main thread. The manager runs pending events
 * only before the deserialization of a load begins: the
 * deserialization may queue work that needs the active session.
 *
 * A host destroys the manager before the objects its sessions
 * reference.
 */
class ActiveSessionManager : public QObject
{
  Q_OBJECT

public:
  /**
   * @brief Builds a session whose project lives in the given directory.
   *
   * Main thread only.
   *
   * @throw ZrythmException when the session cannot be built.
   */
  using SessionFactory = std::function<utils::QObjectUniquePtr<Session> (
    const std::filesystem::path &project_dir)>;

  /**
   * @brief Attaches what only the host has to a session that is about
   * to become active.
   *
   * It runs once the project of the session is complete and before the
   * audio graph is rebuilt. Main thread only.
   */
  using SessionPreparer = std::function<void (Session &)>;

  /** The hooks a host gives its manager. */
  struct HostHooks
  {
    SessionFactory  session_factory;
    SessionPreparer session_preparer;
  };

  /**
   * @param hooks The callouts of the host. session_factory must not be
   * empty.
   * @param parent Parent object.
   */
  explicit ActiveSessionManager (HostHooks hooks, QObject * parent = nullptr);
  ~ActiveSessionManager () override;
  Q_DISABLE_COPY_MOVE (ActiveSessionManager)

  /**
   * @brief Creates a project named @p name in a directory of that name
   * inside @p parent_directory, saves it and makes it the active
   * session.
   *
   * With @p template_dir, the project starts from the project saved in
   * that directory: its contents become the contents of the new
   * project, which gets @p name as its title and an identity of its
   * own. The template directory is only read.
   *
   * @param parent_directory Directory to create the project directory
   * in. It must be an absolute path.
   * @param name Project name, used as the project directory's name and
   * as the project's title.
   * @param template_dir Directory of the project to start from, or
   * empty for a blank project.
   * @return The future of the creation. It resolves to the directory
   * of the created project, or to an empty string when the creation
   * failed or a project became active while this one was prepared;
   * projectLoadingFailed() reports a failure. The call is refused
   * with the message for the user when a project is open, another load
   * or creation is in progress, the name is invalid, the parent is
   * empty or relative, the target holds a project or other files, the
   * target cannot be inspected, or the template directory is relative
   * or holds no project file.
   */
  [[nodiscard]] std::expected<QFuture<QString>, QString> create_project (
    const std::filesystem::path &parent_directory,
    const utils::Utf8String     &name,
    const std::filesystem::path &template_dir = {});

  /**
   * @brief Loads the project in @p project_dir and makes it the active
   * session.
   *
   * @param project_dir Directory of the project.
   * @return The future of the load. It reports the progress of the
   * steps and resolves to @p project_dir, or to an empty string when a
   * project became active while this one was prepared. A load that
   * fails stores its error in the future, and projectLoadingFailed()
   * reports it. A canceled load leaves the future canceled. The call
   * is refused with the message for the user when a project is open or
   * another load or creation is in progress.
   */
  [[nodiscard]] std::expected<QFuture<QString>, QString>
  load_project (const std::filesystem::path &project_dir);

  /**
   * @brief Ends the active session once its saves ended and loads the
   * project in @p project_dir in its place.
   *
   * The replacement counts as project work in progress from the call
   * until the load ended: a quit that waits for the project work waits
   * for it, and a load, a creation or another replacement is refused
   * in the meantime. The load reports its outcome like any other.
   *
   * @param project_dir Directory of the project.
   * @return No value, or the message for the user when the call is
   * refused: no project is open, a project load, a creation or a
   * replacement is in progress, or @p project_dir holds no project.
   * A refused call leaves the open project as it is.
   */
  [[nodiscard]] std::expected<void, QString>
  replace_active_session (const std::filesystem::path &project_dir);

  /** The active session, or nullptr when no project is open. */
  [[nodiscard]] Session * active_session () const;

  /**
   * @brief Makes @p session the active session, or clears the active
   * session when @p session is null.
   *
   * A non-null @p session requires that no session is active: a new
   * session becomes active only after the previous one is cleared. The
   * manager takes the ownership of @p session.
   */
  void set_active_session (Session * session);

  /**
   * @brief Whether a project creation, a project load, a replacement
   * of the active project, a save of the active project or a script
   * run against it is in progress.
   */
  [[nodiscard]] bool is_project_work_in_progress () const;

  /**
   * @brief Calls @p callback when no project work is in progress.
   *
   * The callback runs at once, on the calling thread, when no project
   * creation, project load, save or script run is in progress.
   * Otherwise it runs on the thread of @p context when the last one in
   * progress ends, and it does not run after @p context is destroyed.
   *
   * @param context The object whose thread runs the callback. It must
   * not be null.
   * @param callback The function to call.
   */
  void call_when_project_work_ends (
    QObject *              context,
    std::function<void ()> callback);

Q_SIGNALS:
  /** A loaded or created session became the active session. */
  void projectLoaded (Session * session);

  /** A load or a creation that started failed. */
  void projectLoadingFailed (const QString &error_message);

  /**
   * @brief Emitted after a project with failed plugin instantiations
   * was loaded or created.
   *
   * @param title Aggregated, translated title with the plugin count.
   * @param detail One line per failed plugin (name and error).
   */
  void pluginsFailedToLoad (const QString &title, const QString &detail);

  /** The active session became @p session, which is null when no
   * project is open. */
  void activeSessionChanged (Session * session);

  /**
   * @brief A project creation, a project load or a save ended, and no
   * project work is in progress any more.
   */
  void projectWorkEnded ();

private:
  /** Reports a stage of a project load. */
  using StageReporter = std::function<void (int value, const QString &text)>;

  /**
   * @brief Makes @p session, which lives in @p project_dir, the active
   * session.
   *
   * The session is prepared like a loaded project: the host attaches
   * what it has, the audio graph is rebuilt and the engine is started
   * before the session becomes active and projectLoaded() is emitted.
   *
   * @param report_stage Reports the graph and engine stages when given.
   * @return True when @p session became active. False when a project
   * became active in the meantime: projectLoadingFailed() is emitted
   * and @p session is destroyed.
   *
   * A step of the preparation that throws destroys @p session before
   * the exception propagates.
   *
   * Main thread only.
   */
  bool adopt_session (
    utils::QObjectUniquePtr<Session> session,
    const std::filesystem::path     &project_dir,
    const StageReporter             &report_stage);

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
  utils::QObjectUniquePtr<Session> create_default (
    const std::filesystem::path &project_dir,
    const utils::Utf8String     &name);

  /** Collects the plugins of @p project whose instantiation failed
   * and emits pluginsFailedToLoad() for them, if any. */
  void report_plugins_failed_to_load (structure::project::Project &project);

  /**
   * @brief Starts the load of @p project_dir without checking it. The
   * load in progress of the manager is the future of the load.
   *
   * load_project() and replace_active_session() hold the checks.
   */
  void start_load (const std::filesystem::path &project_dir);

  /**
   * @brief Whether a project load, a creation or a replacement is in
   * progress.
   *
   * A request for a load or a creation is refused while one is in
   * progress.
   */
  [[nodiscard]] bool is_project_operation_in_progress () const;

  /** Emits projectWorkEnded() when no project work is in progress. */
  Q_SLOT void reportProjectWorkMayHaveEnded ();

  /**
   * @brief Ends the active session and starts the load of the pending
   * project.
   *
   * Returns while no project is pending or while the active session
   * is saving; savingChanged() of the session queues it again once the
   * save ended.
   */
  Q_SLOT void loadPendingProject ();

  utils::QObjectUniquePtr<Session> active_session_;

  /** The callouts of the host. */
  HostHooks hooks_;

  /**
   * @brief The directory of the project whose load is pending until the
   * saves of the active session ended, if any.
   */
  std::optional<std::filesystem::path> pending_project_dir_;

  /** Future of the load in progress, if any. */
  QFuture<QString> load_future_;

  /**
   * @brief Future of the creation in progress, if any.
   *
   * The last step of its chain cannot see the chain as finished, so
   * the end of the chain is read from the finished() of
   * creation_watcher_.
   */
  QFuture<QString>        creation_future_;
  QFutureWatcher<QString> creation_watcher_;
  QFutureWatcher<QString> load_watcher_;
};

} // namespace zrythm::bootstrap

/**
 * @}
 */
