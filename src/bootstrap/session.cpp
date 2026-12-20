// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <cstdint>
#include <exception>
#include <expected>
#include <functional>
#include <string_view>
#include <system_error>
#include <utility>

#include "utils/format_qt.h"
#include <fmt/std.h>

#include "bootstrap/session.h"
#include "frontends/mcp/mcp_service.h"
#include "services/project_file.h"
#include "structure/project/project.h"
#include "structure/project/project_directory.h"
#include "structure/project/project_graph_builder.h"
#include "structure/project/project_ui_state.h"
#include "structure/tracks/channel_send.h"
#include "structure/tracks/track_processor.h"
#include "undo/undo_stack.h"
#include "utils/app_settings.h"
#include "utils/composite_object_registry.h"
#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/logger.h"
#include "utils/qfuture_outcome.h"
#include "utils/utf8_string.h"
#include "utils/version.h"

#include <QFileInfo>
#include <QFuture>
#include <QFutureWatcher>

#include "operations/app_operations.h"
#include "operations/builtin_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_registry.h"
#include "operations/transaction_tracker.h"
#include <fmt/format.h>

namespace zrythm::bootstrap
{

namespace
{

/**
 * The refusal for a save that could not start: Unavailable, with the
 * message of the exception @p error.
 */
utils::RefusalReason
save_start_refusal (std::exception_ptr error)
{
  try
    {
      std::rethrow_exception (error);
    }
  catch (const std::exception &e)
    {
      return {
        .kind = utils::RefusalKind::Unavailable,
        .text = utils::Utf8String::from_utf8_encoded_string (
          fmt::format ("the save could not start: {}", e.what ()))
      };
    }
  catch (...)
    {
      return {
        .kind = utils::RefusalKind::Unavailable,
        .text = utils::Utf8String::from_utf8_encoded_string (
          "the save could not start")
      };
    }
}

/** A finished future whose error is the text of @p reason. */
QFuture<QString>
failed_save_future (const utils::RefusalReason &reason)
{
  return QtFuture::makeExceptionalFuture<QString> (std::make_exception_ptr (
    utils::ZrythmException (reason.text.to_qstring ())));
}

/**
 * Checks whether the project can be saved to the directory that
 * parent-directory/name names.
 *
 * @param overwrite_existing_project Whether a project at the target
 * may be replaced.
 * @return No value when the target can hold the project, or the
 * reason: InvalidParameter when the name is not a file name, when the
 * parent is not an absolute path, or when the target holds unrelated
 * files; NotFound when the parent directory does not exist or is not
 * a directory; Unavailable when the parent directory or the target
 * cannot be inspected; AlreadyExists when the target holds a project
 * that may not be replaced.
 */
std::expected<void, utils::RefusalReason>
check_save_as_target (
  const std::filesystem::path &parent_directory,
  const utils::Utf8String     &name,
  bool                         overwrite_existing_project)
{
  if (!utils::io::is_valid_file_name (name.view ()))
    {
      return std::unexpected (
        utils::RefusalReason{
          .kind = utils::RefusalKind::InvalidParameter,
          .text = utils::Utf8String::from_utf8_encoded_string (
            fmt::format (
              "'{}' cannot be used as a project name", name.view ())) });
    }

  const auto parent_path =
    utils::io::path_strip_trailing_separators (parent_directory);
  if (parent_path.empty () || parent_path.is_relative ())
    {
      return std::unexpected (
        utils::RefusalReason{
          .kind = utils::RefusalKind::InvalidParameter,
          .text = utils::Utf8String::from_utf8_encoded_string (
            fmt::format (
              "'{}' is not an absolute directory path",
              utils::Utf8String::from_path (parent_path).view ())) });
    }

  // The parent directory must exist: the save creates the project
  // directory, and a missing parent is a wrong path
  using structure::project::DirectoryContent;
  switch (structure::project::classify_directory (parent_path))
    {
    case DirectoryContent::NonExistent:
      return std::unexpected (
        utils::RefusalReason{
          .kind = utils::RefusalKind::NotFound,
          .text = utils::Utf8String::from_utf8_encoded_string (
            fmt::format (
              "'{}' does not exist",
              utils::Utf8String::from_path (parent_path).view ())) });
    case DirectoryContent::Unknown:
      return std::unexpected (
        utils::RefusalReason{
          .kind = utils::RefusalKind::Unavailable,
          .text = utils::Utf8String::from_utf8_encoded_string (
            fmt::format (
              "'{}' cannot be inspected",
              utils::Utf8String::from_path (parent_path).view ())) });
    case DirectoryContent::Empty:
    case DirectoryContent::ContainsProjectFile:
    case DirectoryContent::OtherContent:
      break;
    }
  if (!QFileInfo (utils::Utf8String::from_path (parent_path).to_qstring ())
         .isDir ())
    {
      return std::unexpected (
        utils::RefusalReason{
          .kind = utils::RefusalKind::NotFound,
          .text = utils::Utf8String::from_utf8_encoded_string (
            fmt::format (
              "'{}' is not a directory",
              utils::Utf8String::from_path (parent_path).view ())) });
    }

  const auto target = parent_path / name.to_path ();
  switch (structure::project::classify_save_target (parent_path, name))
    {
    case DirectoryContent::NonExistent:
    case DirectoryContent::Empty:
      return {};
    case DirectoryContent::ContainsProjectFile:
      if (overwrite_existing_project)
        {
          return {};
        }
      return std::unexpected (
        utils::RefusalReason{
          .kind = utils::RefusalKind::AlreadyExists,
          .text = utils::Utf8String::from_utf8_encoded_string (
            fmt::format (
              "a project already exists at '{}'",
              utils::Utf8String::from_path (target).view ())) });
    case DirectoryContent::OtherContent:
      return std::unexpected (
        utils::RefusalReason{
          .kind = utils::RefusalKind::InvalidParameter,
          .text = utils::Utf8String::from_utf8_encoded_string (
            fmt::format (
              "'{}' holds unrelated files or is not a directory",
              utils::Utf8String::from_path (target).view ())) });
    case DirectoryContent::Unknown:
      break;
    }
  return std::unexpected (
    utils::RefusalReason{
      .kind = utils::RefusalKind::Unavailable,
      .text = utils::Utf8String::from_utf8_encoded_string (
        fmt::format (
          "'{}' cannot be inspected",
          utils::Utf8String::from_path (target).view ())) });
}

} // namespace

class Session::Impl
{
public:
  /** Receives how a tracked save ended; see track_save(). */
  using SaveEnded = std::function<
    void (const utils::FutureOutcome &outcome, const QString &saved_path)>;

  /**
   * The way the app.run_script calls of the session run their
   * scripts: through @p starter against the dispatcher of @p impl, or
   * no way without a starter.
   *
   * The dispatcher is constructed after the environment, so the hook
   * reads it when a call comes.
   */
  [[nodiscard]] static operations::ScriptRunRequest
  make_script_run_request (Impl &impl, operations::ScriptRunStarter starter)
  {
    if (!starter)
      {
        return {};
      }
    return operations::ScriptRunRequest{
      [&impl, run_starter = std::move (starter)] (
        std::string_view source, std::string_view name) {
        return run_starter (*impl.operation_dispatcher_, source, name);
      }
    };
  }

  Impl (
    Session                                       &session,
    utils::AppSettings                            &app_settings,
    utils::IObjectRegistry                        &app_registry,
    services::Clipboard                           &clipboard,
    std::unique_ptr<structure::project::Project> &&project,
    HostHooks                                      hooks,
    plugins::discovery::PluginCatalog             &plugin_catalog)
      : session_ (session), app_settings_ (app_settings),
        project_ (project.release ()),
        composite_registry_ (
          std::make_unique<utils::CompositeObjectRegistry> (
            project_->get_registry (),
            app_registry)),
        ui_state_ (
          utils::make_qobject_unique<
            structure::project::ProjectUiState> (*project_, app_settings_)),
        undo_stack_ (
          utils::make_qobject_unique<undo::UndoStack> (
            [this] (auto action, bool rebuild_graph) {
              project_->engine ()->with_paused_processing (
                std::move (action), rebuild_graph);
            },
            &session)),
        load_request_ (std::move (hooks.load_request)),
        operation_environment_ (
          std::make_unique<operations::OperationEnvironment> (
            *composite_registry_,
            project_->get_registry (),
            *undo_stack_,
            *project_->tracklist ()->collection (),
            *project_->track_factory_,
            *project_->tracklist ()->trackRouting (),
            *project_->tracklist ()->channelSendRouting (),
            *project_->tracklist ()->singletonTracks (),
            *project_->port_connections_manager_,
            *project_->arrangerObjectFactory (),
            *project_->tempoObjectManager (),
            *project_->getTempoMap (),
            *project_->clipLauncher ()->scenes (),
            project_->getTransport (),
            operations::SessionHooks{
              .send_connectivity_query =
                [this] (
                  const structure::tracks::ChannelSend &send,
                  const dsp::Port                      &destination) {
                  const auto &out_port =
                    send.is_audio ()
                      ? static_cast<const dsp::Port &> (
                          send.get_stereo_out_port ())
                      : static_cast<const dsp::Port &> (send.get_midi_out_port ());
                  return structure::project::ProjectGraphBuilder::
                    port_wiring_refusal_reason (*project_, out_port, destination);
                },
              .port_connectivity_query =
                [this] (const dsp::Port &src, const dsp::Port &dest) {
                  return structure::project::ProjectGraphBuilder::
                    port_wiring_refusal_reason (*project_, src, dest);
                },
              .selection_provider = std::move (hooks.selection_provider),
              .status_message_sink = std::move (hooks.status_message_sink),
              .quit_request = std::move (hooks.quit_request),
              .save_request = [this] ()
                -> std::expected<operations::SaveStart, utils::RefusalReason> {
                return start_save_request ();
              },
              .save_as_request =
                [this] (
                  const std::filesystem::path &directory,
                  bool                         overwrite_existing_project)
                -> std::expected<operations::SaveStart, utils::RefusalReason> {
                return start_save_as_request (
                  directory, overwrite_existing_project);
              },
              .load_request =
                [this] (
                  const std::filesystem::path &project_dir,
                  bool                         discard_unsaved_changes)
                -> std::expected<void, utils::RefusalReason> {
                return request_load (project_dir, discard_unsaved_changes);
              },
              .script_run_request = make_script_run_request (
                *this,
                std::move (hooks.script_run_starter)),
              .script_check_request = std::move (hooks.script_check_request) },
            operations::ClipboardSupport (
              clipboard,
              project_->projectRegistry (),
              [this] () -> QString {
                return project_->project_id ().toString (QUuid::WithoutBraces);
              }),
            operations::PluginSupport (
              plugin_catalog,
              project_->pluginFactory (),
              *project_->modulators ()),
            ui_state_->chordPadBank ())),
        operation_registry_ (std::make_unique<operations::OperationRegistry> ()),
        operation_dispatcher_ (
          utils::make_qobject_unique<operations::OperationDispatcher> (
            *operation_registry_,
            *operation_environment_,
            &session))
  {
    project_->setParent (&session);

    undo_stack_->set_undo_limit (app_settings_.undoStackLength ());
    QObject::connect (
      &app_settings_, &utils::AppSettings::undoStackLengthChanged,
      undo_stack_.get (),
      [this] (int limit) { undo_stack_->set_undo_limit (limit); });

    // indexChanged is emitted on every history change, also when a push
    // merges into the top applied entry and the index stays the same
    QObject::connect (
      undo_stack_.get (), &undo::UndoStack::indexChanged, undo_stack_.get (),
      [this] { update_has_unsaved_changes (); });

    operations::register_builtin_operations (*operation_registry_);
    // A transaction that its caller forgets to end refuses the edits of
    // every other caller: the idle lease ends it
    operation_environment_->transactions ().set_idle_timeout (
      operations::TransactionTracker::kDefaultIdleTimeout);

    mcp_service_ = utils::make_qobject_unique<frontends::mcp::McpService> (
      *operation_registry_, *operation_dispatcher_, *undo_stack_, &session);
    const auto apply_mcp_settings = [this] () {
      // The environment configuration wins over the settings: it is the
      // non-interactive path for headless and CI runs.
      if (const auto config = frontends::mcp::mcp_config_from_environment ())
        {
          mcp_service_->apply_config (*config);
          return;
        }
      frontends::mcp::McpServiceConfig config;
      config.enabled = app_settings_.mcpEnabled ();
      config.port = app_settings_.mcpPort ();
      config.tokens =
        frontends::mcp::parse_token_entries (app_settings_.mcpTokens ());
      mcp_service_->apply_config (config);
    };
    apply_mcp_settings ();
    QObject::connect (
      &app_settings_, &utils::AppSettings::mcpEnabledChanged,
      mcp_service_.get (), apply_mcp_settings);
    QObject::connect (
      &app_settings_, &utils::AppSettings::mcpPortChanged, mcp_service_.get (),
      apply_mcp_settings);
    QObject::connect (
      &app_settings_, &utils::AppSettings::mcpTokensChanged,
      mcp_service_.get (), apply_mcp_settings);

    project_->set_audio_input_selection_provider (
      [this] (const structure::tracks::Track::Uuid &uuid)
        -> dsp::AudioInputSelection * {
        return ui_state_->find_audio_input_selection (uuid);
      });

    project_->set_midi_input_selection_provider (
      [this] (const structure::tracks::Track::Uuid &uuid)
        -> dsp::MidiInputSelection * {
        return ui_state_->find_midi_input_selection (uuid);
      });

    auto rebuild_graph = [this] {
      project_->engine ()->graph_dispatcher ().rebuild_graph ();
    };
    QObject::connect (
      ui_state_.get (),
      &structure::project::ProjectUiState::audioInputSelectionChanged,
      ui_state_.get (), rebuild_graph);
    QObject::connect (
      ui_state_.get (),
      &structure::project::ProjectUiState::midiInputDeviceChanged,
      ui_state_.get (), rebuild_graph);
    QObject::connect (
      project_->port_connections_manager_.get (),
      &structure::project::PortConnectionsManager::connectionsChanged,
      project_->port_connections_manager_.get (), rebuild_graph);

    wire_midi_input_selections_to_tracks ();
    wire_chord_track_to_pad_bank ();
  }

  void set_title (const QString &title)
  {
    const auto std_str = utils::Utf8String::from_qstring (title);
    if (title_ == std_str)
      return;

    title_ = std_str;
    Q_EMIT session_.titleChanged (title);
  }

  void set_project_directory (const QString &directory)
  {
    auto path = utils::Utf8String::from_qstring (directory).to_path ();
    if (project_directory_ == path)
      return;

    project_directory_ = path;
    Q_EMIT session_.projectDirectoryChanged (directory);
  }

  QFuture<QString> start_save ()
  {
    assert (!project_directory_.empty ());

    auto started = start_save_to (project_directory_, {});
    if (!started)
      {
        return failed_save_future (started.error ());
      }
    return std::move (*started);
  }

  /**
   * Starts a save of the project to @p directory and tracks it.
   *
   * When the save succeeds, the undo history position at the call
   * becomes the saved state; then @p ended runs with how the save
   * ended and with the path of a save that succeeded.
   *
   * @return The future of the save, or the reason when a save is
   * already running or the save could not start.
   */
  std::expected<QFuture<QString>, utils::RefusalReason>
  start_save_to (const std::filesystem::path &directory, SaveEnded ended)
  {
    // Each save serializes the whole project, so one runs at a time
    if (saves_in_flight_ > 0)
      {
        return std::unexpected (
          utils::RefusalReason{
            .kind = utils::RefusalKind::InvalidState,
            .text = utils::Utf8String::from_utf8_encoded_string (
              "a save of the project is already running") });
      }
    const auto       state_id_at_save_start = undo_stack_->stateId ();
    QFuture<QString> future;
    try
      {
        future = services::ProjectSaver::save (
          *project_, *ui_state_, *undo_stack_, utils::get_app_version (),
          directory, false);
      }
    catch (const std::exception &e)
      {
        z_warning ("Save failed to start: {}", e.what ());
        return std::unexpected (save_start_refusal (std::current_exception ()));
      }
    track_save (
      future,
      [this, state_id_at_save_start, on_ended = std::move (ended)] (
        const utils::FutureOutcome &outcome, const QString &saved_path) {
        if (outcome.end == utils::FutureEnd::Succeeded)
          {
            set_saved_state (state_id_at_save_start);
          }
        if (on_ended)
          {
            on_ended (outcome, saved_path);
          }
      });
    return future;
  }

  /**
   * Starts a save of the project to its directory for the save request
   * of the operations.
   *
   * @return The save that started, or the reason when the project has
   * no directory, a save is already running, or the save could not
   * start.
   */
  std::expected<operations::SaveStart, utils::RefusalReason>
  start_save_request ()
  {
    if (project_directory_.empty ())
      {
        return std::unexpected (
          utils::RefusalReason{
            .kind = utils::RefusalKind::InvalidState,
            .text = utils::Utf8String::from_utf8_encoded_string (
              "the project has no directory to save to") });
      }
    auto started = start_save_to (project_directory_, {});
    if (!started)
      {
        return std::unexpected (started.error ());
      }
    return operations::SaveStart{
      .directory = project_directory_, .end = std::move (*started)
    };
  }

  /**
   * Asks the host of the session to open the project in @p project_dir
   * in place of this one, for the load request of the operations.
   *
   * @param discard_unsaved_changes Whether this project may end with
   * unsaved changes.
   * @return No value when the host accepted the request, or the
   * reason when this project has unsaved changes and may not end
   * with them, a save is running, the host cannot open another
   * project, or the host refused the request.
   */
  std::expected<void, utils::RefusalReason> request_load (
    const std::filesystem::path &project_dir,
    bool                         discard_unsaved_changes)
  {
    if (has_unsaved_changes_ && !discard_unsaved_changes)
      {
        return std::unexpected (
          utils::RefusalReason{
            .kind = utils::RefusalKind::InvalidState,
            .text = utils::Utf8String::from_utf8_encoded_string (
              "the project has unsaved changes and discard_unsaved_changes "
              "is false") });
      }
    if (saves_in_flight_ > 0)
      {
        return std::unexpected (
          utils::RefusalReason{
            .kind = utils::RefusalKind::InvalidState,
            .text = utils::Utf8String::from_utf8_encoded_string (
              "a save of the project is running") });
      }
    if (!load_request_)
      {
        return std::unexpected (
          utils::RefusalReason{
            .kind = utils::RefusalKind::Unavailable,
            .text = utils::Utf8String::from_utf8_encoded_string (
              "the host of this session cannot open another project") });
      }
    auto accepted = load_request_ (project_dir);
    if (!accepted)
      {
        return std::unexpected (
          utils::RefusalReason{
            .kind = utils::RefusalKind::InvalidState,
            .text = utils::Utf8String::from_qstring (accepted.error ()) });
      }
    return {};
  }

  /**
   * Starts a Save As of the project to the directory that
   * parent-directory/name names.
   *
   * @return The future of the save, or an empty path at once when
   * the call was refused: another save runs, or the target cannot
   * hold the project (see check_save_as_target()). A refusal is
   * logged.
   */
  QFuture<QString> start_save_as (
    const std::filesystem::path &parent_directory,
    const utils::Utf8String     &name,
    bool                         overwrite_existing_project)
  {
    // A refused call resolves to an empty path at once
    const auto refuse = [] {
      return QtFuture::makeReadyValueFuture (QString ());
    };

    const auto parent_path =
      utils::io::path_strip_trailing_separators (parent_directory);
    auto checked =
      check_save_as_target (parent_path, name, overwrite_existing_project);
    if (!checked)
      {
        z_warning ("Save As refused: {}", checked.error ().text);
        return refuse ();
      }

    auto started = start_save_as_to (parent_path / name.to_path ());
    if (!started)
      {
        // A save that could not start reports its error like a failed
        // save; a call that was refused, because another save runs,
        // ends at once
        if (started.error ().kind == utils::RefusalKind::Unavailable)
          {
            return failed_save_future (started.error ());
          }
        z_warning ("Save As refused: {}", started.error ().text);
        return refuse ();
      }
    return std::move (*started);
  }

  /**
   * Starts a save of the project to @p directory for the Save As
   * request of the operations.
   *
   * @param overwrite_existing_project Whether a project in @p
   * directory may be replaced.
   * @return The save that started, or the reason when @p
   * directory is the directory of the open project, cannot hold the
   * project, a save is already running, or the save could not start.
   */
  std::expected<operations::SaveStart, utils::RefusalReason>
  start_save_as_request (
    const std::filesystem::path &directory,
    bool                         overwrite_existing_project)
  {
    // Saving onto the open project would give it a new identity;
    // saving it is what project.save does
    std::error_code error;
    if (
      !project_directory_.empty ()
      && std::filesystem::equivalent (directory, project_directory_, error))
      {
        return std::unexpected (
          utils::RefusalReason{
            .kind = utils::RefusalKind::InvalidParameter,
            .text = utils::Utf8String::from_utf8_encoded_string (
              fmt::format (
                "'{}' is the directory of the open project: project.save "
                "saves it",
                utils::Utf8String::from_path (directory).view ())) });
      }
    auto checked = check_save_as_target (
      directory.parent_path (),
      utils::Utf8String::from_path (directory.filename ()),
      overwrite_existing_project);
    if (!checked)
      {
        return std::unexpected (checked.error ());
      }
    auto started = start_save_as_to (directory);
    if (!started)
      {
        return std::unexpected (started.error ());
      }
    return operations::SaveStart{
      .directory = directory, .end = std::move (*started)
    };
  }

  /**
   * Starts a Save As of the project to @p directory and tracks it.
   *
   * When the save succeeds, the project directory, the title and the
   * audio pool move to the saved copy.
   *
   * @return The future of the save, or the reason when a save is
   * already running or the save could not start.
   */
  std::expected<QFuture<QString>, utils::RefusalReason>
  start_save_as_to (const std::filesystem::path &directory)
  {
    // The saved copy is a new project: it gets a fresh identity before
    // the new file is written. A save that does not succeed restores
    // the previous identity.
    const auto previous_id = project_->project_id ();
    project_->regenerate_project_id ();

    const auto restore_identity = [this, previous_id] () {
      project_->set_project_id (previous_id);
    };

    auto started = start_save_to (
      directory,
      [this, directory, restore_identity] (
        const utils::FutureOutcome &outcome, const QString &saved_path) {
        switch (outcome.end)
          {
          case utils::FutureEnd::Failed:
            z_warning ("Save As failed: {}", outcome.error);
            restore_identity ();
            break;
          case utils::FutureEnd::Canceled:
            z_info ("Save As canceled");
            restore_identity ();
            break;
          case utils::FutureEnd::Succeeded:
            // The project directory and the title move to the saved
            // copy
            if (!saved_path.isEmpty ())
              {
                set_project_directory (saved_path);
                // The saved copy's pool holds the blocks from now on.
                project_->set_project_directory (
                  utils::Utf8String::from_qstring (saved_path).to_path ());
                set_title (
                  utils::Utf8String::from_path (
                    utils::io::path_get_basename (directory))
                    .to_qstring ());
              }
            break;
          }
      });
    if (!started)
      {
        restore_identity ();
      }
    return started;
  }

  Session            &session_;
  utils::AppSettings &app_settings_;

  utils::Utf8String     title_;
  std::filesystem::path project_directory_;

  // UndoStack::stateId() at the last successful save; 0 matches a history
  // with no applied entry
  std::uint64_t saved_state_id_{};
  bool          has_unsaved_changes_{ false };

  /** The number of saves that have not ended yet. */
  int saves_in_flight_{};

  utils::QObjectUniquePtr<structure::project::Project> project_;

  // Resolves the project registry and the application registry; the
  // operations of the session dispatch against this composite
  std::unique_ptr<utils::CompositeObjectRegistry> composite_registry_;

  // Serializable UI state (tool, clipEditor, timeline, snapGrids)
  utils::QObjectUniquePtr<structure::project::ProjectUiState> ui_state_;

  utils::QObjectUniquePtr<undo::UndoStack> undo_stack_;

  /** The host's way to open another project in place of this one. */
  ProjectLoadRequest load_request_;

  std::unique_ptr<operations::OperationEnvironment> operation_environment_;
  std::unique_ptr<operations::OperationRegistry>    operation_registry_;
  utils::QObjectUniquePtr<operations::OperationDispatcher> operation_dispatcher_;

  /** The MCP frontend exposing the operations over the operations API. */
  utils::QObjectUniquePtr<frontends::mcp::McpService> mcp_service_;

private:
  /**
   * Counts @p future as a running save until it ends, then applies the
   * outcome of the save, calls @p ended with how it ended and with the
   * saved path of a save that succeeded, reports a failed save through
   * saveFailed(), and reports the end of the save through
   * savingChanged() last.
   */
  void track_save (QFuture<QString> future, SaveEnded ended)
  {
    ++saves_in_flight_;
    if (saves_in_flight_ == 1)
      {
        Q_EMIT session_.savingChanged ();
      }
    // The watcher lives until the save ends, also when the save fails or
    // is canceled.
    auto * watcher = new QFutureWatcher<QString> (&session_);
    QObject::connect (
      watcher, &QFutureWatcherBase::finished, watcher,
      [this, watcher, future, on_ended = std::move (ended)] () mutable {
        --saves_in_flight_;
        watcher->deleteLater ();
        const auto outcome = utils::future_outcome (future);
        on_ended (
          outcome,
          outcome.end == utils::FutureEnd::Succeeded
            ? future.result ()
            : QString ());
        if (outcome.end == utils::FutureEnd::Failed)
          {
            Q_EMIT session_.saveFailed (outcome.error);
          }
        // A listener of savingChanged() may end the session or the
        // application, so everything the save still reports comes first
        if (saves_in_flight_ == 0)
          {
            Q_EMIT session_.savingChanged ();
          }
      });
    watcher->setFuture (std::move (future));
  }

  /** Sets the saved state and updates has_unsaved_changes_. */
  void set_saved_state (std::uint64_t state_id)
  {
    saved_state_id_ = state_id;
    update_has_unsaved_changes ();
  }

  /** Recomputes has_unsaved_changes_ from the undo history. */
  void update_has_unsaved_changes ()
  {
    const bool unsaved = undo_stack_->stateId () != saved_state_id_;
    if (unsaved == has_unsaved_changes_)
      return;

    has_unsaved_changes_ = unsaved;
    Q_EMIT session_.hasUnsavedChangesChanged ();
  }

  /** Wires MIDI input selection channel changes to track processors. */
  void wire_midi_input_selections_to_tracks ()
  {
    auto wire_track = [this] (structure::tracks::Track * track) {
      if (track == nullptr || track->input_signal_type () != dsp::PortType::Midi)
        return;
      auto * processor = track->get_track_processor ();
      if (processor == nullptr)
        return;
      auto * selection =
        ui_state_->find_midi_input_selection (track->get_uuid ());
      if (selection == nullptr)
        return;
      processor->set_hw_midi_channel (selection->midiChannel ());
      QObject::connect (
        selection, &dsp::MidiInputSelection::midiChannelChanged, processor,
        [processor, selection] () {
          processor->set_hw_midi_channel (selection->midiChannel ());
        });
    };

    auto * collection = project_->tracklist ()->collection ();
    for (size_t i = 0; i < collection->track_count (); ++i)
      wire_track (collection->get_track_at_index (i));

    QObject::connect (
      collection, &structure::tracks::TrackCollection::rowsInserted, collection,
      [collection, wire_track] (const QModelIndex &, int first, int last) {
        for (int i = first; i <= last; ++i)
          wire_track (collection->get_track_at_index (i));
      });
  }

  /** Sends the notes of the chord pads to the chord track's processor. */
  void wire_chord_track_to_pad_bank ()
  {
    auto * chord_track =
      project_->tracklist ()->singletonTracks ()->chordTrack ();
    if (chord_track == nullptr)
      return;

    auto * pad_bank = ui_state_->chordPadBank ();
    auto * processor = chord_track->get_track_processor ();
    processor->set_chord_pads (pad_bank->pad_table ());
    QObject::connect (
      pad_bank, &structure::project::ChordPadBank::padTableChanged, processor,
      &structure::tracks::TrackProcessor::set_chord_pads);
  }
};

Session::Session (
  utils::AppSettings                            &app_settings,
  utils::IObjectRegistry                        &app_registry,
  services::Clipboard                           &clipboard,
  std::unique_ptr<structure::project::Project> &&project,
  HostHooks                                      hooks,
  plugins::discovery::PluginCatalog             &plugin_catalog,
  QObject *                                      parent)
    : QObject (parent),
      impl_ (
        std::make_unique<Impl> (
          *this,
          app_settings,
          app_registry,
          clipboard,
          std::move (project),
          std::move (hooks),
          plugin_catalog))
{
}

Session::~Session ()
{
  // A save task reads the project until its future ends, so the host
  // keeps the session alive while is_saving() is true
  assert (!is_saving ());

  // A commit needs no cooperation of the engine, and the project closes
  // with the session
  impl_->operation_environment_->transactions ().commit_all ();

  // The engine stops before any object of the session is destroyed, so
  // no audio callback reaches an object that is gone
  impl_->project_->engine ()->deactivate ();
}

QString
Session::title () const
{
  return impl_->title_.to_qstring ();
}

void
Session::set_title (const QString &title)
{
  impl_->set_title (title);
}

QString
Session::project_directory () const
{
  return utils::Utf8String::from_path (impl_->project_directory_).to_qstring ();
}

void
Session::set_project_directory (const QString &directory)
{
  impl_->set_project_directory (directory);
}

structure::project::Project *
Session::project () const
{
  return impl_->project_.get ();
}

structure::project::ProjectUiState *
Session::ui_state () const
{
  return impl_->ui_state_.get ();
}

undo::UndoStack *
Session::undo_stack () const
{
  return impl_->undo_stack_.get ();
}

bool
Session::has_unsaved_changes () const
{
  return impl_->has_unsaved_changes_;
}

bool
Session::is_saving () const
{
  return impl_->saves_in_flight_ > 0;
}

bool
Session::is_running_a_script () const
{
  return impl_->operation_environment_->jobs ().is_running (
    operations::kAppRunScriptId);
}

operations::OperationDispatcher *
Session::operation_dispatcher () const
{
  return impl_->operation_dispatcher_.get ();
}

operations::OperationEnvironment *
Session::operation_environment () const
{
  return impl_->operation_environment_.get ();
}

const operations::OperationRegistry *
Session::operation_registry () const
{
  return impl_->operation_registry_.get ();
}

frontends::mcp::McpEndpoint *
Session::mcp_endpoint () const
{
  return impl_->mcp_service_.get ();
}

QFuture<QString>
Session::start_save ()
{
  return impl_->start_save ();
}

QFuture<QString>
Session::start_save_as (
  const std::filesystem::path &parent_directory,
  const utils::Utf8String     &name,
  bool                         overwrite_existing_project)
{
  return impl_->start_save_as (
    parent_directory, name, overwrite_existing_project);
}

utils::AppSettings &
Session::app_settings () const
{
  return impl_->app_settings_;
}

} // namespace zrythm::bootstrap
