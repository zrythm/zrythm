// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
#include <filesystem>
#include <functional>

#include "actions/arranger_object_selection_operator.h"
#include "actions/chord_pad_bank_operator.h"
#include "actions/clip_operator.h"
#include "actions/file_importer.h"
#include "actions/parameter_operator.h"
#include "actions/plugin_importer.h"
#include "actions/plugin_operator.h"
#include "actions/port_connection_operator.h"
#include "actions/track_collection_operator.h"
#include "actions/track_creator.h"
#include "bootstrap/recording_materializer.h"
#include "bootstrap/session.h"
#include "dsp/recording_coordinator.h"
#include "frontends/gui/backend/arranger_object_creator.h"
#include "frontends/gui/backend/editor_arranger_objects_model.h"
#include "frontends/gui/backend/editor_function_registry.h"
#include "frontends/gui/backend/modular_project_model.h"
#include "frontends/gui/backend/selection_source.h"
#include "frontends/gui/backend/timeline_arranger_objects_model.h"
#include "frontends/gui/backend/transport_controller.h"
#include "frontends/gui/qquick/generic_plugin_ui_controller.h"
#include "frontends/gui/qquick/qfuture_qml_wrapper.h"
#include "frontends/mcp/mcp_endpoint.h"
#include "services/clipboard.h"
#include "structure/project/project.h"
#include "structure/project/project_ui_state.h"
#include "undo/undo_stack.h"

#include <QUrl>
#include <QtQmlIntegration/qqmlintegration.h>

#include "operations/operation_dispatcher.h"

namespace zrythm::frontends::gui::old_dsp
{
class QuantizeOptions;
}

namespace zrythm::plugins::discovery
{
class PluginCatalog;
}

namespace zrythm::frontends::gui
{

class NotificationCenter;

/**
 * @brief The project session of the GUI.
 *
 * A bootstrap::Session with the objects the views need: the arranger
 * object models, the editor functions, the operators, the transport
 * controller, the selection source, the generic plugin UI controller,
 * the modular project model, the recording coordinator with its
 * materializer, and the application clipboard. QML accesses UI
 * components (tool, clipEditor, timeline, snapGrids) via the uiState
 * property.
 */
class ProjectSession : public bootstrap::Session
{
  Q_OBJECT
  Q_PROPERTY (QString title READ title WRITE setTitle NOTIFY titleChanged FINAL)
  Q_PROPERTY (
    zrythm::structure::project::Project * project READ project CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::structure::project::ProjectUiState * uiState READ uiState CONSTANT
      FINAL)
  Q_PROPERTY (zrythm::undo::UndoStack * undoStack READ undoStack CONSTANT FINAL)
  Q_PROPERTY (
    bool hasUnsavedChanges READ hasUnsavedChanges NOTIFY
      hasUnsavedChangesChanged FINAL)
  Q_PROPERTY (
    zrythm::operations::OperationDispatcher * operationDispatcher READ
      operationDispatcher CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::TimelineArrangerObjectsModel *
      timelineArrangerObjects READ timelineArrangerObjects CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::EditorArrangerObjectsModel * editorArrangerObjects
      READ editorArrangerObjects CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::EditorFunctionRegistry * editorFunctions READ
      editorFunctions CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::ArrangerObjectCreator * arrangerObjectCreator READ
      arrangerObjectCreator CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::actions::ClipOperator * clipOperator READ clipOperator CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::actions::ChordPadBankOperator * chordPadBankOperator READ
      chordPadBankOperator CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::actions::ArrangerObjectSelectionOperator * arrangerObjectSelectionOperator
      READ arrangerObjectSelectionOperator CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::actions::TrackCreator * trackCreator READ trackCreator CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::actions::TrackCollectionOperator * trackCollectionOperator READ
      trackCollectionOperator CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::actions::PluginImporter * pluginImporter READ pluginImporter
      CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::actions::PluginOperator * pluginOperator READ pluginOperator
      CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::actions::ProcessorParameterOperator * processorParameterOperator
      READ processorParameterOperator CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::actions::PortConnectionOperator * portConnectionOperator READ
      portConnectionOperator CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::qquick::GenericPluginUiController *
      genericPluginUiController READ genericPluginUiController CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::ModularProjectModel * modularProjectModel READ
      modularProjectModel CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::actions::FileImporter * fileImporter READ fileImporter CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::TransportController * transportController READ
      transportController CONSTANT FINAL)
  Q_PROPERTY (
    QString projectDirectory READ projectDirectory WRITE setProjectDirectory
      NOTIFY projectDirectoryChanged FINAL)
  Q_PROPERTY (
    zrythm::frontends::mcp::McpEndpoint * mcpEndpoint READ mcpEndpoint CONSTANT
      FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::SelectionSource * selectionSource READ
      selectionSource CONSTANT FINAL)
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  /**
   * @param notification_center Shows the status messages of the
   * session's operations. The session keeps no ownership of it.
   * @param quit_request Ends the application when a session operation
   * asks for it.
   * @param load_request Opens another project in place of this one
   * when a session operation asks for it.
   * @param script_run_starter Runs the scripts of the session's
   * app.run_script calls.
   * @param script_check_request Checks the syntax of the scripts of
   * the session's app.check_script calls.
   * @param plugin_catalog The catalog of the installed plugins, which
   * the plugin operations of the session read.
   */
  ProjectSession (
    utils::AppSettings                                    &app_settings,
    services::Clipboard                                   &clipboard,
    utils::IObjectRegistry                                &app_registry,
    utils::QObjectUniquePtr<structure::project::Project> &&project,
    NotificationCenter                                    &notification_center,
    operations::QuitRequest                                quit_request,
    bootstrap::Session::ProjectLoadRequest                 load_request,
    operations::ScriptRunStarter                           script_run_starter,
    operations::ScriptCheckRequest                         script_check_request,
    plugins::discovery::PluginCatalog                     &plugin_catalog);

  ~ProjectSession () override;

  // The accessors of the QML properties of the session core, each
  // named after its property
  void    setTitle (const QString &title) { Session::set_title (title); }
  QString projectDirectory () const { return Session::project_directory (); }
  void    setProjectDirectory (const QString &directory)
  {
    Session::set_project_directory (directory);
  }
  structure::project::ProjectUiState * uiState () const
  {
    return Session::ui_state ();
  }
  undo::UndoStack * undoStack () const { return Session::undo_stack (); }

  /**
   * Whether the project changed since its last successful save
   * (Session::has_unsaved_changes()).
   */
  bool hasUnsavedChanges () const { return Session::has_unsaved_changes (); }

  /** Whether a save of the project is running (Session::is_saving()). */
  bool isSaving () const { return Session::is_saving (); }

  /** The session's operation dispatcher. */
  operations::OperationDispatcher * operationDispatcher () const
  {
    return Session::operation_dispatcher ();
  }
  TimelineArrangerObjectsModel *             timelineArrangerObjects () const;
  EditorArrangerObjectsModel *               editorArrangerObjects () const;
  EditorFunctionRegistry *                   editorFunctions () const;
  ArrangerObjectCreator *                    arrangerObjectCreator () const;
  zrythm::actions::ClipOperator *            clipOperator () const;
  zrythm::actions::ChordPadBankOperator *    chordPadBankOperator () const;
  zrythm::actions::TrackCreator *            trackCreator () const;
  zrythm::actions::TrackCollectionOperator * trackCollectionOperator () const;
  actions::PluginImporter *                  pluginImporter () const;
  actions::PluginOperator *                  pluginOperator () const;
  actions::ProcessorParameterOperator * processorParameterOperator () const;
  actions::PortConnectionOperator *     portConnectionOperator () const;
  qquick::GenericPluginUiController *   genericPluginUiController () const;
  ModularProjectModel *                 modularProjectModel () const;
  actions::FileImporter *               fileImporter () const;
  TransportController *                 transportController () const;
  dsp::RecordingCoordinator *           recordingCoordinator () const;

  /** The MCP endpoint of the session. */
  mcp::McpEndpoint * mcpEndpoint () const { return Session::mcp_endpoint (); }

  /** The selections of the session's views, by scope. */
  SelectionSource * selectionSource () const;

  /**
   * @brief Returns the session's arranger object selection operator.
   *
   * Selection-based operations take the caller's selection model as an
   * argument, so the operator holds no per-view state.
   */
  zrythm::actions::ArrangerObjectSelectionOperator *
  arrangerObjectSelectionOperator () const;

  /**
   * @brief Saves the project to the current project directory.
   *
   * On success, the undo history position at the time of the call becomes
   * the saved state, so hasUnsavedChanges() is false until the next edit.
   *
   * @return A QFutureQmlWrapper that resolves to the saved project path on
   * success.
   * @pre projectDirectory must be set.
   */
  Q_INVOKABLE qquick::QFutureQmlWrapper * save ();

  /**
   * @brief Saves the project to a new directory created inside the given
   * parent directory and named after the project name.
   *
   * Updates projectDirectory and title on success, and makes the undo
   * history position at the time of the call the saved state. The call is
   * refused, resolving to an empty result, when the name is invalid, the
   * parent is not an absolute path, the target holds unrelated files, the
   * target cannot be inspected, or the target holds a project and
   * @p overwrite_existing_project is false.
   *
   * @param parent_directory Directory to create the project directory in.
   * @param name Project name, used as the new directory's name.
   * @param overwrite_existing_project Whether to replace an existing
   * project at the target. The replaced project's file is overwritten;
   * its other files stay on disk.
   * @return A QFutureQmlWrapper that resolves to the saved project path on
   * success.
   */
  Q_INVOKABLE qquick::QFutureQmlWrapper * saveAs (
    const QUrl    &parent_directory,
    const QString &name,
    bool           overwrite_existing_project);

private:
  // Application-wide object clipboard (shared across project sessions)
  services::Clipboard &clipboard_;

  // Unified arranger object models (timeline-wide and open-clip)
  utils::QObjectUniquePtr<TimelineArrangerObjectsModel>
    timeline_arranger_objects_;
  utils::QObjectUniquePtr<EditorArrangerObjectsModel> editor_arranger_objects_;
  utils::QObjectUniquePtr<EditorFunctionRegistry>     editor_functions_;

  // Quantize options for MIDI editing
  std::unique_ptr<old_dsp::QuantizeOptions> quantize_opts_editor_;
  std::unique_ptr<old_dsp::QuantizeOptions> quantize_opts_timeline_;

  // Action handlers for user operations
  utils::QObjectUniquePtr<ArrangerObjectCreator> arranger_object_creator_;
  utils::QObjectUniquePtr<actions::ClipOperator> clip_operator_;
  utils::QObjectUniquePtr<actions::ChordPadBankOperator> chord_pad_bank_operator_;
  utils::QObjectUniquePtr<actions::ArrangerObjectSelectionOperator>
    arranger_object_selection_operator_;
  utils::QObjectUniquePtr<actions::TrackCreator> track_creator_;
  utils::QObjectUniquePtr<actions::TrackCollectionOperator>
    track_collection_operator_;
  utils::QObjectUniquePtr<qquick::GenericPluginUiController>
                                               generic_plugin_ui_controller_;
  utils::QObjectUniquePtr<ModularProjectModel> modular_project_model_;
  utils::QObjectUniquePtr<actions::PluginImporter> plugin_importer_;
  utils::QObjectUniquePtr<actions::PluginOperator> plugin_operator_;
  utils::QObjectUniquePtr<actions::ProcessorParameterOperator>
    processor_parameter_operator_;
  utils::QObjectUniquePtr<actions::PortConnectionOperator>
                                                     port_connection_operator_;
  utils::QObjectUniquePtr<actions::FileImporter>     file_importer_;
  utils::QObjectUniquePtr<TransportController>       transport_controller_;
  utils::QObjectUniquePtr<dsp::RecordingCoordinator> recording_coordinator_;
  utils::QObjectUniquePtr<bootstrap::RecordingMaterializer>
    recording_materializer_;

  // The selections of the session's views, read by the selection
  // provider of the session core. The provider runs only inside a
  // dispatched operation, on the session's thread. No dispatch runs
  // while the session is constructed or destroyed, so the provider
  // never reads this pointer while null or after this member is
  // destroyed.
  utils::QObjectUniquePtr<SelectionSource> selection_source_;
};

} // namespace zrythm::frontends::gui
