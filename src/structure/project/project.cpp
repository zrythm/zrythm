// SPDX-FileCopyrightText: © 2018-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <utility>

#include "utils/format_qt.h"

#include "dsp/engine.h"
#include "dsp/hardware_midi_interface.h"
#include "dsp/juce_hardware_audio_interface.h"
#include "dsp/port_observer.h"
#include "dsp/processable_reference.h"
#include "dsp/transport.h"
#include "structure/project/port_connections_manager.h"
#include "structure/project/project.h"
#include "structure/project/project_graph_builder.h"
#include "structure/project/project_path_provider.h"
#include "structure/tracks/channel.h"
#include "structure/tracks/track.h"
#include "structure/tracks/tracklist.h"
#include "utils/app_settings.h"
#include "utils/logger.h"
#include "utils/registry_utils.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace zrythm::structure::project
{
namespace
{
/** The channel fader of the track when its output is audio, else nullptr. */
dsp::Fader *
audio_channel_fader (const structure::tracks::Track &track)
{
  const auto * channel = track.channel ();
  return channel != nullptr && channel->is_audio () ? channel->fader () : nullptr;
}
} // namespace

Project::Project (
  utils::AppSettings           &app_settings,
  ProjectDirectoryPathProvider  project_directory_path_provider,
  dsp::IHardwareAudioInterface &hw_interface,
  dsp::IHardwareMidiInterface  &midi_interface,
  std::shared_ptr<juce::AudioPluginFormatManager> plugin_format_manager,
  plugins::PluginHostWindowFactory                plugin_host_window_provider,
  dsp::Metronome                                 &metronome,
  dsp::Fader                                     &monitor_fader,
  plugins::discovery::PluginCatalog              &plugin_catalog,
  std::shared_ptr<plugins::Lv2World>              lv2_world,
  QObject *                                       parent)
    : QObject (parent), app_settings_ (app_settings),
      tempo_map_ (hw_interface.get_device_info ().sample_rate),
      tempo_map_wrapper_ (new dsp::TempoMapWrapper (tempo_map_, this)),
      plugin_host_window_provider_ (std::move (plugin_host_window_provider)),
      project_registry_ (this),
      project_directory_path_provider_ (
        std::move (project_directory_path_provider)),
      hw_interface_ (hw_interface),
      plugin_format_manager_ (plugin_format_manager),
      port_connections_manager_ (new PortConnectionsManager (this)),
      transport_ (
        utils::make_qobject_unique<dsp::Transport> (
          *tempo_map_wrapper_,
          dsp::Transport::ConfigProvider{
            .return_to_cue_on_pause_ =
              [this] () { return app_settings_.transportReturnToCue (); },
            .metronome_countin_bars_ =
              [this] () { return app_settings_.metronomeCountIn (); },
            .recording_preroll_bars_ =
              [this] () { return app_settings_.recordingPreroll (); },
          },
          this)),
      audio_engine_ (
        utils::make_qobject_unique<dsp::AudioEngine> (
          *transport_,
          hw_interface,
          midi_interface,
          graph_dispatcher_,
          tempo_map_,
          this)),
      pool_ (
        std::make_unique<dsp::AudioPool> (
          project_registry_,
          [this] () {
            return project_directory_path_provider_ ()
                   / structure::project::ProjectPathProvider::get_path (
                     zrythm::structure::project::ProjectPathProvider::
                       ProjectPath::AudioFilePoolDir);
          },
          [this] () { return audio_engine_->sample_rate (); })),
      main_thread_dispatcher_ (*this, std::chrono::milliseconds{ 20 }),
      main_thread_callbacks_ (
        plugins::PluginHostMainThreadCallbacks{
          .update_latencies_ = [this] { graph_dispatcher_.update_latencies (); },
          .rebuild_graph_ = [this] { graph_dispatcher_.rebuild_graph (); },
          .with_paused_processing_ =
            [this] (std::function<void ()> func) {
              audio_engine_->with_paused_processing (std::move (func), false);
            } }),
      tracklist_ (
        utils::make_qobject_unique<
          structure::tracks::Tracklist> (project_registry_, this)),
      modulators_ (
        utils::make_qobject_unique<plugins::PluginGroup> (
          project_registry_,
          processing_registry_,
          plugins::PluginGroup::DeviceGroupType::CV,
          plugins::PluginGroup::ProcessingTypeHint::Custom,
          this)),
      clip_launcher_ (
        utils::make_qobject_unique<structure::scenes::ClipLauncher> (
          project_registry_,
          *tracklist_->collection (),
          this)),
      clip_playback_service_ (
        utils::make_qobject_unique<structure::scenes::ClipPlaybackService> (
          project_registry_,
          *tracklist_->collection (),
          this)),
      arranger_object_factory_ (
        std::make_unique<structure::arrangement::ArrangerObjectFactory> (
          structure::arrangement::ArrangerObjectFactory::Dependencies{
            .tempo_map_ = *tempo_map_wrapper_,
            .registry_ = project_registry_,
            .last_timeline_obj_len_provider_ =
              [this] () {
                return app_settings_.timelineLastCreatedObjectLengthInTicks ();
              },
            .last_editor_obj_len_provider_ =
              [this] () {
                return app_settings_.editorLastCreatedObjectLengthInTicks ();
              },
            .automation_curve_algorithm_provider_ =
              [this] () {
                return ENUM_INT_TO_VALUE (
                  dsp::CurveOptions::Algorithm,
                  app_settings_.automationCurveAlgorithm ());
              } },
          [&] () { return audio_engine_->sample_rate (); },
          [&] () { return tempo_map ().tempo_at_tick (units::ticks (0)); },
          [this] () -> std::shared_ptr<dsp::AudioBlockStore> {
            return pool_->get_block_store ();
          })),
      plugin_factory_ (
        utils::make_qobject_unique<plugins::PluginFactory> (
          plugins::PluginFactory::CommonFactoryDependencies{
            .registry = project_registry_,
            .plugin_catalog = plugin_catalog,
            .create_plugin_instance_async_func_ =
              [plugin_format_manager] (
                const juce::PluginDescription &description,
                double                         initialSampleRate,
                int                            initialBufferSize,
                juce::AudioPluginFormat::PluginCreationCallback callback) {
                plugin_format_manager->createPluginInstanceAsync (
                  description, initialSampleRate, initialBufferSize,
                  std::move (callback));
              },
            .sample_rate_provider_ =
              [this] () { return audio_engine_->sample_rate (); },
            .buffer_size_provider_ =
              [this] () { return audio_engine_->block_length (); },
            .top_level_window_provider_ = plugin_host_window_provider_,
            .main_thread_dispatcher_ = main_thread_dispatcher_,
            .main_thread_callbacks_ = main_thread_callbacks_,
            .lv2_world_ = std::move (lv2_world),
          },
          this)),
      track_factory_ (std::make_unique<structure::tracks::TrackFactory> ([this] () {
        return get_final_track_dependencies ();
      })),
      tempo_object_manager_ref_ (
        utils::create_object<structure::arrangement::TempoObjectManager> (
          project_registry_,
          project_registry_)),
      monitor_fader_ (monitor_fader), metronome_ (metronome),
      port_observation_manager_ (
        utils::make_qobject_unique<
          dsp::PortObservationManager> (processing_registry_, this)),
      fixed_graph_endpoints_ (
        std::views::single (
          static_cast<dsp::graph::IProcessable *> (
            &monitor_fader.get_stereo_out_port ()))
        | std::ranges::to<std::vector> ()),
      playback_graph_endpoints_ (fixed_graph_endpoints_),
      graph_dispatcher_ (
        std::unique_ptr<dsp::graph::IGraphBuilder> (
          new ProjectGraphBuilder (*this, metronome, monitor_fader)),
        [this] () { return std::span (playback_graph_endpoints_); },
        hw_interface_,
        [this] (const std::function<void ()> &callable) {
          audio_engine_->run_with_processing_suspended (callable);
        },
        [context = this] (std::function<void ()> func) {
          QMetaObject::invokeMethod (context, func);
        },
        dsp::acquire_processable_reference,
        [&] () -> std::optional<juce::AudioWorkgroup> {
          auto * juce_hw =
            dynamic_cast<dsp::JuceHardwareAudioInterface *> (&hw_interface_);
          return juce_hw ? juce_hw->get_device_audio_workgroup () : std::nullopt;
        }())
{
  project_registry_.set_deserialization_dependencies (
    {
      *track_factory_,
      *arranger_object_factory_,
      *plugin_factory_,
      *tempo_map_wrapper_,
    });

  audio_engine_->set_monitor_out_source (monitor_fader_.get_stereo_out_port ());

  // Flush plugin-reported parameter values to Zrythm params on a
  // single shared timer, visiting the plugins of the tracks currently
  // in the project and of the global modulator rack. Plugins that
  // leave their group (slot removal, track deletion) are flushed when
  // they are removed instead
  plugin_param_flush_timer_ = utils::make_qobject_unique<QTimer> (this);
  QObject::connect (
    plugin_param_flush_timer_.get (), &QTimer::timeout, this, [this] {
      std::vector<plugins::PluginUuidReference> plugin_refs;
      for (const auto &track_ref : tracklist_->collection ()->tracks ())
        {
          auto * track = track_ref.get ();
          if (track == nullptr)
            continue;
          plugin_refs.clear ();
          track->collect_plugins (plugin_refs);
          for (const auto &plugin_ref : plugin_refs)
            {
              if (auto * plugin = plugin_ref.get (); plugin != nullptr)
                {
                  plugin->flush_plugin_values ();
                }
            }
        }
      for (const auto &plugin_ref : modulators_->get_plugins ())
        {
          if (auto * plugin = plugin_ref.get (); plugin != nullptr)
            {
              plugin->flush_plugin_values ();
            }
        }
    });
  plugin_param_flush_timer_->start (std::chrono::milliseconds{ 20 });

  QObject::connect (
    audio_engine_.get (), &dsp::AudioEngine::sampleRateChanged,
    tempo_map_wrapper_.get (), [this] (int new_rate) {
      tempo_map_wrapper_->setSampleRate (static_cast<double> (new_rate));
    });

  QObject::connect (
    port_observation_manager_.get (),
    &dsp::PortObservationManager::observationChanged, this, [this] () {
      playback_graph_endpoints_ = fixed_graph_endpoints_;
      for (auto * observer : port_observation_manager_->observers ())
        {
          playback_graph_endpoints_.push_back (observer);
        }
      graph_dispatcher_.rebuild_graph ();
    });

  // Keep an up-to-date realtime cache of the channel faders of the tracks
  // with an audio output. Tracks are only added/removed while the graph is
  // paused.
  QObject::connect (
    tracklist_->collection (), &structure::tracks::TrackCollection::rowsInserted,
    this, [this] (const QModelIndex &, int first, int last) {
      for (int i = first; i <= last; ++i)
        {
          const auto &track = tracklist_->collection ()->tracks ().at (i);
          if (auto * fader = audio_channel_fader (*track.get ()))
            {
              channel_faders_rt_.push_back (fader);
            }
        }
    });
  QObject::connect (
    tracklist_->collection (),
    &structure::tracks::TrackCollection::rowsAboutToBeRemoved, this,
    [this] (const QModelIndex &, int first, int last) {
      for (int i = first; i <= last; ++i)
        {
          const auto &track = tracklist_->collection ()->tracks ().at (i);
          auto *      ptr = track.get ();
          if (auto * fader = audio_channel_fader (*ptr))
            {
              std::erase (channel_faders_rt_, fader);
            }
        }
    });

  // The audio thread reads the solo state from the channel faders, so each
  // change of a solo state or of the track list is pushed into them
  QObject::connect (
    tracklist_->collection (),
    &structure::tracks::TrackCollection::numSoloedTracksChanged, this,
    &Project::update_fader_solo_state);

  // Sync changes from tempo-related arranger objects to the tempo map. The
  // sync logic lives on TempoObjectManager (the tempo authority); Project only
  // wires the signal and asserts the engine is stopped.
  auto *     tempo_object_manager = tempo_object_manager_ref_.get ();
  const auto rebuild_tempo_map = [this] () {
    // This must never be called while the engine is running
    assert (!audio_engine_->running ());
    tempo_object_manager_ref_.get ()->sync_to_tempo_map (*tempo_map_wrapper_);
  };
  QObject::connect (
    tempo_object_manager->tempoObjects (),
    &structure::arrangement::ArrangerObjectListModel::contentChanged,
    tempo_map_wrapper_.get (), rebuild_tempo_map);
  QObject::connect (
    tempo_object_manager->timeSignatureObjects (),
    &structure::arrangement::ArrangerObjectListModel::contentChanged,
    tempo_map_wrapper_.get (), rebuild_tempo_map);
}

Project::~Project ()
{
  if (audio_engine_->activated ())
    {
      audio_engine_->deactivate ();
    }
}

dsp::Fader &
Project::monitor_fader () const
{
  return monitor_fader_;
}

dsp::Metronome &
Project::metronome () const
{
  return metronome_;
}

void
Project::install_recording_callback (
  structure::tracks::TrackRecordingCallback callback)
{
  if (track_recording_callback_)
    {
      throw std::runtime_error (
        "install_recording_callback called more than once");
    }
  track_recording_callback_ = std::move (callback);
}

void
Project::drop_port_connections_with_missing_ports ()
{
  std::vector<std::pair<dsp::PortUuid, dsp::PortUuid>> dangling;
  for (const auto &conn : port_connections_manager_->connections ())
    {
      const auto port_exists = [this] (const dsp::PortUuid &id) {
        return utils::try_get_typed<dsp::Port> (project_registry_, id) != nullptr;
      };
      if (!port_exists (conn->src_id_) || !port_exists (conn->dest_id_))
        {
          z_warning (
            "Dropping connection {} -> {}: referenced port does not exist",
            conn->src_id_, conn->dest_id_);
          dangling.emplace_back (conn->src_id_, conn->dest_id_);
        }
    }
  for (const auto &[src, dest] : dangling)
    {
      port_connections_manager_->remove_connection (src, dest);
    }
}

void
Project::restore_modulation_input_port_setups ()
{
  project_registry_.for_each_matching<dsp::ProcessorParameter> (
    [] (dsp::ProcessorParameter &param) {
      param.setup_modulation_input_port ();
    });
}

structure::tracks::FinalTrackDependencies
Project::get_final_track_dependencies ()
{
  if (!track_recording_callback_)
    {
      throw std::runtime_error (
        "Recording callback not installed — call install_recording_callback() first");
    }
  return structure::tracks::FinalTrackDependencies{
    *tempo_map_wrapper_, project_registry_, track_recording_callback_,
    processing_registry_
  };
}

void
Project::update_fader_solo_state ()
{
  const auto is_soloed = [] (const structure::tracks::Track &track) {
    const auto * solo_param = &track.channel ()->fader ()->get_solo_param ();
    return solo_param->range ().isToggled (solo_param->baseValue ());
  };

  const bool any_soloed = tracklist_->collection ()->numSoloedTracks () > 0;
  for (const auto &track_ref : tracklist_->collection ()->tracks ())
    {
      auto * track = track_ref.get ();
      auto * channel = track->channel ();
      if (channel == nullptr)
        {
          continue;
        }
      channel->fader ()->set_muted_by_others_solo (
        any_soloed && !track->is_master () && !is_soloed (*track));
    }
}

void
Project::add_default_tracks ()
{
  using namespace zrythm::structure::tracks;
  z_return_if_fail (tracklist_);

  /* init pinned tracks */

  auto add_track =
    [&]<structure::tracks::FinalTrackSubclass TrackT> (const auto &name) {
      z_info ("Adding '{}' track", name);
      auto track_ref = track_factory_->create_empty_track<TrackT> ();
      track_ref.template get_object_as<TrackT> ()->setName (name);
      tracklist_->collection ()->add_track (track_ref);

      return track_ref.template get_object_as<TrackT> ();
    };

  /* chord */
  auto * chord_track = add_track.operator()<ChordTrack> (QObject::tr ("Chords"));
  tracklist_->singletonTracks ()->setChordTrack (chord_track);

  /* chord track MIDI expansion wiring is done in ProjectSession after
   * ProjectUiState is constructed. */

  /* add a scale */
  auto scale_ref =
    arranger_object_factory_->get_builder<structure::arrangement::ScaleObject> ()
      .with_start_ticks (units::ticks (0))
      .with_scale (
        utils::make_qobject_unique<dsp::MusicalScale> (
          dsp::MusicalScale::ScaleType::Aeolian, dsp::MusicalNote::A))
      .build_in_registry ();
  chord_track->structure::arrangement::ArrangerObjectOwner<
    structure::arrangement::ScaleObject>::add_object (scale_ref);

  /* add marker track and default markers */
  auto * marker_track =
    add_track.operator()<MarkerTrack> (QObject::tr ("Markers"));
  tracklist_->singletonTracks ()->setMarkerTrack (marker_track);
  const auto add_default_markers =
    [] (auto &marker_track_inner, const auto &factory, const auto &tempo_map) {
      {
        auto marker_ref =
          factory->template get_builder<structure::arrangement::Marker> ()
            .with_start_ticks (units::ticks (0))
            .with_name (QObject::tr ("Start"))
            .with_marker_type (structure::arrangement::Marker::MarkerType::Start)
            .build_in_registry ();
        marker_track_inner->add_object (marker_ref);
      }

      {
        const auto pos = tempo_map.musical_position_to_tick (
          { .bar = 129, .beat = 1, .sixteenth = 1, .tick = 0 });
        auto marker_ref =
          factory->template get_builder<structure::arrangement::Marker> ()
            .with_start_ticks (pos.asQuantity ())
            .with_name (QObject::tr ("End"))
            .with_marker_type (structure::arrangement::Marker::MarkerType::End)
            .build_in_registry ();
        marker_track_inner->add_object (marker_ref);
      }
    };
  add_default_markers (marker_track, arranger_object_factory_, tempo_map_);

  tracklist_->setPinnedTracksCutoff (
    static_cast<int> (tracklist_->collection ()->track_count ()));

  /* add master track */
  auto * master_track =
    add_track.operator()<MasterTrack> (QObject::tr ("Master"));
  tracklist_->singletonTracks ()->setMasterTrack (master_track);
}

void
init_from (Project &obj, const Project &other, utils::ObjectCloneType clone_type)
{
  z_debug ("cloning project...");

  // obj.transport_ = utils::clone_qobject (*other.transport_, &obj);
  // obj.audio_engine_ = utils::clone_qobject (
  //   *other.audio_engine_, &obj, clone_type, &obj, obj.device_manager_);
  obj.pool_ = utils::clone_unique (
    *other.pool_, clone_type, obj.project_registry_,
    [&obj] () {
      return obj.project_directory_path_provider_ ()
             / structure::project::ProjectPathProvider::get_path (
               structure::project::ProjectPathProvider::ProjectPath::
                 AudioFilePoolDir);
    },
    [&obj] () { return obj.audio_engine_->sample_rate (); });
  obj.tracklist_ = utils::clone_qobject (
    *other.tracklist_, &obj, clone_type, obj.project_registry_);
  obj.port_connections_manager_ =
    utils::clone_qobject (*other.port_connections_manager_, &obj);

  z_debug ("finished cloning project");
}

structure::tracks::Tracklist *
Project::tracklist () const
{
  return tracklist_.get ();
}

plugins::PluginGroup *
Project::modulators () const
{
  return modulators_.get ();
}

structure::scenes::ClipLauncher *
Project::clipLauncher () const
{
  return clip_launcher_.get ();
}

structure::scenes::ClipPlaybackService *
Project::clipPlaybackService () const
{
  return clip_playback_service_.get ();
}

dsp::Transport *
Project::getTransport () const
{
  return transport_.get ();
}

dsp::AudioEngine *
Project::engine () const
{
  return audio_engine_.get ();
}

dsp::PortObservationManager *
Project::portObservationManager () const
{
  return port_observation_manager_.get ();
}

dsp::TempoMapWrapper *
Project::getTempoMap () const
{
  return tempo_map_wrapper_.get ();
}

structure::arrangement::TempoObjectManager *
Project::tempoObjectManager () const
{
  return tempo_object_manager_ref_.get ();
}

void
Project::set_project_directory (const std::filesystem::path &dir)
{
  if (project_directory_path_provider_ () == dir)
    {
      return;
    }
  project_directory_path_provider_ = [dir] () { return dir; };
  pool_->rebuild_block_store ();
}

void
to_json (nlohmann::json &j, const Project &project)
{
  j[Project::kProjectIdKey] = project.project_id_;
  j[Project::kTempoMapKey] = project.tempo_map_;
  j[Project::kTransportKey] = project.transport_;
  j[Project::kTracklistKey] = project.tracklist_;
  j[Project::kModulatorsKey] = project.modulators_;
  // j[Project::kClipLinkGroupManagerKey] =
  // project.clip_link_group_manager_;
  j[Project::kPortConnectionsManagerKey] = project.port_connections_manager_;
  j[Project::kTempoObjectManagerKey] = *project.tempo_object_manager_ref_.get ();
  j[Project::kClipLauncherKey] = project.clip_launcher_;

  j[Project::kRegistryKey] = project.project_registry_;
}

void
from_json (const nlohmann::json &j, Project &project)
{
  try
    {
      j.at (Project::kProjectIdKey).get_to (project.project_id_);
    }
  catch (const nlohmann::json::exception &)
    {
      throw std::runtime_error (
        "project file has no projectId: it was saved by an older version "
        "of Zrythm and cannot be loaded");
    }
  if (project.project_id_.isNull ())
    {
      throw std::runtime_error (
        "project file has a malformed projectId: it was saved by an "
        "older version of Zrythm and cannot be loaded");
    }

  j.at (Project::kTempoMapKey).get_to (project.tempo_map_);

  j.at (Project::kRegistryKey).get_to (project.project_registry_);

  // Transport is required
  j.at (Project::kTransportKey).get_to (*project.transport_);

  // Tracklist is required
  j.at (Project::kTracklistKey).get_to (*project.tracklist_);

  // Optional fields
  // j.at (Project::kClipLinkGroupManagerKey)
  //   .get_to (project.clip_link_group_manager_);
  if (j.contains (Project::kPortConnectionsManagerKey))
    {
      j.at (Project::kPortConnectionsManagerKey)
        .get_to (*project.port_connections_manager_);
    }
  if (j.contains (Project::kTempoObjectManagerKey))
    {
      j.at (Project::kTempoObjectManagerKey)
        .get_to (*project.tempo_object_manager_ref_.get ());
    }
  if (j.contains (Project::kClipLauncherKey))
    {
      j.at (Project::kClipLauncherKey).get_to (*project.clip_launcher_);
    }
  if (j.contains (Project::kModulatorsKey))
    {
      j.at (Project::kModulatorsKey).get_to (*project.modulators_);
    }

  /* chord track MIDI expansion wiring is done in ProjectSession after
   * ProjectUiState is deserialized. */

  // drop connections referencing nonexistent ports
  project.drop_port_connections_with_missing_ports ();

  // restore the setup of parameter modulation inputs that is not
  // serialized
  project.restore_modulation_input_port_setups ();
}
}
