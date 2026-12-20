// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cassert>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "utils/composite_object_registry.h"
#include "utils/qt.h"
#include "utils/refusal.h"
#include "utils/utf8_string.h"

#include <QFuture>
#include <QObject>
#include <QString>
#include <QUuid>
#include <QtQmlIntegration/qqmlintegration.h>

#include "operations/job.h"
#include "operations/operation.h"
#include "operations/transaction_tracker.h"

namespace zrythm::dsp
{
class Port;
class TempoMapWrapper;
class Transport;
}

namespace zrythm::structure::project
{
class ChordPadBank;
class PortConnectionsManager;
class ProjectRegistry;
}

namespace zrythm::services
{
class Clipboard;
}

namespace zrythm::structure::tracks
{
class ChannelSend;
class ChannelSendRouting;
class Track;
class TrackCollection;
class TrackFactory;
class TrackRouting;
class SingletonTracks;
} // namespace zrythm::structure::tracks

namespace zrythm::structure::arrangement
{
class ArrangerObjectFactory;
class TempoObjectManager;
} // namespace zrythm::structure::arrangement

namespace zrythm::plugins
{
class PluginFactory;
class PluginGroup;
}

namespace zrythm::plugins::discovery
{
class PluginCatalog;
}

namespace zrythm::structure::scenes
{
class SceneList;
} // namespace zrythm::structure::scenes

namespace zrythm::undo
{
class UndoStack;
}

namespace zrythm::utils
{
class IObjectRegistry;
} // namespace zrythm::utils

namespace zrythm::operations
{

// Exposes the enumerations of this namespace to QML as the type
// "Operations"
Q_NAMESPACE
QML_NAMED_ELEMENT (Operations)

/**
 * Answers why a channel send's output may not be wired to a
 * destination port in the processing graph.
 *
 * Returns no value when the wiring is allowed.
 */
using SendConnectivityQuery = std::function<std::optional<utils::RefusalReason> (
  const structure::tracks::ChannelSend &,
  const dsp::Port &)>;

/**
 * Answers why two ports may not be wired together in the processing
 * graph.
 *
 * Returns no value when the wiring is allowed.
 */
using PortConnectivityQuery = std::function<
  std::optional<utils::RefusalReason> (const dsp::Port &, const dsp::Port &)>;

/**
 * A view that has a selection.
 */
enum class SelectionScope
{
  /** The clips, markers and tempo events of the timeline. */
  Timeline,
  /** The notes of the open MIDI clip. */
  MidiEditor,
  /** The automation points of the open automation clip. */
  AutomationEditor,
  /** The chord objects of the open chord clip. */
  ChordEditor,
  /** The content of the open audio clip. */
  AudioEditor,
  /** The tracks of the track list. */
  Track,
  /** The plugins of the plugin slot lists. */
  Plugin,
};
Q_ENUM_NS (SelectionScope)

/** Every selection scope, in declaration order. */
inline constexpr auto kSelectionScopes = std::array{
  SelectionScope::Timeline,         SelectionScope::MidiEditor,
  SelectionScope::AutomationEditor, SelectionScope::ChordEditor,
  SelectionScope::AudioEditor,      SelectionScope::Track,
  SelectionScope::Plugin,
};

/** The wire name of @p scope, for example "midi_editor". */
[[nodiscard]] std::string_view
to_string (SelectionScope scope);

/**
 * The scope with the wire name @p name, or no value when no scope has
 * that name.
 */
[[nodiscard]] std::optional<SelectionScope>
selection_scope_from_string (std::string_view name);

class OperationEnvironment;
class OperationDispatcher;

/**
 * Returns the objects the user selected in a scope, in view order.
 */
using SelectionProvider = std::function<std::vector<ObjectRef> (SelectionScope)>;

/** Shows a status message to the user. */
using StatusMessageSink = std::function<void (const utils::Utf8String &message)>;

/**
 * Asks the host to end the application.
 *
 * The hook returns before the application ends.
 */
using QuitRequest = std::function<void ()>;

/**
 * A save of the project that started.
 */
struct SaveStart
{
  /** The directory the save writes to. */
  std::filesystem::path directory;
  /** The future of the save; it ends when the save ended. */
  QFuture<QString> end;
};

/**
 * Starts a save of the session's project to its directory.
 *
 * Returns the save that started, or the reason when the save could
 * not start. The save is asynchronous work: it ends after the hook
 * returned.
 */
using SaveRequest =
  std::function<std::expected<SaveStart, utils::RefusalReason> ()>;

/**
 * Starts a save of the session's project to the given directory,
 * which then is the directory of the project.
 *
 * The second argument states whether a project in the directory may
 * be replaced. The hook returns the save that started, or the reason
 * it could not start. The save is asynchronous work: it ends after
 * the hook returned.
 */
using SaveAsRequest =
  std::function<std::expected<SaveStart, utils::RefusalReason> (
    const std::filesystem::path &directory,
    bool                         overwrite_existing_project)>;

/**
 * Asks the host to open the project in the given directory in place
 * of the open one.
 *
 * The second argument states whether the open project may end with
 * unsaved changes. The hook returns before the open session ends.
 */
using LoadRequest = std::function<std::expected<void, utils::RefusalReason> (
  const std::filesystem::path &project_dir,
  bool                         discard_unsaved_changes)>;

/**
 * Returns the persistent identity of the open project (Project::project_id(),
 * which survives reloads and is regenerated on Save As).
 */
using ProjectIdProvider = std::function<QString ()>;

/** A syntax error of a script. */
struct ScriptSyntaxError
{
  /** The message of the error. */
  std::string message;
  /** The line of the error in the script, or 0 when the engine named
   * no line. */
  int line{};
};

/**
 * Checks the syntax of the script @p source without running it.
 * Returns no value when the script parses, and its first syntax error
 * otherwise.
 */
using ScriptCheckRequest =
  std::function<std::optional<ScriptSyntaxError> (std::string_view source)>;

/** A run of a script that started. */
struct ScriptRunStart
{
  /**
   * The future of the run. It ends when the run ended. Its result is
   * the JSON text of the value the script returned, or empty when the
   * script returned nothing. It fails with the message of a script
   * that failed or was stopped.
   */
  QFuture<QString> end;
};

/**
 * Starts a run of the script @p source against the operations of the
 * session, under the name @p name. Returns the run that started, or
 * the reason when no run started, for example while another run is in
 * progress. The run is asynchronous work: it ends after the hook
 * returned.
 */
using ScriptRunRequest = std::function<std::expected<
  ScriptRunStart,
  utils::RefusalReason> (std::string_view source, std::string_view name)>;

/**
 * A ScriptRunRequest that also takes the dispatcher of the session it
 * runs against, so that one starter serves every session of a host.
 */
using ScriptRunStarter =
  std::function<std::expected<ScriptRunStart, utils::RefusalReason> (
    const OperationDispatcher &dispatcher,
    std::string_view           source,
    std::string_view           name)>;

/**
 * The clipboard services a session gives its operations.
 *
 * Default-construct in hosts or tests without a clipboard; clipboard
 * operations then refuse with Unavailable. When wired, all three
 * dependencies are provided together.
 */
class ClipboardSupport
{
public:
  ClipboardSupport () = default;

  ClipboardSupport (
    services::Clipboard                 &clipboard,
    structure::project::ProjectRegistry &project_registry,
    ProjectIdProvider                    project_id_provider)
      : clipboard_ (&clipboard), project_registry_ (&project_registry),
        project_id_provider_ (std::move (project_id_provider))
  {
    assert (
      static_cast<bool> (project_id_provider_)
      && "ClipboardSupport requires a project ID provider");
  }

  [[nodiscard]] services::Clipboard * clipboard () const { return clipboard_; }
  [[nodiscard]] structure::project::ProjectRegistry * project_registry () const
  {
    return project_registry_;
  }
  [[nodiscard]] const ProjectIdProvider &project_id_provider () const
  {
    return project_id_provider_;
  }

private:
  services::Clipboard *                 clipboard_{};
  structure::project::ProjectRegistry * project_registry_{};
  ProjectIdProvider                     project_id_provider_;
};

/**
 * The plugin services of a session: the catalog its plugin operations
 * read, the factory they instantiate through, and the rack that holds
 * the modulators which belong to no track.
 *
 * A default-constructed PluginSupport has none of them, and the plugin
 * operations then refuse with Unavailable. Support with a catalog and
 * nothing else lists the installed plugins and instantiates nothing.
 */
class PluginSupport
{
public:
  PluginSupport () = default;

  /**
   * The support of a session that lists the plugins of @p catalog and
   * instantiates them through @p plugin_factory. A modulator that
   * belongs to no track is added to @p global_modulators.
   */
  PluginSupport (
    plugins::discovery::PluginCatalog &catalog,
    plugins::PluginFactory            &plugin_factory,
    plugins::PluginGroup              &global_modulators)
      : catalog_ (&catalog), plugin_factory_ (&plugin_factory),
        global_modulators_ (&global_modulators)
  {
  }

  /**
   * The support of a session that lists the plugins of @p catalog. A
   * session with this support has no factory, so it instantiates
   * nothing.
   */
  explicit PluginSupport (plugins::discovery::PluginCatalog &catalog)
      : catalog_ (&catalog)
  {
  }

  /** The catalog of the descriptors of every installed plugin, or
   * null when unwired. */
  [[nodiscard]] plugins::discovery::PluginCatalog * catalog () const
  {
    return catalog_;
  }

  /** The factory that instantiates the plugins of the project, or null
   * when unwired. */
  [[nodiscard]] plugins::PluginFactory * plugin_factory () const
  {
    return plugin_factory_;
  }

  /** The rack of the modulators that belong to no track, or null when
   * unwired. */
  [[nodiscard]] plugins::PluginGroup * global_modulators () const
  {
    return global_modulators_;
  }

private:
  plugins::discovery::PluginCatalog * catalog_{};
  plugins::PluginFactory *            plugin_factory_{};
  plugins::PluginGroup *              global_modulators_{};
};

/**
 * The callouts a session gives its operations.
 *
 * A session fills in the ones it has; each use states what an empty
 * function means.
 */
struct SessionHooks
{
  // the default initializers let a session name some hooks and leave the
  // others out of its initializer
  SendConnectivityQuery send_connectivity_query{};
  PortConnectivityQuery port_connectivity_query{};
  SelectionProvider     selection_provider{};
  StatusMessageSink     status_message_sink{};
  QuitRequest           quit_request{};
  SaveRequest           save_request{};
  SaveAsRequest         save_as_request{};
  LoadRequest           load_request{};
  ScriptRunRequest      script_run_request{};
  ScriptCheckRequest    script_check_request{};
};

/**
 * The session-scoped services operations act on.
 *
 * One environment exists per open project. It is the only way operations
 * reach project state: models, the undo stack, factories and services hang
 * off it, and every mutation still goes through the undo stack. It performs
 * no locking: operations are dispatched on one thread.
 */
class OperationEnvironment
{
public:
  OperationEnvironment (
    utils::CompositeObjectRegistry                &object_registry,
    utils::IObjectRegistry                        &project_object_registry,
    undo::UndoStack                               &undo_stack,
    structure::tracks::TrackCollection            &track_collection,
    structure::tracks::TrackFactory               &track_factory,
    structure::tracks::TrackRouting               &track_routing,
    structure::tracks::ChannelSendRouting         &channel_send_routing,
    structure::tracks::SingletonTracks            &singleton_tracks,
    structure::project::PortConnectionsManager    &port_connections_manager,
    structure::arrangement::ArrangerObjectFactory &arranger_object_factory,
    structure::arrangement::TempoObjectManager    &tempo_object_manager,
    dsp::TempoMapWrapper                          &tempo_map,
    structure::scenes::SceneList                  &scenes,
    dsp::Transport *                               transport = nullptr,
    SessionHooks                                   hooks = {},
    ClipboardSupport                               clipboard = {},
    PluginSupport                                  plugins = {},
    structure::project::ChordPadBank *             chord_pad_bank = nullptr);

  utils::CompositeObjectRegistry &object_registry () const;

  /**
   * The registry Edit targets must resolve in.
   *
   * The undo history is project-scoped, so Edit operations refuse
   * objects registered elsewhere (application scope). Control
   * operations resolve through object_registry (), which spans every
   * scope the session can reach.
   */
  utils::IObjectRegistry                     &project_object_registry () const;
  undo::UndoStack                            &undo_stack () const;
  structure::tracks::TrackCollection         &track_collection () const;
  structure::tracks::TrackFactory            &track_factory () const;
  structure::tracks::TrackRouting            &track_routing () const;
  structure::tracks::ChannelSendRouting      &channel_send_routing () const;
  structure::tracks::SingletonTracks         &singleton_tracks () const;
  structure::project::PortConnectionsManager &port_connections_manager () const;

  /** The factory that builds the arranger objects of the project. */
  structure::arrangement::ArrangerObjectFactory &
  arranger_object_factory () const;

  /** The owner of the project's tempo and time signature events. */
  structure::arrangement::TempoObjectManager &tempo_object_manager () const;

  /**
   * The tempo map of the project. It holds the base tempo and the
   * base time signature, which hold from tick 0 up to the first tempo
   * event and the first time signature event.
   */
  dsp::TempoMapWrapper &tempo_map () const;

  /** The scenes of the project; each holds one clip slot per track. */
  structure::scenes::SceneList &scenes () const;

  /** The jobs of the session: the asynchronous work its operations
   * started. */
  JobTracker &jobs () const;

  /**
   * The open group of the undo history: the transaction a caller
   * began, or the undo step of the script run in progress. The
   * tracker also tells which caller may edit while a group is open.
   */
  TransactionTracker &transactions () const;

  /**
   * Returns the objects the user selected in @p scope, in view order.
   *
   * Returns no value with the reason when this session has no selection
   * source.
   */
  [[nodiscard]] std::expected<std::vector<ObjectRef>, utils::RefusalReason>
  selected_items (SelectionScope scope) const;

  /** The session's channel to the user for status messages, or an empty
   * function. */
  const StatusMessageSink &status_message_sink () const;

  /** The session's way to end the application, or an empty function. */
  const QuitRequest &quit_request () const;

  /** The session's way to start a save of its project, or an empty
   * function. */
  const SaveRequest &save_request () const;

  /** The session's way to start a save of its project to another
   * directory, or an empty function. */
  const SaveAsRequest &save_as_request () const;

  /** The session's way to open another project in place of its own,
   * or an empty function. */
  const LoadRequest &load_request () const;

  /** The session's way to run a script, or an empty function. */
  const ScriptRunRequest &script_run_request () const;

  /** The session's way to check the syntax of a script, or an empty
   * function. */
  const ScriptCheckRequest &script_check_request () const;

  /**
   * The session transport, or null in hosts that run without one.
   */
  dsp::Transport * transport () const;

  /** The shared clipboard of the host, or null when unwired. */
  services::Clipboard * clipboard () const;

  /**
   * The plugin services of the session: the catalog of the installed
   * plugins, the factory that instantiates them, and the rack of the
   * modulators that belong to no track. catalog(), plugin_factory()
   * and global_modulators() are null when the session wired none.
   */
  [[nodiscard]] const PluginSupport &plugins () const;

  /** The chord pad bank of the project's UI state, or null when unwired. */
  [[nodiscard]] structure::project::ChordPadBank * chord_pad_bank () const;

  /**
   * The concrete project registry for clipboard serialization and import, or
   * null when unwired.
   */
  structure::project::ProjectRegistry * project_registry () const;

  /** The persistent identity of the open project, or empty when unwired. */
  [[nodiscard]] QString project_id () const;

  /**
   * Returns why @p send's output may not be wired to @p destination in
   * the processing graph, or no value when it may.
   *
   * Sessions without a connectivity query accept every wiring; the
   * static eligibility checks in ChannelSendRouting still apply.
   */
  std::optional<utils::RefusalReason> send_destination_refusal_reason (
    const structure::tracks::ChannelSend &send,
    const dsp::Port                      &destination) const;

  /**
   * Returns why @p src may not be wired to @p dest in the processing
   * graph, or no value when it may.
   *
   * Sessions without a connectivity query accept every wiring; the
   * static eligibility checks in PortConnectionsManager still apply.
   */
  std::optional<utils::RefusalReason>
  port_wiring_refusal_reason (const dsp::Port &src, const dsp::Port &dest) const;

  /**
   * Returns the track with the given UUID if it is part of the project's
   * track collection, or null.
   */
  structure::tracks::Track * find_track (const QUuid &uuid) const;

private:
  utils::CompositeObjectRegistry                &object_registry_;
  utils::IObjectRegistry                        &project_object_registry_;
  undo::UndoStack                               &undo_stack_;
  structure::tracks::TrackCollection            &track_collection_;
  structure::tracks::TrackFactory               &track_factory_;
  structure::tracks::TrackRouting               &track_routing_;
  structure::tracks::ChannelSendRouting         &channel_send_routing_;
  structure::tracks::SingletonTracks            &singleton_tracks_;
  structure::project::PortConnectionsManager    &port_connections_manager_;
  structure::arrangement::ArrangerObjectFactory &arranger_object_factory_;
  structure::arrangement::TempoObjectManager    &tempo_object_manager_;
  dsp::TempoMapWrapper                          &tempo_map_;
  structure::scenes::SceneList                  &scenes_;
  dsp::Transport *                               transport_;
  SessionHooks                                   hooks_;
  ClipboardSupport                               clipboard_;
  PluginSupport                                  plugins_;
  structure::project::ChordPadBank *             chord_pad_bank_{};
  /**
   * Declared before the job tracker, so that it is destroyed after it:
   * the end of the job tracker ends the script runs in progress, and
   * they end their undo group through the tracker.
   */
  utils::QObjectUniquePtr<TransactionTracker> transactions_;
  utils::QObjectUniquePtr<JobTracker>         jobs_;
};

} // namespace zrythm::operations
