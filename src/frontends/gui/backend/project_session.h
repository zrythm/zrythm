// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <expected>
#include <filesystem>
#include <functional>

#include "bootstrap/recording_materializer.h"
#include "bootstrap/session.h"
#include "dsp/recording_coordinator.h"
#include "frontends/gui/backend/arranger_object_creator.h"
#include "frontends/gui/backend/arranger_object_selection_operator.h"
#include "frontends/gui/backend/chord_pad_bank_operator.h"
#include "frontends/gui/backend/clip_operator.h"
#include "frontends/gui/backend/editor_arranger_objects_model.h"
#include "frontends/gui/backend/editor_function_registry.h"
#include "frontends/gui/backend/file_importer.h"
#include "frontends/gui/backend/modular_project_model.h"
#include "frontends/gui/backend/operation_reporter.h"
#include "frontends/gui/backend/parameter_operator.h"
#include "frontends/gui/backend/plugin_importer.h"
#include "frontends/gui/backend/plugin_operator.h"
#include "frontends/gui/backend/port_connection_operator.h"
#include "frontends/gui/backend/selection_source.h"
#include "frontends/gui/backend/timeline_arranger_objects_model.h"
#include "frontends/gui/backend/track_collection_operator.h"
#include "frontends/gui/backend/track_creator.h"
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
 * object models, the editor functions, the object creator, the shells
 * over the operations (the arranger object selection, the clips, the
 * chord pads, the parameters, the plugins, the files, the port
 * connections and the tracks), the reporter of the calls that did not
 * apply, the transport controller, the selection source, the generic
 * plugin UI controller, the modular project model, the recording
 * coordinator with its materializer, and the application clipboard.
 * QML accesses UI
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
    zrythm::frontends::gui::OperationReporter * operationReporter READ
      operationReporter CONSTANT FINAL)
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
    zrythm::frontends::gui::ClipOperator * clipOperator READ clipOperator
      CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::ChordPadBankOperator * chordPadBankOperator READ
      chordPadBankOperator CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::ArrangerObjectSelectionOperator *
      arrangerObjectSelectionOperator READ arrangerObjectSelectionOperator
        CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::TrackCreator * trackCreator READ trackCreator
      CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::TrackCollectionOperator * trackCollectionOperator
      READ trackCollectionOperator CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::PluginImporter * pluginImporter READ pluginImporter
      CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::PluginOperator * pluginOperator READ pluginOperator
      CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::ProcessorParameterOperator *
      processorParameterOperator READ processorParameterOperator CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::PortConnectionOperator * portConnectionOperator READ
      portConnectionOperator CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::qquick::GenericPluginUiController *
      genericPluginUiController READ genericPluginUiController CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::ModularProjectModel * modularProjectModel READ
      modularProjectModel CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::frontends::gui::FileImporter * fileImporter READ fileImporter
      CONSTANT FINAL)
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
   * session's operations and the reports of its operation calls. The
   * session keeps no ownership of it.
   * @param hooks The callouts of the host. The session fills the
   * selection provider and the status message sink itself, from its
   * selection source and from @p notification_center; the values given
   * in those two fields are ignored.
   * @param plugin_catalog The catalog of the installed plugins, which
   * the plugin operations of the session read.
   */
  ProjectSession (
    utils::AppSettings                                    &app_settings,
    services::Clipboard                                   &clipboard,
    utils::IObjectRegistry                                &app_registry,
    utils::QObjectUniquePtr<structure::project::Project> &&project_ptr,
    NotificationCenter                                    &notification_center,
    bootstrap::Session::HostHooks                          hooks,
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

  /** The reporter of the operation calls of the session's shells. */
  OperationReporter * operationReporter () const
  {
    return operation_reporter_.get ();
  }

  TimelineArrangerObjectsModel *      timelineArrangerObjects () const;
  EditorArrangerObjectsModel *        editorArrangerObjects () const;
  EditorFunctionRegistry *            editorFunctions () const;
  ArrangerObjectCreator *             arrangerObjectCreator () const;
  ClipOperator *                      clipOperator () const;
  ChordPadBankOperator *              chordPadBankOperator () const;
  TrackCreator *                      trackCreator () const;
  TrackCollectionOperator *           trackCollectionOperator () const;
  PluginImporter *                    pluginImporter () const;
  PluginOperator *                    pluginOperator () const;
  ProcessorParameterOperator *        processorParameterOperator () const;
  PortConnectionOperator *            portConnectionOperator () const;
  qquick::GenericPluginUiController * genericPluginUiController () const;
  ModularProjectModel *               modularProjectModel () const;
  FileImporter *                      fileImporter () const;
  TransportController *               transportController () const;
  dsp::RecordingCoordinator *         recordingCoordinator () const;

  /** The MCP endpoint of the session. */
  mcp::McpEndpoint * mcpEndpoint () const { return Session::mcp_endpoint (); }

  /** The selections of the session's views, by scope. */
  SelectionSource * selectionSource () const;

  /**
   * @brief Returns the session's editor of the arranger object
   * selection.
   *
   * Selection-based operations take the caller's selection model as an
   * argument, so the editor holds no per-view state.
   */
  ArrangerObjectSelectionOperator * arrangerObjectSelectionOperator () const;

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

  // The reporter of the shells below, created before them and destroyed
  // after them
  utils::QObjectUniquePtr<OperationReporter> operation_reporter_;

  // Shells for user operations
  utils::QObjectUniquePtr<ArrangerObjectCreator> arranger_object_creator_;
  utils::QObjectUniquePtr<ClipOperator>          clip_operator_;
  utils::QObjectUniquePtr<ChordPadBankOperator>  chord_pad_bank_operator_;
  utils::QObjectUniquePtr<ArrangerObjectSelectionOperator>
                                        arranger_object_selection_operator_;
  utils::QObjectUniquePtr<TrackCreator> track_creator_;
  utils::QObjectUniquePtr<TrackCollectionOperator> track_collection_operator_;
  utils::QObjectUniquePtr<qquick::GenericPluginUiController>
                                               generic_plugin_ui_controller_;
  utils::QObjectUniquePtr<ModularProjectModel> modular_project_model_;
  utils::QObjectUniquePtr<PluginImporter>      plugin_importer_;
  utils::QObjectUniquePtr<PluginOperator>      plugin_operator_;
  utils::QObjectUniquePtr<ProcessorParameterOperator>
                                                  processor_parameter_operator_;
  utils::QObjectUniquePtr<PortConnectionOperator> port_connection_operator_;
  utils::QObjectUniquePtr<FileImporter>           file_importer_;
  utils::QObjectUniquePtr<TransportController>    transport_controller_;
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
