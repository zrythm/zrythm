// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
#include <filesystem>
#include <functional>
#include <memory>

#include <QFuture>
#include <QObject>
#include <QString>

#include "operations/operation_environment.h"

/**
 * @addtogroup bootstrap
 *
 * @{
 */

namespace zrythm::structure::project
{
class Project;
class ProjectUiState;
}

namespace zrythm::plugins
{
namespace discovery
{
class PluginCatalog;
}
}

namespace zrythm::services
{
class Clipboard;
}

namespace zrythm::undo
{
class UndoStack;
}

namespace zrythm::operations
{
class OperationDispatcher;
class OperationEnvironment;
class OperationRegistry;
}

namespace zrythm::frontends::mcp
{
class McpEndpoint;
}

namespace zrythm::utils
{
class AppSettings;
class IObjectRegistry;
class Utf8String;
}

namespace zrythm::bootstrap
{

/**
 * @brief The core of an open project: what every host needs to run
 * it.
 *
 * The session owns the project with its UI state, the undo history,
 * the operation environment with its registry and dispatcher, and the
 * MCP frontend. It follows the saved state of the project in the undo
 * history and runs the saves; a save that fails reports its error
 * through saveFailed(). The operations of the session resolve the
 * project registry and the application registry; the two connectivity
 * queries inspect the processing graph of the project.
 *
 * When the session is destroyed, the engine stops before any object
 * of the session is destroyed. A host must keep the session alive
 * while is_saving() is true: a save task reads the project until its
 * future ends.
 */
class Session : public QObject
{
  Q_OBJECT

public:
  /**
   * Asks the host to open the project in @p project_dir in place of
   * the one of the session.
   *
   * Returns no value when the host accepted the request, or the
   * message for the user when it refused it. The hook returns before
   * the session ends.
   */
  using ProjectLoadRequest = std::function<std::expected<void, QString> (
    const std::filesystem::path &project_dir)>;

  /**
   * The hooks a host gives its session.
   *
   * The operations refuse with Unavailable when the hook they need
   * is empty: selection.get without a selection provider, app.notify
   * without a status message sink, app.quit without a quit request,
   * project.load without a project load request, app.run_script without
   * a script run starter, and app.check_script without a script check
   * request.
   */
  struct HostHooks
  {
    operations::SelectionProvider  selection_provider;
    operations::StatusMessageSink  status_message_sink;
    operations::QuitRequest        quit_request;
    ProjectLoadRequest             load_request;
    operations::ScriptRunStarter   script_run_starter;
    operations::ScriptCheckRequest script_check_request;
  };

  /**
   * @param app_settings Settings of the application. The session
   *   follows the undo limit and the MCP settings in them.
   * @param app_registry Registry of the application scope. The
   *   operations of the session resolve objects in it next to the
   *   registry of @p project.
   * @param clipboard Application-wide clipboard shared by sessions of the
   *   host.
   * @param project The project of the session. The session takes
   *   ownership.
   * @param hooks The callouts of the host.
   * @param plugin_catalog The catalog of the installed plugins, which
   *   the plugin operations of the session read. The session keeps no
   *   ownership of it.
   * @param parent Parent object.
   */
  Session (
    utils::AppSettings                            &app_settings,
    utils::IObjectRegistry                        &app_registry,
    services::Clipboard                           &clipboard,
    std::unique_ptr<structure::project::Project> &&project,
    HostHooks                                      hooks,
    plugins::discovery::PluginCatalog             &plugin_catalog,
    QObject *                                      parent = nullptr);
  ~Session () override;
  Q_DISABLE_COPY_MOVE (Session)

  /** The title of the project. */
  [[nodiscard]] QString title () const;
  void                  set_title (const QString &title);

  /**
   * The directory the project is saved to. It is empty until the
   * host sets it.
   */
  [[nodiscard]] QString project_directory () const;
  void                  set_project_directory (const QString &directory);

  [[nodiscard]] structure::project::Project *        project () const;
  [[nodiscard]] structure::project::ProjectUiState * ui_state () const;
  [[nodiscard]] undo::UndoStack *                    undo_stack () const;

  /**
   * Whether the project changed since its last successful save.
   *
   * A change is an edit in the undo history. The flag clears when the
   * history is back at the state of the last save, and when a save
   * succeeds.
   */
  [[nodiscard]] bool has_unsaved_changes () const;

  /**
   * Whether a save of the project is running.
   *
   * is_saving() is true from the call of start_save(), start_save_as()
   * or one of the save operations (project.save and project.save_as)
   * until the save ends. savingChanged() reports each change. One save
   * runs at a time: a call while one runs is refused and does not
   * count. A save that cannot start does not run either: the future
   * ends with the error and is_saving() stays false.
   */
  [[nodiscard]] bool is_saving () const;

  /**
   * Whether a script runs against the session: the job of an
   * app.run_script call that did not end. The session waits for the
   * job before it ends, as it waits for a save.
   */
  [[nodiscard]] bool is_running_a_script () const;

  /** The dispatcher of the operations of the session. */
  [[nodiscard]] operations::OperationDispatcher * operation_dispatcher () const;

  /** The services the operations of the session run against. */
  [[nodiscard]] operations::OperationEnvironment *
  operation_environment () const;

  /**
   * The operations available in the session, with the builtin
   * operations registered.
   */
  [[nodiscard]] const operations::OperationRegistry *
  operation_registry () const;

  /** The MCP endpoint of the session. */
  [[nodiscard]] frontends::mcp::McpEndpoint * mcp_endpoint () const;

  /**
   * @brief Saves the project to the project directory.
   *
   * On success, the undo history position at the time of the call
   * becomes the saved state, so has_unsaved_changes() is false until
   * the next edit.
   *
   * @return A future that resolves to the saved project path. A save
   * that is canceled leaves the future canceled, and a save that is
   * refused because another one runs, that fails, or that cannot start
   * stores its error in the future.
   * @pre project_directory() is not empty.
   */
  [[nodiscard]] QFuture<QString> start_save ();

  /**
   * @brief Saves the project to a new directory created inside the
   * given parent directory and named after @p name.
   *
   * Updates project_directory() and title() on success, and makes
   * the undo history position at the time of the call the saved
   * state.
   *
   * @param parent_directory Directory to create the project directory
   *   in. It must be an absolute path.
   * @param name Project name, used as the new directory's name.
   * @param overwrite_existing_project Whether to replace an existing
   *   project at the target. The replaced project's file is
   *   overwritten; its other files stay on disk.
   * @return A future that resolves to the saved project path, or to
   *   an empty string when the call was refused. The call is refused
   *   when another save runs, the name is invalid, the parent is not
   *   an absolute path, the parent directory does not exist or is not
   *   a directory, the target holds unrelated files, the target cannot
   *   be inspected, or the target holds a project and
   *   @p overwrite_existing_project is false. A save that is canceled
   *   leaves the future canceled, and a save that fails or cannot
   *   start stores its error in the future.
   */
  [[nodiscard]] QFuture<QString> start_save_as (
    const std::filesystem::path &parent_directory,
    const utils::Utf8String     &name,
    bool                         overwrite_existing_project);

Q_SIGNALS:
  void titleChanged (const QString &title);
  void projectDirectoryChanged (const QString &directory);
  void hasUnsavedChangesChanged ();
  /** is_saving() changed. */
  void savingChanged ();
  /** A save of the project ended with @p error. */
  void saveFailed (const QString &error);

protected:
  /** The settings of the application. */
  [[nodiscard]] utils::AppSettings &app_settings () const;

private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace zrythm::bootstrap

/**
 * @}
 */
