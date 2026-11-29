// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "utils/format_qt.h"
#include <fmt/std.h>

#include "controllers/project_saver.h"
#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/project_session.h"
#include "frontends/gui/dsp/quantize_options.h"
#include "frontends/gui/qquick/qfuture_qml_wrapper.h"
#include "plugins/modulators/modulator.h"
#include "structure/project/project_directory.h"
#include "structure/project/project_graph_builder.h"
#include "structure/project/project_path_provider.h"
#include "structure/tracks/channel_send.h"
#include "structure/tracks/track_processor.h"
#include "utils/app_settings.h"
#include "utils/io_utils.h"
#include "utils/version.h"

#include <QFuture>
#include <QFutureWatcher>
#include <QPointer>
#include <QPromise>
#include <QQmlEngine>

#include "operations/builtin_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"

namespace zrythm::frontends::gui
{

namespace
{

/**
 * Shows status messages as info notifications whose title is the
 * message. A message that comes after the center is destroyed is
 * dropped.
 */
operations::StatusMessageSink
make_status_message_sink (NotificationCenter &center)
{
  return
    [center_guard = QPointer<NotificationCenter> (&center)] (
      const utils::Utf8String &message) {
      if (center_guard != nullptr)
        {
          center_guard->post (Notification::Info, message.to_qstring ());
        }
    };
}

} // namespace

ProjectSession::ProjectSession (
  utils::AppSettings                                    &app_settings,
  controllers::Clipboard                                &clipboard,
  utils::IObjectRegistry                                &app_registry,
  utils::QObjectUniquePtr<structure::project::Project> &&project,
  NotificationCenter                                    &notification_center,
  operations::QuitRequest                                quit_request)
    : app_settings_ (app_settings), clipboard_ (clipboard),
      project_ (std::move (project)),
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
          this)),
      quantize_opts_editor_ (
        std::make_unique<old_dsp::QuantizeOptions> (
          dsp::notes::NoteLength::Note_1_8)),
      quantize_opts_timeline_ (
        std::make_unique<old_dsp::QuantizeOptions> (
          dsp::notes::NoteLength::Note_1_1)),
      arranger_object_creator_ (
        utils::make_qobject_unique<actions::ArrangerObjectCreator> (
          *undo_stack_,
          *project_->arrangerObjectFactory (),
          *ui_state_->snapGridTimeline (),
          *ui_state_->snapGridEditor (),
          this)),
      clip_operator_ (
        utils::make_qobject_unique<
          actions::ClipOperator> (project_->get_registry (), *undo_stack_, this)),
      arranger_object_selection_operator_ (
        utils::make_qobject_unique<actions::ArrangerObjectSelectionOperator> (
          *undo_stack_,
          [this] (structure::arrangement::ArrangerObjectPtrVariant obj_var) {
            return std::visit (
              [&] (const auto &obj)
                -> actions::ArrangerObjectSelectionOperator::ArrangerObjectOwnerPtrVariant {
                using ObjT = utils::base_type<decltype (obj)>;
                if constexpr (structure::arrangement::LaneOwnedObject<ObjT>)
                  {
                    return static_cast<
                      structure::arrangement::ArrangerObjectOwner<ObjT> *> (
                      project_->tracklist ()->getTrackLaneForObject (obj));
                  }
                else if constexpr (
                  std::is_same_v<ObjT, structure::arrangement::TempoObject>
                  || std::is_same_v<
                    ObjT, structure::arrangement::TimeSignatureObject>)
                  {
                    // Tempo/time-signature objects live on the timeline but
                    // are owned by the project's TempoObjectManager, not by a
                    // track
                    return static_cast<
                      structure::arrangement::ArrangerObjectOwner<ObjT> *> (
                      project_->tempoObjectManager ());
                  }
                else if constexpr (
                  std::is_same_v<ObjT, structure::arrangement::AutomationClip>)
                  {
                    // Automation clips are owned by automation tracks, not
                    // directly by tracks
                    return static_cast<
                      structure::arrangement::ArrangerObjectOwner<ObjT> *> (
                      project_->tracklist ()->getAutomationTrackForObject (obj));
                  }
                else if constexpr (structure::arrangement::TimelineObject<ObjT>)
                  {
                    return dynamic_cast<
                      structure::arrangement::ArrangerObjectOwner<ObjT> *> (
                      project_->tracklist ()->getTrackForTimelineObject (obj));
                  }
                else
                  {
                    return dynamic_cast<
                      structure::arrangement::ArrangerObjectOwner<ObjT> *> (
                      obj->parentObject ());
                  }
              },
              obj_var);
          },
          [this] (structure::arrangement::ArrangerObject * obj) {
            return project_->tracklist ()->getTrackForTimelineObject (obj);
          },
          *project_->arrangerObjectFactory (),
          project_->projectRegistry (),
          clipboard_,
          [this] () -> QString {
            return project_->project_id ().toString (QUuid::WithoutBraces);
          },
          [this] (
            actions::ArrangerObjectSelectionOperator::ArrangerObjectVisitor visitor) {
            project_->tracklist ()->for_each_arranger_object (visitor);
          },
          this)),
      track_creator_ (
        utils::make_qobject_unique<actions::TrackCreator> (
          *undo_stack_,
          *project_->track_factory_,
          *project_->tracklist ()->collection (),
          *project_->tracklist ()->trackRouting (),
          *project_->tracklist ()->singletonTracks (),
          this)),
      track_collection_operator_ (
        utils::make_qobject_unique<actions::TrackCollectionOperator> (
          *undo_stack_,
          project_->projectRegistry (),
          clipboard_,
          *project_->tracklist ()->collection (),
          *project_->tracklist ()->trackRouting (),
          *project_->tracklist ()->singletonTracks (),
          [this] () -> QString {
            return project_->project_id ().toString (QUuid::WithoutBraces);
          },
          this)),
      generic_plugin_ui_controller_ (
        utils::make_qobject_unique<qquick::GenericPluginUiController> (this)),
      plugin_importer_ (
        utils::make_qobject_unique<actions::PluginImporter> (
          *undo_stack_,
          *project_->plugin_factory_,
          *track_creator_,
          *project_->modulators (),
          [this, controller = generic_plugin_ui_controller_.get ()] (
            plugins::PluginUuidReference plugin_ref) {
            z_debug ("Plugin instantiation completed");
            auto * pl = plugin_ref.get ();
            controller->trackPluginUiVisibility (pl);
            // Native modulators edit inline in the Modular view; their
            // generic window stays available on demand
            const auto * configuration = pl->configuration ();
            const auto * descriptor =
              configuration != nullptr ? configuration->descriptor () : nullptr;
            const bool is_native_modulator =
              descriptor != nullptr
              && plugins::modulators::Modulator::descriptor_is_native_modulator (
                *descriptor);
            pl->setUiVisible (
              app_settings_.openPluginsOnInstantiation ()
              && !is_native_modulator);
          },
          this)),
      plugin_operator_ (
        utils::make_qobject_unique<actions::PluginOperator> (
          *undo_stack_,
          project_->projectRegistry (),
          *project_->port_connections_manager_,
          clipboard_,
          [this] () -> QString {
            return project_->project_id ().toString (QUuid::WithoutBraces);
          },
          this)),
      file_importer_ (
        utils::make_qobject_unique<actions::FileImporter> (
          *undo_stack_,
          *arranger_object_creator_,
          *track_creator_,
          *project_->tracklist ()->collection (),
          project_->tempo_map (),
          this)),
      uuid_property_operator_ (
        utils::make_qobject_unique<actions::UuidPropertyOperator> (
          *undo_stack_,
          project_->get_registry (),
          this)),
      transport_controller_ (
        utils::make_qobject_unique<controllers::TransportController> (
          *project_->transport_,
          *ui_state_->snapGridTimeline (),
          this)),
      selection_source_ (utils::make_qobject_unique<SelectionSource> (this)),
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
                    ? static_cast<const dsp::Port &> (send.get_stereo_out_port ())
                    : static_cast<const dsp::Port &> (send.get_midi_out_port ());
                return structure::project::ProjectGraphBuilder::
                  port_wiring_refusal_reason (*project_, out_port, destination);
              },
            .port_connectivity_query =
              [this] (const dsp::Port &src, const dsp::Port &dest) {
                return structure::project::ProjectGraphBuilder::
                  port_wiring_refusal_reason (*project_, src, dest);
              },
            .selection_provider =
              [this] (operations::SelectionScope scope) {
                return selection_source_->selected_items (scope);
              },
            .status_message_sink = make_status_message_sink (notification_center),
            .quit_request = std::move (quit_request) })),
      operation_registry_ (std::make_unique<operations::OperationRegistry> ()),
      operation_dispatcher_ (
        utils::make_qobject_unique<operations::OperationDispatcher> (
          *operation_registry_,
          *operation_environment_,
          this))
{
  project_->setParent (this);

  undo_stack_->set_undo_limit (app_settings_.undoStackLength ());
  QObject::connect (
    &app_settings_, &utils::AppSettings::undoStackLengthChanged,
    undo_stack_.get (),
    [this] (int limit) { undo_stack_->set_undo_limit (limit); });

  // indexChanged is emitted on every history change, also when a push
  // merges into the top applied entry and the index stays the same
  QObject::connect (
    undo_stack_.get (), &undo::UndoStack::indexChanged, this,
    &ProjectSession::update_has_unsaved_changes);

  operations::register_builtin_operations (*operation_registry_);

  mcp_service_ = utils::make_qobject_unique<mcp::McpService> (
    *operation_registry_, *operation_dispatcher_, *undo_stack_, this);
  const auto apply_mcp_settings = [this] () {
    // The environment configuration wins over the settings: it is the
    // non-interactive path for headless and CI runs.
    if (const auto config = mcp::mcp_config_from_environment ())
      {
        mcp_service_->apply_config (*config);
        return;
      }
    mcp::McpServiceConfig config;
    config.enabled = app_settings_.mcpEnabled ();
    config.port = app_settings_.mcpPort ();
    config.tokens = mcp::parse_token_entries (app_settings_.mcpTokens ());
    mcp_service_->apply_config (config);
  };
  apply_mcp_settings ();
  QObject::connect (
    &app_settings_, &utils::AppSettings::mcpEnabledChanged, this,
    apply_mcp_settings);
  QObject::connect (
    &app_settings_, &utils::AppSettings::mcpPortChanged, this,
    apply_mcp_settings);
  QObject::connect (
    &app_settings_, &utils::AppSettings::mcpTokensChanged, this,
    apply_mcp_settings);

  modular_project_model_ = utils::make_qobject_unique<ModularProjectModel> (
    *project_, *ui_state_, this);

  port_connection_operator_ = utils::make_qobject_unique<
    actions::PortConnectionOperator> (*operation_dispatcher_, this);

  processor_parameter_operator_ = utils::make_qobject_unique<
    actions::ProcessorParameterOperator> (*operation_dispatcher_, this);

  timeline_arranger_objects_ =
    utils::make_qobject_unique<TimelineArrangerObjectsModel> (this);
  timeline_arranger_objects_->setTracklist (project_->tracklist ());
  timeline_arranger_objects_->setTempoObjectManager (
    project_->tempoObjectManager ());

  editor_arranger_objects_ =
    utils::make_qobject_unique<EditorArrangerObjectsModel> (this);
  editor_arranger_objects_->setClipEditor (ui_state_->clipEditor ());

  editor_functions_ = utils::make_qobject_unique<EditorFunctionRegistry> (this);

  project_->set_audio_input_selection_provider (
    [this] (const structure::tracks::Track::Uuid &uuid)
      -> dsp::AudioInputSelection * {
      return ui_state_->find_audio_input_selection (uuid);
    });

  project_->set_midi_input_selection_provider (
    [this] (
      const structure::tracks::Track::Uuid &uuid) -> dsp::MidiInputSelection * {
      return ui_state_->find_midi_input_selection (uuid);
    });

  auto recalc_graph = [this] {
    project_->engine ()->graph_dispatcher ().recalc_graph (false);
  };
  QObject::connect (
    ui_state_.get (),
    &structure::project::ProjectUiState::audioInputSelectionChanged, this,
    recalc_graph);
  QObject::connect (
    ui_state_.get (),
    &structure::project::ProjectUiState::midiInputDeviceChanged, this,
    recalc_graph);
  QObject::connect (
    project_->port_connections_manager_.get (),
    &structure::project::PortConnectionsManager::connectionsChanged, this,
    recalc_graph);

  wire_midi_input_selections_to_tracks ();
  wire_chord_track_to_pad_bank ();

  recording_coordinator_ =
    utils::make_qobject_unique<controllers::RecordingCoordinator> (this);

  // The recording callback captures a raw pointer to the coordinator.
  // This is safe because ~ProjectSession() deactivates the engine (stopping
  // all audio callbacks) before member destruction begins, so the coordinator
  // outlives all callback invocations.
  auto * coordinator = recording_coordinator_.get ();
  project_->install_recording_callback (
    [coordinator] (
      const structure::tracks::Track::Uuid &track_id,
      units::sample_t timeline_position, const dsp::ITransport &transport,
      const dsp::MidiEventBuffer * midi_events,
      std::optional<structure::tracks::TrackProcessor::ConstStereoPortPair>
                          stereo_ports,
      units::sample_u32_t nframes) {
      auto session = coordinator->session_for_track (track_id);
      std::visit (
        utils::overload{
          [] (std::monostate) { },
          [&] (controllers::AudioRecordingSession * s) {
            if (stereo_ports.has_value ())
              {
                assert (
                  stereo_ports->first.size ()
                    == nframes.in<size_t> (units::samples)
                  && stereo_ports->second.size ()
                       == nframes.in<size_t> (units::samples));
                s->write (
                  timeline_position, transport.recording_enabled (),
                  stereo_ports->first, stereo_ports->second);
              }
          },
          [&] (controllers::MidiRecordingSession * s) {
            if (midi_events != nullptr)
              {
                s->write (
                  timeline_position, transport.recording_enabled (),
                  *midi_events, nframes);
              }
          },
        },
        session);
    });

  auto * collection = project_->tracklist ()->collection ();
  QObject::connect (
    collection, &structure::tracks::TrackCollection::trackRecordingArmedChanged,
    this,
    [this,
     coordinator_ptr = QPointer<controllers::RecordingCoordinator> (
       coordinator)] (structure::tracks::Track * track, bool armed) {
      if (coordinator_ptr.isNull ())
        return;
      if (armed)
        {
          static constexpr auto kDefaultMaxBlockLength = units::samples (8192u);
          auto       block_length = project_->engine ()->block_length ();
          const auto session_type =
            (track->input_signal_type () == dsp::PortType::Midi)
              ? controllers::RecordingCoordinator::SessionType::Midi
              : controllers::RecordingCoordinator::SessionType::Audio;
          coordinator_ptr->arm_track (
            track->get_uuid (),
            block_length > units::samples (0u)
              ? block_length
              : kDefaultMaxBlockLength,
            session_type);
        }
      else
        {
          coordinator_ptr->disarm_track (track->get_uuid ());
        }
    });

  auto * transport = project_->getTransport ();
  QObject::connect (
    transport, &dsp::Transport::playStateChanged, this,
    [coordinator_ptr = QPointer<controllers::RecordingCoordinator> (
       coordinator)] (dsp::ITransport::PlayState new_state) {
      if (coordinator_ptr.isNull ())
        return;
      if (new_state == dsp::ITransport::PlayState::Paused)
        {
          coordinator_ptr->finalizeAllSessions ();
        }
    });

  QObject::connect (
    project_->engine (), &dsp::AudioEngine::blockLengthChanged, coordinator,
    [coordinator] (int block_length) {
      coordinator->prepare_for_processing (units::samples (block_length));
    });

  auto get_lane_info =
    [project_ptr = QPointer<structure::project::Project> (project_.get ())] (
      structure::tracks::TrackUuid track_id, units::sample_t start_position,
      size_t lane_index)
    -> std::optional<
      std::tuple<structure::tracks::Track *, size_t, units::precise_tick_t>> {
    if (project_ptr.isNull ())
      return std::nullopt;
    auto * track = project_ptr->tracklist ()->get_track (track_id);
    if (track == nullptr)
      return std::nullopt;
    if (track->lanes () == nullptr)
      return std::nullopt;
    assert (!track->lanes ()->lanes ().empty ());
    // recordings always go on the last lane: the requested index is only
    // used when it lies past the current end (successive takes append new
    // lanes, and create_missing_lanes() keeps one spare lane at the end)
    const auto actual_lane_idx =
      std::max (lane_index, track->lanes ()->lanes ().size () - 1);
    track->lanes ()->create_missing_lanes (actual_lane_idx);
    const auto start_ticks = project_ptr->tempo_map ().samples_to_tick (
      units::precise_sample_t (start_position));
    return std::tuple{ track, actual_lane_idx, start_ticks.asQuantity () };
  };

  recording_materializer_ = utils::make_qobject_unique<
    controllers::RecordingMaterializer> (
    *recording_coordinator_, *undo_stack_,
    controllers::RecordingMaterializer::ArrangerObjectCreators{
      .audio_clip =
        [creator_ptr = QPointer<actions::ArrangerObjectCreator> (
           arranger_object_creator_.get ()),
         get_lane_info] (
          structure::tracks::TrackUuid track_id, units::sample_t start_position,
          const utils::audio::AudioBuffer &initial_frames, size_t lane_index)
        -> controllers::RecordingMaterializer::ClipCreationResult {
        if (creator_ptr.isNull ())
          return std::nullopt;
        auto info = get_lane_info (track_id, start_position, lane_index);
        if (!info.has_value ())
          return std::nullopt;
        auto [track, actual_lane_idx, start_ticks] = *info;
        auto *     lane = track->lanes ()->lanes ().at (actual_lane_idx).get ();
        const auto clip_name = utils::Utf8String::from_qstring (
          QObject::tr ("Recording %1").arg (track->name ()));
        auto clip_ref = creator_ptr->add_audio_clip_for_recording (
          *track, *lane, initial_frames, clip_name, start_ticks);
        return controllers::RecordingMaterializer::CreatedClip{
          std::move (clip_ref), actual_lane_idx
        };
      },
      .midi_clip =
        [creator_ptr = QPointer<actions::ArrangerObjectCreator> (
           arranger_object_creator_.get ()),
         get_lane_info] (
          structure::tracks::TrackUuid track_id, units::sample_t start_position,
          size_t lane_index)
        -> controllers::RecordingMaterializer::ClipCreationResult {
        if (creator_ptr.isNull ())
          return std::nullopt;
        auto info = get_lane_info (track_id, start_position, lane_index);
        if (!info.has_value ())
          return std::nullopt;
        auto [track, actual_lane_idx, start_ticks] = *info;
        auto * lane = track->lanes ()->lanes ().at (actual_lane_idx).get ();
        auto   clip_ref =
          creator_ptr->add_midi_clip_for_recording (*track, *lane, start_ticks);
        return controllers::RecordingMaterializer::CreatedClip{
          std::move (clip_ref), actual_lane_idx
        };
      },
      .chord_clip =
        [creator_ptr = QPointer<actions::ArrangerObjectCreator> (
           arranger_object_creator_.get ()),
         project_ptr = QPointer<structure::project::Project> (project_.get ())] (
          structure::tracks::TrackUuid track_id, units::sample_t start_position)
        -> controllers::RecordingMaterializer::ClipCreationResult {
        if (creator_ptr.isNull () || project_ptr.isNull ())
          return std::nullopt;
        auto * track = project_ptr->tracklist ()->get_track (track_id);
        if (
          track == nullptr
          || track->type () != structure::tracks::Track::Type::Chord)
          return std::nullopt;
        auto * chord_track =
          qobject_cast<structure::tracks::ChordTrack *> (track);
        if (chord_track == nullptr)
          return std::nullopt;
        const auto start_ticks = project_ptr->tempo_map ().samples_to_tick (
          units::precise_sample_t (start_position));
        auto clip_ref = creator_ptr->add_chord_clip_for_recording (
          *chord_track, start_ticks.asQuantity ());
        return controllers::RecordingMaterializer::CreatedClip{
          std::move (clip_ref), 0
        };
      },
      .midi_note =
        [creator_ptr = QPointer<actions::ArrangerObjectCreator> (
           arranger_object_creator_.get ()),
         project_ptr = QPointer<structure::project::Project> (project_.get ())] (
          structure::arrangement::MidiClip &clip, units::sample_t start_position,
          units::sample_t end_position, int pitch, int velocity, int channel) {
          if (creator_ptr.isNull () || project_ptr.isNull ())
            return;
          const auto start_ticks = project_ptr->tempo_map ().samples_to_tick (
            units::precise_sample_t (start_position));
          const auto end_ticks = project_ptr->tempo_map ().samples_to_tick (
            units::precise_sample_t (end_position));
          auto * note =
            creator_ptr->addMidiNote (&clip, start_ticks.asDouble (), pitch);
          if (note != nullptr)
            {
              note->setVelocity (velocity);
              note->setMidiChannel (channel);
              note->length ()->setTicks (
                end_ticks.asDouble () - start_ticks.asDouble ());
            }
        },
      .midi_control_event =
        [creator_ptr = QPointer<actions::ArrangerObjectCreator> (
           arranger_object_creator_.get ()),
         project_ptr = QPointer<structure::project::Project> (project_.get ())] (
          structure::arrangement::MidiClip &clip, units::sample_t position,
          structure::arrangement::MidiControlEvent::EventType type, int channel,
          int controller, int value) {
          if (creator_ptr.isNull () || project_ptr.isNull ())
            return;
          const auto ticks = project_ptr->tempo_map ().samples_to_tick (
            units::precise_sample_t (position));
          creator_ptr->add_midi_control_event (
            clip, ticks.asQuantity (), type, channel, controller, value);
        },
      .chord_object =
        [creator_ptr = QPointer<actions::ArrangerObjectCreator> (
           arranger_object_creator_.get ()),
         project_ptr = QPointer<structure::project::Project> (project_.get ()),
         pad_bank_ptr = QPointer<structure::project::ChordPadBank> (
           ui_state_->chordPadBank ())] (
          structure::arrangement::ChordClip &clip,
          units::sample_t start_position, int note_number) {
          if (
            creator_ptr.isNull () || project_ptr.isNull ()
            || pad_bank_ptr.isNull ())
            return;
          auto * descriptor = pad_bank_ptr->chord_for_note (
            static_cast<midi_byte_t> (note_number));
          if (descriptor == nullptr)
            return;
          const auto ticks = project_ptr->tempo_map ().samples_to_tick (
            units::precise_sample_t (start_position));
          creator_ptr->addChordObjectFromDescriptor (
            &clip, ticks.asDouble (), descriptor);
        },
    },
    [&settings = app_settings_] () {
      using controllers::recording::RecordingMode;
      return static_cast<RecordingMode> (std::clamp (
        settings.recordingMode (), 0,
        static_cast<int> (RecordingMode::TakesMuted)));
    },
    this);
}

ProjectSession::~ProjectSession ()
{
  project_->engine ()->deactivate ();
  recording_materializer_.reset ();
}

void
ProjectSession::track_save (QFuture<QString> future)
{
  ++saves_in_flight_;
  if (saves_in_flight_ == 1)
    {
      Q_EMIT savingChanged ();
    }
  // The watcher lives until the save ends, also when the save fails or
  // is canceled.
  auto * watcher = new QFutureWatcher<QString> (this);
  QObject::connect (watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
    --saves_in_flight_;
    watcher->deleteLater ();
    if (saves_in_flight_ == 0)
      {
        Q_EMIT savingChanged ();
      }
  });
  watcher->setFuture (std::move (future));
}

QString
ProjectSession::title () const
{
  return title_.to_qstring ();
}

void
ProjectSession::setTitle (const QString &title)
{
  const auto std_str = utils::Utf8String::from_qstring (title);
  if (title_ == std_str)
    return;

  title_ = std_str;
  Q_EMIT titleChanged (title);
}

QString
ProjectSession::projectDirectory () const
{
  return utils::Utf8String::from_path (project_directory_).to_qstring ();
}

void
ProjectSession::setProjectDirectory (const QString &directory)
{
  auto path = utils::Utf8String::from_qstring (directory).to_path ();
  if (project_directory_ == path)
    return;

  project_directory_ = path;
  Q_EMIT projectDirectoryChanged (directory);
}

structure::project::Project *
ProjectSession::project () const
{
  return project_.get ();
}

structure::project::ProjectUiState *
ProjectSession::uiState () const
{
  return ui_state_.get ();
}

undo::UndoStack *
ProjectSession::undoStack () const
{
  return undo_stack_.get ();
}

operations::OperationDispatcher *
ProjectSession::operationDispatcher () const
{
  return operation_dispatcher_.get ();
}

TimelineArrangerObjectsModel *
ProjectSession::timelineArrangerObjects () const
{
  return timeline_arranger_objects_.get ();
}

EditorArrangerObjectsModel *
ProjectSession::editorArrangerObjects () const
{
  return editor_arranger_objects_.get ();
}

EditorFunctionRegistry *
ProjectSession::editorFunctions () const
{
  return editor_functions_.get ();
}

zrythm::actions::ArrangerObjectCreator *
ProjectSession::arrangerObjectCreator () const
{
  return arranger_object_creator_.get ();
}

zrythm::actions::ClipOperator *
ProjectSession::clipOperator () const
{
  return clip_operator_.get ();
}

zrythm::actions::TrackCreator *
ProjectSession::trackCreator () const
{
  return track_creator_.get ();
}

zrythm::actions::TrackCollectionOperator *
ProjectSession::trackCollectionOperator () const
{
  return track_collection_operator_.get ();
}

actions::PluginImporter *
ProjectSession::pluginImporter () const
{
  return plugin_importer_.get ();
}

actions::PluginOperator *
ProjectSession::pluginOperator () const
{
  return plugin_operator_.get ();
}

actions::ProcessorParameterOperator *
ProjectSession::processorParameterOperator () const
{
  return processor_parameter_operator_.get ();
}

qquick::GenericPluginUiController *
ProjectSession::genericPluginUiController () const
{
  return generic_plugin_ui_controller_.get ();
}

ModularProjectModel *
ProjectSession::modularProjectModel () const
{
  return modular_project_model_.get ();
}

actions::PortConnectionOperator *
ProjectSession::portConnectionOperator () const
{
  return port_connection_operator_.get ();
}

actions::FileImporter *
ProjectSession::fileImporter () const
{
  return file_importer_.get ();
}

actions::UuidPropertyOperator *
ProjectSession::uuidPropertyOperator () const
{
  return uuid_property_operator_.get ();
}

controllers::TransportController *
ProjectSession::transportController () const
{
  return transport_controller_.get ();
}

operations::OperationEnvironment *
ProjectSession::operation_environment () const
{
  return operation_environment_.get ();
}

const operations::OperationRegistry *
ProjectSession::operation_registry () const
{
  return operation_registry_.get ();
}

SelectionSource *
ProjectSession::selectionSource () const
{
  return selection_source_.get ();
}

controllers::RecordingCoordinator *
ProjectSession::recordingCoordinator () const
{
  return recording_coordinator_.get ();
}

actions::ArrangerObjectSelectionOperator *
ProjectSession::arrangerObjectSelectionOperator () const
{
  return arranger_object_selection_operator_.get ();
}

std::optional<std::filesystem::path>
ProjectSession::get_newer_backup ()
{
  // TODO
  return std::nullopt;
  const auto filepath =
    project_directory_
    / structure::project::ProjectPathProvider::get_path (
      structure::project::ProjectPathProvider::ProjectPath::ProjectFile);

  std::filesystem::file_time_type original_time;
  if (std::filesystem::exists (filepath))
    {
      original_time = std::filesystem::last_write_time (filepath);
    }
  else
    {
      z_warning ("Failed to get last modified for {}", filepath);
      return std::nullopt;
    }

  std::filesystem::path result;
  const auto            backups_dir =
    project_directory_
    / structure::project::ProjectPathProvider::get_path (
      structure::project::ProjectPathProvider::ProjectPath::BackupsDir);
  try
    {
      for (const auto &entry : std::filesystem::directory_iterator (backups_dir))
        {
          auto full_path =
            entry.path ()
            / structure::project::ProjectPathProvider::get_path (
              structure::project::ProjectPathProvider::ProjectPath::ProjectFile);
          z_debug ("{}", full_path);

          if (std::filesystem::exists (full_path))
            {
              auto backup_time = std::filesystem::last_write_time (full_path);
              if (backup_time > original_time)
                {
                  result = entry.path ();
                  original_time = backup_time;
                }
            }
          else
            {
              z_warning ("Failed to get last modified for {}", full_path);
              return std::nullopt;
            }
        }
    }
  catch (const std::filesystem::filesystem_error &e)
    {
      z_warning ("Error accessing backup directory: {}", e.what ());
      return std::nullopt;
    }

  return result;
}

frontends::gui::qquick::QFutureQmlWrapper *
ProjectSession::save ()
{
  assert (!project_directory_.empty ());

  const auto state_id_at_save_start = undo_stack_->stateId ();
  auto       future = controllers::ProjectSaver::save (
    *project_, *ui_state_, *undo_stack_, utils::get_app_version (),
    project_directory_, false);
  track_save (future);

  auto * wrapper =
    new frontends::gui::qquick::QFutureQmlWrapperT<QString> (future);
  QObject::connect (
    wrapper, &frontends::gui::qquick::QFutureQmlWrapper::succeeded, this,
    [this, state_id_at_save_start] () {
      set_saved_state (state_id_at_save_start);
    });
  QQmlEngine::setObjectOwnership (wrapper, QQmlEngine::JavaScriptOwnership);

  return wrapper;
}

frontends::gui::qquick::QFutureQmlWrapper *
ProjectSession::saveAs (
  const QUrl    &parent_directory,
  const QString &name,
  bool           overwrite_existing_project)
{
  // The wrapper emits outcomes on a later event-loop pass than its
  // construction, so a ready future is enough for a refusal
  const auto refuse = [] {
    auto * wrapper = new frontends::gui::qquick::QFutureQmlWrapperT<QString> (
      QtFuture::makeReadyValueFuture (QString ()));
    QQmlEngine::setObjectOwnership (wrapper, QQmlEngine::JavaScriptOwnership);
    return wrapper;
  };

  if (save_as_in_flight_)
    {
      z_warning ("A Save As is already in progress; refusing this one");
      return refuse ();
    }

  if (!utils::io::is_valid_file_name (
        utils::Utf8String::from_qstring (name).view ()))
    {
      z_warning (
        "Save As refused: '{}' cannot be used as a project name",
        utils::Utf8String::from_qstring (name));
      return refuse ();
    }

  const auto parent_path = utils::io::path_strip_trailing_separators (
    utils::Utf8String::from_qurl (parent_directory).to_path ());
  if (parent_path.empty () || parent_path.is_relative ())
    {
      z_warning (
        "Save As refused: '{}' is not an absolute directory path", parent_path);
      return refuse ();
    }

  const auto new_path =
    parent_path / utils::Utf8String::from_qstring (name).to_path ();

  using structure::project::DirectoryContent;
  switch (structure::project::classify_save_target (
    parent_path, utils::Utf8String::from_qstring (name)))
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

  // The saved copy starts a separate project lineage: assign it a fresh
  // identity before the new file is written. On failure, the original
  // identity is restored while the installed identity is still current.
  const auto previous_id = project_->project_id ();
  project_->regenerate_project_id ();
  const auto installed_id = project_->project_id ();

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
      project_->set_project_id (previous_id);
      save_as_in_flight_ = false;
      future = QtFuture::makeReadyValueFuture (QString ());
    }
  track_save (future);

  auto * wrapper =
    new frontends::gui::qquick::QFutureQmlWrapperT<QString> (future);

  // On failure or cancel the original identity is restored while the
  // installed identity is still current; on success the project
  // directory and title move to the saved copy
  const auto restore_identity = [this, previous_id, installed_id] () {
    save_as_in_flight_ = false;
    if (project_->project_id () == installed_id)
      {
        project_->set_project_id (previous_id);
      }
  };
  QObject::connect (
    wrapper, &frontends::gui::qquick::QFutureQmlWrapper::failed, this,
    [restore_identity] (const QString &error) {
      z_warning ("Save As failed: {}", error);
      restore_identity ();
    });
  QObject::connect (
    wrapper, &frontends::gui::qquick::QFutureQmlWrapper::canceled, this,
    [restore_identity] () {
      z_info ("Save As canceled");
      restore_identity ();
    });
  QObject::connect (
    wrapper, &frontends::gui::qquick::QFutureQmlWrapper::succeeded, this,
    [this, new_path, future, state_id_at_save_start] () {
      save_as_in_flight_ = false;
      const auto saved_path = future.result ();
      if (!saved_path.isEmpty ())
        {
          set_saved_state (state_id_at_save_start);
          setProjectDirectory (saved_path);
          // The saved copy's pool holds the blocks from now on.
          project_->set_project_directory (
            utils::Utf8String::from_qstring (saved_path).to_path ());
          setTitle (
            utils::Utf8String::from_path (utils::io::path_get_basename (new_path))
              .to_qstring ());
        }
    });

  QQmlEngine::setObjectOwnership (wrapper, QQmlEngine::JavaScriptOwnership);

  return wrapper;
}

void
ProjectSession::set_saved_state (std::uint64_t state_id)
{
  saved_state_id_ = state_id;
  update_has_unsaved_changes ();
}

void
ProjectSession::update_has_unsaved_changes ()
{
  const bool unsaved = undo_stack_->stateId () != saved_state_id_;
  if (unsaved == has_unsaved_changes_)
    return;

  has_unsaved_changes_ = unsaved;
  Q_EMIT hasUnsavedChangesChanged ();
}

void
ProjectSession::wire_midi_input_selections_to_tracks ()
{
  auto wire_track = [this] (structure::tracks::Track * track) {
    if (track == nullptr || track->input_signal_type () != dsp::PortType::Midi)
      return;
    auto * processor = track->get_track_processor ();
    if (processor == nullptr)
      return;
    auto * selection = ui_state_->find_midi_input_selection (track->get_uuid ());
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
    collection, &structure::tracks::TrackCollection::rowsInserted, this,
    [collection, wire_track] (const QModelIndex &, int first, int last) {
      for (int i = first; i <= last; ++i)
        wire_track (collection->get_track_at_index (i));
    });
}

void
ProjectSession::wire_chord_track_to_pad_bank ()
{
  auto * chord_track = project_->tracklist ()->singletonTracks ()->chordTrack ();
  if (chord_track == nullptr)
    return;

  auto * pad_bank = ui_state_->chordPadBank ();
  chord_track->set_note_pitch_to_pitches_func (
    [pad_bank] (midi_byte_t note_pitch) {
      return pad_bank->get_pitches_for_note (note_pitch);
    });
}

} // namespace zrythm::frontends::gui
