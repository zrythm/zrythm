// SPDX-FileCopyrightText: © 2018-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "dsp/audio_input_selection.h"
#include "dsp/audio_pool.h"
#include "dsp/engine.h"
#include "dsp/hardware_audio_interface.h"
#include "dsp/metronome.h"
#include "dsp/midi_input_selection.h"
#include "dsp/port_observation_manager.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/transport.h"
#include "plugins/plugin_factory.h"
#include "plugins/plugin_group.h"
#include "structure/arrangement/arranger_object_factory.h"
#include "structure/arrangement/tempo_object_manager.h"
#include "structure/project/port_connections_manager.h"
#include "structure/project/project_registry.h"
#include "structure/scenes/clip_launcher.h"
#include "structure/scenes/clip_playback_service.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/tracklist.h"
#include "utils/main_thread_dispatcher.h"
#include "utils/object_registry.h"

#include <QTimer>
namespace zrythm::dsp
{
class Fader;
}

namespace zrythm::plugins
{
class Lv2World;
}

namespace zrythm::plugins::discovery
{
class PluginCatalog;
}

namespace zrythm::utils
{
class AppSettings;
}

namespace zrythm::structure::arrangement
{
class AudioRenderWorker;
}

namespace zrythm::structure::project
{

#define PORT_CONNECTIONS_MGR (PROJECT->port_connections_manager_.get ())
#define AUDIO_POOL (PROJECT->audio_pool_.get ())
#define TRANSPORT (PROJECT->transport_)

#define TRACKLIST (PROJECT->tracklist_)
#define P_CHORD_TRACK (TRACKLIST->singletonTracks ()->chordTrack ())
#define P_MARKER_TRACK (TRACKLIST->singletonTracks ()->markerTrack ())
#define P_MASTER_TRACK (TRACKLIST->singletonTracks ()->masterTrack ())
#define MONITOR_FADER (PROJECT->controlRoom ()->monitor_fader_)
#define ROUTER (&PROJECT->engine ()->graph_dispatcher ())
#define AUDIO_ENGINE (PROJECT->engine ())

/**
 * @brief Core functionality of a Zrythm project.
 */
class Project final : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  Q_PROPERTY (
    zrythm::structure::tracks::Tracklist * tracklist READ tracklist CONSTANT
      FINAL)
  Q_PROPERTY (
    zrythm::plugins::PluginGroup * modulators READ modulators CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::structure::scenes::ClipLauncher * clipLauncher READ clipLauncher
      CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::structure::scenes::ClipPlaybackService * clipPlaybackService READ
      clipPlaybackService CONSTANT FINAL)
  Q_PROPERTY (zrythm::dsp::AudioEngine * engine READ engine CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::dsp::Transport * transport READ getTransport CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::dsp::TempoMapWrapper * tempoMap READ getTempoMap CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::dsp::PortObservationManager * portObservationManager READ
      portObservationManager CONSTANT FINAL)
  Q_PROPERTY (
    zrythm::structure::arrangement::TempoObjectManager * tempoObjectManager READ
      tempoObjectManager CONSTANT FINAL)
  QML_UNCREATABLE ("")

public:
  using TrackUuid = structure::tracks::TrackUuid;
  using PluginPtrVariant = plugins::PluginPtrVariant;
  using ProjectDirectoryPathProvider = std::function<std::filesystem::path ()>;

  /**
   * @brief Callback to look up audio input selection for a track.
   *
   * Set by ProjectSession after construction. Returns nullptr if no selection
   * exists for the given track UUID.
   */
  using AudioInputSelectionProvider = std::function<dsp::AudioInputSelection *(
    const structure::tracks::Track::Uuid &)>;

  using MidiInputSelectionProvider = std::function<dsp::MidiInputSelection *(
    const structure::tracks::Track::Uuid &)>;

public:
  Project (
    utils::AppSettings           &app_settings,
    ProjectDirectoryPathProvider  project_directory_path_provider,
    dsp::IHardwareAudioInterface &hw_interface,
    dsp::IHardwareMidiInterface  &midi_interface,
    std::shared_ptr<juce::AudioPluginFormatManager> plugin_format_manager,
    plugins::PluginHostWindowFactory                plugin_host_window_provider,
    dsp::Metronome                                 &metronome,
    dsp::Fader                                     &monitor_fader,
    plugins::discovery::PluginCatalog              &plugin_catalog,
    std::shared_ptr<plugins::Lv2World>              lv2_world = nullptr,
    QObject *                                       parent = nullptr);
  ~Project () override;
  Q_DISABLE_COPY_MOVE (Project)

  // =========================================================
  // QML interface
  // =========================================================

  structure::tracks::Tracklist *               tracklist () const;
  plugins::PluginGroup *                       modulators () const;
  structure::scenes::ClipLauncher *            clipLauncher () const;
  structure::scenes::ClipPlaybackService *     clipPlaybackService () const;
  dsp::Transport *                             getTransport () const;
  dsp::AudioEngine *                           engine () const;
  dsp::TempoMapWrapper *                       getTempoMap () const;
  structure::arrangement::TempoObjectManager * tempoObjectManager () const;

  // =========================================================
  // TODO: Remove these accessors - QML should access via ControlRoom instead

  dsp::Fader     &monitor_fader () const;
  dsp::Metronome &metronome () const;

  // TODO: delete this getter, no one else should use factory directly
  auto * arrangerObjectFactory () const
  {
    return arranger_object_factory_.get ();
  }

  dsp::PortObservationManager * portObservationManager () const;

  friend void init_from (
    Project               &obj,
    const Project         &other,
    utils::ObjectCloneType clone_type);

  /**
   * @brief Adds the default undeletable tracks to the project.
   *
   * To be called when creating new projects.
   */
  void add_default_tracks ();

  structure::tracks::FinalTrackDependencies get_final_track_dependencies ();

  utils::IObjectRegistry       &get_registry () { return project_registry_; }
  const utils::IObjectRegistry &get_registry () const
  {
    return project_registry_;
  }

  ProjectRegistry       &projectRegistry () { return project_registry_; }
  const ProjectRegistry &projectRegistry () const { return project_registry_; }

  /** The factory that instantiates the plugins of the project. */
  plugins::PluginFactory &pluginFactory () const { return *plugin_factory_; }

  const auto &tempo_map () const { return tempo_map_; }

  /**
   * @brief Returns the persistent identity of this project instance.
   *
   * Persisted in the project file so reopening keeps it; a payload copied
   * from a project records its identity as provenance (see
   * ClipboardPayload::source_project_id()).
   */
  const QUuid &project_id () const { return project_id_; }

  /**
   * @brief Assigns a fresh project identity.
   *
   * The project keeps the identity of its current lineage; payloads
   * copied under a previous identity carry that identity as their
   * provenance.
   */
  void regenerate_project_id () { project_id_ = QUuid::createUuid (); }

  /**
   * @brief Sets the project identity to a previous value.
   *
   * The identity stays tied to the lineage of the file the project is
   * bound to; see regenerate_project_id().
   */
  void set_project_id (const QUuid &id) { project_id_ = id; }

  /**
   * @brief Moves the project to another directory.
   *
   * The pool's block store is rebuilt at the new directory's pool and
   * every source is rewired to it. Pending data is flushed and blocks
   * already written to the old pool are copied into the new one.
   */
  void set_project_directory (const std::filesystem::path &dir);

  void set_audio_input_selection_provider (AudioInputSelectionProvider provider)
  {
    audio_input_selection_provider_ = std::move (provider);
  }

  const auto &audio_input_selection_provider () const
  {
    return audio_input_selection_provider_;
  }

  void set_midi_input_selection_provider (MidiInputSelectionProvider provider)
  {
    midi_input_selection_provider_ = std::move (provider);
  }

  const auto &midi_input_selection_provider () const
  {
    return midi_input_selection_provider_;
  }

  /**
   * @brief Installs the recording callback used by all tracks.
   *
   * Must be called exactly once by ProjectSession after construction,
   * before any tracks are created.
   */
  void install_recording_callback (
    structure::tracks::TrackRecordingCallback callback);

  /**
   * @brief Removes connections referencing nonexistent ports from
   * @ref port_connections_manager_, with a warning for each one removed.
   *
   * Main thread only.
   */
  void drop_port_connections_with_missing_ports () [[clang::blocking]];

  /**
   * @brief Re-applies to every parameter modulation input port the setup
   * that the project does not persist.
   *
   * A deserialized parameter refers to the port restored from the project
   * registry, which has the default attachment rule and none of the
   * parameter's signal connections.
   *
   * Main thread only.
   */
  void restore_modulation_input_port_setups () [[clang::blocking]];

private:
  static constexpr auto kTempoMapKey = "tempoMap"sv;
  static constexpr auto kRegistryKey = "registry"sv;
  static constexpr auto kProjectIdKey = "projectId"sv;
  static constexpr auto kTransportKey = "transport"sv;
  static constexpr auto kTracklistKey = "tracklist"sv;
  static constexpr auto kModulatorsKey = "modulators"sv;
  static constexpr auto kClipLinkGroupManagerKey = "clipLinkGroupManager"sv;
  static constexpr auto kPortConnectionsManagerKey = "portConnectionsManager"sv;
  static constexpr auto kTempoObjectManagerKey = "tempoObjectManager"sv;
  static constexpr auto kClipLauncherKey = "clipLauncher"sv;
  friend void           to_json (nlohmann::json &j, const Project &project);
  friend void           from_json (const nlohmann::json &j, Project &project);

private:
  utils::AppSettings                           &app_settings_;
  dsp::TempoMap                                 tempo_map_;
  utils::QObjectUniquePtr<dsp::TempoMapWrapper> tempo_map_wrapper_;

  plugins::PluginHostWindowFactory plugin_host_window_provider_;

  /**
   * @brief The registry that owns the processing objects of the project
   * that are not project content: the track processors, the channel and
   * plugin-group faders, and the port observers.
   *
   * No project data refers to its objects by UUID; their ports and
   * parameters are in @ref project_registry_. It is declared before @ref
   * project_registry_ so that it is destroyed after it: the tracks of the
   * project registry hold references on the processors and release them
   * while this registry still exists.
   */
  utils::ObjectRegistry processing_registry_;

  ProjectRegistry project_registry_;

  QUuid project_id_{ QUuid::createUuid () };

  ProjectDirectoryPathProvider project_directory_path_provider_;

  /* !!! IMPORTANT: order matters (for destruction) !!! */

  dsp::IHardwareAudioInterface                   &hw_interface_;
  std::shared_ptr<juce::AudioPluginFormatManager> plugin_format_manager_;

public:
  /**
   * @brief
   *
   * Must be free'd after engine.
   */
  utils::QObjectUniquePtr<PortConnectionsManager> port_connections_manager_;

public:
  /**
   * Timeline metadata like BPM, time signature, etc.
   */
  utils::QObjectUniquePtr<dsp::Transport> transport_;

  /**
   * The audio backend.
   */
  utils::QObjectUniquePtr<dsp::AudioEngine> audio_engine_;

  /** Audio file pool. */
  std::unique_ptr<dsp::AudioPool> pool_;

  /**
   * @brief Shared dispatcher for closures plugins need to run on the main
   * thread (e.g. latency change notifications).
   *
   * @note Must be freed after the tracklist (which owns the plugins), so
   * placed before it: plugins must never post to an already-destroyed
   * dispatcher.
   */
  utils::MainThreadClosureDispatcher main_thread_dispatcher_;

  /**
   * @brief Handlers for plugin requests towards the host on the main
   * thread, shared with all plugins.
   */
  plugins::PluginHostMainThreadCallbacks main_thread_callbacks_;

  /**
   * @brief Timer that flushes plugin-reported parameter values to Zrythm
   * params for all plugins (~20ms).
   */
  utils::QObjectUniquePtr<QTimer> plugin_param_flush_timer_;

  /**
   * @brief Finishes the renders of the timeline audio clips that stretch
   * audio, for every track.
   *
   * The audio providers of the tracks share ownership of the worker.
   */
  std::shared_ptr<structure::arrangement::AudioRenderWorker> audio_render_worker_;

  /** Manager for clip link groups. */
  // structure::arrangement::ClipLinkGroupManager clip_link_group_manager_;

  /**
   * @brief Tracklist.
   *
   * Must be free'd before engine and port connection manager.
   */
  utils::QObjectUniquePtr<structure::tracks::Tracklist> tracklist_;

private:
  /**
   * @brief Pushes the solo state into every channel fader.
   *
   * While any fader is soloed, every other fader is muted, except the fader
   * of the master track.
   */
  void update_fader_solo_state ();

  /**
   * @brief Global modulator rack: project-owned modulator plugins whose CV
   * outputs can modulate any target in the graph.
   */
  utils::QObjectUniquePtr<plugins::PluginGroup> modulators_;

  utils::QObjectUniquePtr<structure::scenes::ClipLauncher> clip_launcher_;
  utils::QObjectUniquePtr<structure::scenes::ClipPlaybackService>
    clip_playback_service_;

  std::unique_ptr<structure::arrangement::ArrangerObjectFactory>
    arranger_object_factory_;

public:
  utils::QObjectUniquePtr<plugins::PluginFactory>  plugin_factory_;
  std::unique_ptr<structure::tracks::TrackFactory> track_factory_;

private:
  /**
   * @brief Keep-alive reference to the project's tempo object manager.
   *
   * The manager is registered in the project registry (which owns it)
   * under an identity-only category; undo commands reference it through
   * the registry. Declared after project_registry_ so the reference is
   * released before the registry is destroyed.
   */
  structure::arrangement::TempoObjectManagerUuidReference
    tempo_object_manager_ref_;

  dsp::Fader     &monitor_fader_;
  dsp::Metronome &metronome_;

  AudioInputSelectionProvider audio_input_selection_provider_;
  MidiInputSelectionProvider  midi_input_selection_provider_;

  structure::tracks::TrackRecordingCallback track_recording_callback_;

  /**
   * @brief Port observation manager.
   *
   * Manages PortObserver lifecycle and drain timer for UI-side
   * metering/analysis.
   */
  utils::QObjectUniquePtr<dsp::PortObservationManager> port_observation_manager_;

  /**
   * @brief Fixed graph endpoints that never change (e.g., monitor output port).
   */
  std::vector<dsp::graph::IProcessable *> fixed_graph_endpoints_;

  /**
   * @brief Processables that the graph must be pruned to during playback.
   *
   * Contains fixed endpoints and dynamic observer endpoints (PortObserver
   * instances). Rebuilt from @p fixed_graph_endpoints_ when observers change.
   */
  std::vector<dsp::graph::IProcessable *> playback_graph_endpoints_;

  /**
   * @brief Graph dispatcher.
   *
   * @note Needs to be deleted after the audio engine so placed here torwards
   * the end.
   */
  dsp::DspGraphDispatcher graph_dispatcher_;
};

}
