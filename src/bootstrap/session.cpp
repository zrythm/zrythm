// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <cstdint>
#include <exception>
#include <utility>

#include "utils/format_qt.h"
#include <fmt/std.h>

#include "bootstrap/session.h"
#include "controllers/project_saver.h"
#include "frontends/mcp/mcp_service.h"
#include "structure/project/project.h"
#include "structure/project/project_directory.h"
#include "structure/project/project_graph_builder.h"
#include "structure/project/project_ui_state.h"
#include "structure/tracks/channel_send.h"
#include "structure/tracks/track_processor.h"
#include "undo/undo_stack.h"
#include "utils/app_settings.h"
#include "utils/composite_object_registry.h"
#include "utils/io_utils.h"
#include "utils/logger.h"
#include "utils/qfuture_outcome.h"
#include "utils/utf8_string.h"
#include "utils/version.h"

#include <QFuture>
#include <QFutureWatcher>

#include "operations/builtin_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_registry.h"

namespace zrythm::bootstrap
{

class Session::Impl
{
public:
  Impl (
    Session                                       &session,
    utils::AppSettings                            &app_settings,
    utils::IObjectRegistry                        &app_registry,
    std::unique_ptr<structure::project::Project> &&project,
    HostHooks                                      hooks)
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
            [this] (auto action, bool recalculate_graph) {
              project_->engine ()->with_paused_processing (
                std::move (action), recalculate_graph);
            },
            &session)),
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
              .quit_request = std::move (hooks.quit_request) })),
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

    auto recalc_graph = [this] {
      project_->engine ()->graph_dispatcher ().recalc_graph (false);
    };
    QObject::connect (
      ui_state_.get (),
      &structure::project::ProjectUiState::audioInputSelectionChanged,
      ui_state_.get (), recalc_graph);
    QObject::connect (
      ui_state_.get (),
      &structure::project::ProjectUiState::midiInputDeviceChanged,
      ui_state_.get (), recalc_graph);
    QObject::connect (
      project_->port_connections_manager_.get (),
      &structure::project::PortConnectionsManager::connectionsChanged,
      project_->port_connections_manager_.get (), recalc_graph);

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

    const auto       state_id_at_save_start = undo_stack_->stateId ();
    QFuture<QString> future;
    try
      {
        future = controllers::ProjectSaver::save (
          *project_, *ui_state_, *undo_stack_, utils::get_app_version (),
          project_directory_, false);
      }
    catch (const std::exception &e)
      {
        z_warning ("Save failed to start: {}", e.what ());
        return QtFuture::makeExceptionalFuture<QString> (
          std::current_exception ());
      }
    track_save (
      future,
      [this, state_id_at_save_start] (
        const utils::FutureOutcome &outcome, const QString &saved_path) {
        if (outcome.end == utils::FutureEnd::Succeeded)
          {
            set_saved_state (state_id_at_save_start);
          }
      });

    return future;
  }

  QFuture<QString> start_save_as (
    const std::filesystem::path &parent_directory,
    const utils::Utf8String     &name,
    bool                         overwrite_existing_project)
  {
    // A refused call resolves to an empty path at once
    const auto refuse = [] {
      return QtFuture::makeReadyValueFuture (QString ());
    };

    if (save_as_in_flight_)
      {
        z_warning ("A Save As is already in progress; refusing this one");
        return refuse ();
      }

    if (!utils::io::is_valid_file_name (name.view ()))
      {
        z_warning (
          "Save As refused: '{}' cannot be used as a project name", name);
        return refuse ();
      }

    const auto parent_path =
      utils::io::path_strip_trailing_separators (parent_directory);
    if (parent_path.empty () || parent_path.is_relative ())
      {
        z_warning (
          "Save As refused: {} is not an absolute directory path", parent_path);
        return refuse ();
      }

    const auto new_path = parent_path / name.to_path ();

    using structure::project::DirectoryContent;
    switch (structure::project::classify_save_target (parent_path, name))
      {
      case DirectoryContent::OtherContent:
        z_warning ("Save As refused: {} holds unrelated files", new_path);
        return refuse ();
      case DirectoryContent::Unknown:
        z_warning ("Save As refused: {} cannot be inspected", new_path);
        return refuse ();
      case DirectoryContent::ContainsProjectFile:
        if (!overwrite_existing_project)
          {
            z_warning (
              "Save As refused: a project already exists at {}", new_path);
            return refuse ();
          }
        break;
      case DirectoryContent::NonExistent:
      case DirectoryContent::Empty:
        break;
      }

    save_as_in_flight_ = true;

    // The saved copy is a new project: it gets a fresh identity before
    // the new file is written. A save that does not succeed restores
    // the original identity, unless another change replaced the
    // installed one.
    const auto previous_id = project_->project_id ();
    project_->regenerate_project_id ();
    const auto installed_id = project_->project_id ();

    const auto restore_identity = [this, previous_id, installed_id] () {
      save_as_in_flight_ = false;
      if (project_->project_id () == installed_id)
        {
          project_->set_project_id (previous_id);
        }
    };

    const auto       state_id_at_save_start = undo_stack_->stateId ();
    QFuture<QString> future;
    try
      {
        future = controllers::ProjectSaver::save (
          *project_, *ui_state_, *undo_stack_, utils::get_app_version (),
          new_path, false);
      }
    catch (const std::exception &e)
      {
        z_warning ("Save As failed to start: {}", e.what ());
        restore_identity ();
        return QtFuture::makeExceptionalFuture<QString> (
          std::current_exception ());
      }
    track_save (
      future,
      [this, new_path, state_id_at_save_start, restore_identity] (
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
            save_as_in_flight_ = false;
            if (!saved_path.isEmpty ())
              {
                set_saved_state (state_id_at_save_start);
                set_project_directory (saved_path);
                // The saved copy's pool holds the blocks from now on.
                project_->set_project_directory (
                  utils::Utf8String::from_qstring (saved_path).to_path ());
                set_title (
                  utils::Utf8String::from_path (
                    utils::io::path_get_basename (new_path))
                    .to_qstring ());
              }
            break;
          }
      });

    return future;
  }

  Session            &session_;
  utils::AppSettings &app_settings_;

  utils::Utf8String     title_;
  std::filesystem::path project_directory_;

  // UndoStack::stateId() at the last successful save; 0 matches a history
  // with no applied entry
  std::uint64_t saved_state_id_{};
  bool          has_unsaved_changes_{ false };

  // True while a Save As runs: a second call is refused, so each save
  // restores only its own project identity. Read and written on the
  // thread of the session only
  bool save_as_in_flight_{};

  /** The number of saves that have not ended yet. */
  int saves_in_flight_{};

  utils::QObjectUniquePtr<structure::project::Project> project_;

  // Resolves the project registry and the application registry; the
  // operations of the session dispatch against this composite
  std::unique_ptr<utils::CompositeObjectRegistry> composite_registry_;

  // Serializable UI state (tool, clipEditor, timeline, snapGrids)
  utils::QObjectUniquePtr<structure::project::ProjectUiState> ui_state_;

  utils::QObjectUniquePtr<undo::UndoStack> undo_stack_;

  std::unique_ptr<operations::OperationEnvironment> operation_environment_;
  std::unique_ptr<operations::OperationRegistry>    operation_registry_;
  utils::QObjectUniquePtr<operations::OperationDispatcher> operation_dispatcher_;

  /** The MCP frontend exposing the operations over the operations API. */
  utils::QObjectUniquePtr<frontends::mcp::McpService> mcp_service_;

private:
  /**
   * Counts @p future as a running save until it ends, then calls
   * @p ended with how it ended and with the saved path of a save that
   * succeeded.
   */
  void track_save (
    QFuture<QString> future,
    std::function<
      void (const utils::FutureOutcome &outcome, const QString &saved_path)> ended)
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
        if (saves_in_flight_ == 0)
          {
            Q_EMIT session_.savingChanged ();
          }
        const auto outcome = utils::future_outcome (future);
        on_ended (
          outcome,
          outcome.end == utils::FutureEnd::Succeeded
            ? future.result ()
            : QString ());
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

  /** Wires the chord track's MIDI expansion to the chord pad bank. */
  void wire_chord_track_to_pad_bank ()
  {
    auto * chord_track =
      project_->tracklist ()->singletonTracks ()->chordTrack ();
    if (chord_track == nullptr)
      return;

    auto * pad_bank = ui_state_->chordPadBank ();
    chord_track->set_note_pitch_to_pitches_func (
      [pad_bank] (midi_byte_t note_pitch) {
        return pad_bank->get_pitches_for_note (note_pitch);
      });
  }
};

Session::Session (
  utils::AppSettings                            &app_settings,
  utils::IObjectRegistry                        &app_registry,
  std::unique_ptr<structure::project::Project> &&project,
  HostHooks                                      hooks,
  QObject *                                      parent)
    : QObject (parent),
      impl_ (
        std::make_unique<Impl> (
          *this,
          app_settings,
          app_registry,
          std::move (project),
          std::move (hooks)))
{
}

Session::~Session ()
{
  // A save task reads the project until its future ends, so the host
  // keeps the session alive while is_saving() is true
  assert (!is_saving ());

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
