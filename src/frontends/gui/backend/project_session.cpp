// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <optional>
#include <string_view>

#include "dsp/tick_types.h"
#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/project_session.h"
#include "frontends/gui/dsp/quantize_options.h"
#include "frontends/gui/qquick/qfuture_qml_wrapper.h"
#include "plugins/modulators/modulator.h"
#include "structure/tracks/track_processor.h"
#include "utils/app_settings.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QPointer>
#include <QQmlEngine>
#include <QString>

#include "operations/arranger_object_operations.h"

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
  utils::AppSettings                                    &settings,
  services::Clipboard                                   &clipboard,
  utils::IObjectRegistry                                &app_registry,
  utils::QObjectUniquePtr<structure::project::Project> &&project_ptr,
  NotificationCenter                                    &notification_center,
  operations::QuitRequest                                quit_request,
  bootstrap::Session::ProjectLoadRequest                 load_request)
    : bootstrap::Session (
        settings,
        app_registry,
        std::unique_ptr<structure::project::Project> (project_ptr.release ()),
        bootstrap::Session::HostHooks{
          .selection_provider =
            [this] (operations::SelectionScope scope) {
              return selection_source_->selected_items (scope);
            },
          .status_message_sink = make_status_message_sink (notification_center),
          .quit_request = std::move (quit_request),
          .load_request = std::move (load_request) }),
      clipboard_ (clipboard),
      quantize_opts_editor_ (
        std::make_unique<old_dsp::QuantizeOptions> (
          dsp::notes::NoteLength::Note_1_8)),
      quantize_opts_timeline_ (
        std::make_unique<old_dsp::QuantizeOptions> (
          dsp::notes::NoteLength::Note_1_1)),
      arranger_object_creator_ (
        utils::make_qobject_unique<
          ArrangerObjectCreator> (*operation_dispatcher (), this)),
      clip_operator_ (
        utils::make_qobject_unique<actions::ClipOperator> (
          project ()->get_registry (),
          *undo_stack (),
          this)),
      arranger_object_selection_operator_ (
        utils::make_qobject_unique<actions::ArrangerObjectSelectionOperator> (
          *undo_stack (),
          [this] (structure::arrangement::ArrangerObjectPtrVariant obj_var) {
            return std::visit (
              [&] (const auto &obj)
                -> actions::ArrangerObjectSelectionOperator::ArrangerObjectOwnerPtrVariant {
                using ObjT = utils::base_type<decltype (obj)>;
                if constexpr (structure::arrangement::LaneOwnedObject<ObjT>)
                  {
                    return static_cast<
                      structure::arrangement::ArrangerObjectOwner<ObjT> *> (
                      project ()->tracklist ()->getTrackLaneForObject (obj));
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
                      project ()->tempoObjectManager ());
                  }
                else if constexpr (
                  std::is_same_v<ObjT, structure::arrangement::AutomationClip>)
                  {
                    // Automation clips are owned by automation tracks, not
                    // directly by tracks
                    return static_cast<
                      structure::arrangement::ArrangerObjectOwner<ObjT> *> (
                      project ()->tracklist ()->getAutomationTrackForObject (
                        obj));
                  }
                else if constexpr (structure::arrangement::TimelineObject<ObjT>)
                  {
                    return dynamic_cast<
                      structure::arrangement::ArrangerObjectOwner<ObjT> *> (
                      project ()->tracklist ()->getTrackForTimelineObject (obj));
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
            return project ()->tracklist ()->getTrackForTimelineObject (obj);
          },
          *project ()->arrangerObjectFactory (),
          project ()->projectRegistry (),
          clipboard_,
          [this] () -> QString {
            return project ()->project_id ().toString (QUuid::WithoutBraces);
          },
          [this] (
            actions::ArrangerObjectSelectionOperator::ArrangerObjectVisitor visitor) {
            project ()->tracklist ()->for_each_arranger_object (visitor);
          },
          this)),
      track_creator_ (
        utils::make_qobject_unique<actions::TrackCreator> (
          *undo_stack (),
          *project ()->track_factory_,
          *project ()->tracklist ()->collection (),
          *project ()->tracklist ()->trackRouting (),
          *project ()->tracklist ()->singletonTracks (),
          this)),
      track_collection_operator_ (
        utils::make_qobject_unique<actions::TrackCollectionOperator> (
          *undo_stack (),
          project ()->projectRegistry (),
          clipboard_,
          *project ()->tracklist ()->collection (),
          *project ()->tracklist ()->trackRouting (),
          *project ()->tracklist ()->singletonTracks (),
          [this] () -> QString {
            return project ()->project_id ().toString (QUuid::WithoutBraces);
          },
          this)),
      generic_plugin_ui_controller_ (
        utils::make_qobject_unique<qquick::GenericPluginUiController> (this)),
      plugin_importer_ (
        utils::make_qobject_unique<actions::PluginImporter> (
          *undo_stack (),
          *project ()->plugin_factory_,
          *track_creator_,
          *project ()->modulators (),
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
              app_settings ().openPluginsOnInstantiation ()
              && !is_native_modulator);
          },
          this)),
      plugin_operator_ (
        utils::make_qobject_unique<actions::PluginOperator> (
          *undo_stack (),
          project ()->projectRegistry (),
          *project ()->port_connections_manager_,
          clipboard_,
          [this] () -> QString {
            return project ()->project_id ().toString (QUuid::WithoutBraces);
          },
          this)),
      file_importer_ (
        utils::make_qobject_unique<actions::FileImporter> (
          *undo_stack (),
          *operation_dispatcher (),
          *track_creator_,
          *project ()->tracklist ()->collection (),
          project ()->tempo_map (),
          this)),
      uuid_property_operator_ (
        utils::make_qobject_unique<actions::UuidPropertyOperator> (
          *undo_stack (),
          project ()->get_registry (),
          this)),
      transport_controller_ (
        utils::make_qobject_unique<TransportController> (
          *operation_dispatcher (),
          *ui_state ()->snapGridTimeline (),
          this)),
      selection_source_ (utils::make_qobject_unique<SelectionSource> (this))
{
  modular_project_model_ = utils::make_qobject_unique<ModularProjectModel> (
    *project (), *ui_state (), this);

  port_connection_operator_ = utils::make_qobject_unique<
    actions::PortConnectionOperator> (*operation_dispatcher (), this);

  processor_parameter_operator_ = utils::make_qobject_unique<
    actions::ProcessorParameterOperator> (*operation_dispatcher (), this);

  // Posts a refused creation as a warning notification.
  QObject::connect (
    arranger_object_creator_.get (), &ArrangerObjectCreator::refused, this,
    [center_guard = QPointer<NotificationCenter> (&notification_center)] (
      const QString &message) {
      if (center_guard != nullptr)
        {
          center_guard->post (Notification::Warning, message);
        }
    });

  timeline_arranger_objects_ =
    utils::make_qobject_unique<TimelineArrangerObjectsModel> (this);
  timeline_arranger_objects_->setTracklist (project ()->tracklist ());
  timeline_arranger_objects_->setTempoObjectManager (
    project ()->tempoObjectManager ());

  editor_arranger_objects_ =
    utils::make_qobject_unique<EditorArrangerObjectsModel> (this);
  editor_arranger_objects_->setClipEditor (ui_state ()->clipEditor ());

  editor_functions_ = utils::make_qobject_unique<EditorFunctionRegistry> (this);

  recording_coordinator_ =
    utils::make_qobject_unique<engine::RecordingCoordinator> (this);

  // The recording callback captures a raw pointer to the coordinator.
  // This is safe because ~ProjectSession() deactivates the engine (stopping
  // all audio callbacks) before member destruction begins, so the coordinator
  // outlives all callback invocations.
  auto * coordinator = recording_coordinator_.get ();
  project ()->install_recording_callback (
    [coordinator] (
      const structure::tracks::Track::Uuid &track_id,
      units::sample_t timeline_position, const dsp::ITransport &transport,
      const dsp::MidiEventBuffer * midi_events,
      std::optional<structure::tracks::TrackProcessor::ConstStereoPortPair>
                          stereo_ports,
      units::sample_u32_t nframes) {
      auto session = coordinator->session_for_track (type_safe::get (track_id));
      std::visit (
        utils::overload{
          [] (std::monostate) { },
          [&] (engine::AudioRecordingSession * s) {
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
          [&] (engine::MidiRecordingSession * s) {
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

  auto * collection = project ()->tracklist ()->collection ();
  QObject::connect (
    collection, &structure::tracks::TrackCollection::trackRecordingArmedChanged,
    this,
    [this,
     coordinator_ptr = QPointer<engine::RecordingCoordinator> (coordinator)] (
      structure::tracks::Track * track, bool armed) {
      if (coordinator_ptr.isNull ())
        return;
      if (armed)
        {
          static constexpr auto kDefaultMaxBlockLength = units::samples (8192u);
          auto       block_length = project ()->engine ()->block_length ();
          const auto session_type =
            (track->input_signal_type () == dsp::PortType::Midi)
              ? engine::RecordingCoordinator::SessionType::Midi
              : engine::RecordingCoordinator::SessionType::Audio;
          coordinator_ptr->arm_track (
            track->raw_uuid (),
            block_length > units::samples (0u)
              ? block_length
              : kDefaultMaxBlockLength,
            session_type);
        }
      else
        {
          coordinator_ptr->disarm_track (track->raw_uuid ());
        }
    });

  auto * transport = project ()->getTransport ();
  QObject::connect (
    transport, &dsp::Transport::playStateChanged, this,
    [coordinator_ptr = QPointer<engine::RecordingCoordinator> (coordinator)] (
      dsp::ITransport::PlayState new_state) {
      if (coordinator_ptr.isNull ())
        return;
      if (new_state == dsp::ITransport::PlayState::Paused)
        {
          coordinator_ptr->finalizeAllSessions ();
        }
    });

  QObject::connect (
    project ()->engine (), &dsp::AudioEngine::blockLengthChanged, coordinator,
    [coordinator] (int block_length) {
      coordinator->prepare_for_processing (units::samples (block_length));
    });

  auto get_lane_info =
    [project_guard = QPointer<structure::project::Project> (project ())] (
      structure::tracks::TrackUuid track_id, units::sample_t start_position,
      size_t lane_index)
    -> std::optional<
      std::tuple<structure::tracks::Track *, size_t, units::precise_tick_t>> {
    if (project_guard.isNull ())
      return std::nullopt;
    auto * track = project_guard->tracklist ()->get_track (track_id);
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
    const auto start_ticks = project_guard->tempo_map ().samples_to_tick (
      units::precise_sample_t (start_position));
    return std::tuple{ track, actual_lane_idx, start_ticks.asQuantity () };
  };

  auto * dispatcher = operation_dispatcher ();

  // Logs the refusal of an operation of the recording.
  auto report_failure =
    [] (std::string_view what, const operations::OperationReport &report) {
      if (!report.applied ())
        {
          z_warning ("Recording: {} failed: {}", what, report.message);
        }
    };

  // The created clip and its lane, or empty when the report did not
  // apply or the project is gone.
  auto to_clip =
    [report_failure,
     project_guard = QPointer<structure::project::Project> (project ())] (
      const operations::OperationReport &report, std::string_view key,
      size_t lane_index) -> engine::RecordingMaterializer::ClipCreationResult {
    report_failure ("Adding the recorded clip", report);
    if (project_guard.isNull ())
      return std::nullopt;
    const auto uuid = operations::detail::added_uuid (report, key);
    if (!uuid.has_value ())
      return std::nullopt;
    return engine::RecordingMaterializer::CreatedClip{
      structure::arrangement::ArrangerObjectUuidReference{
                                                          structure::arrangement::ArrangerObject::Uuid{ *uuid },
                                                          project_guard->get_registry () },
      lane_index
    };
  };

  recording_materializer_ = utils::make_qobject_unique<
    engine::RecordingMaterializer> (
    *recording_coordinator_, *undo_stack (),
    engine::RecordingMaterializer::ArrangerObjectCreators{
      .audio_clip =
        [dispatcher, to_clip, get_lane_info] (
          structure::tracks::TrackUuid track_id, units::sample_t start_position,
          const utils::audio::AudioBuffer &initial_frames, size_t lane_index)
        -> engine::RecordingMaterializer::ClipCreationResult {
        auto info = get_lane_info (track_id, start_position, lane_index);
        if (!info.has_value ())
          return std::nullopt;
        auto [track, actual_lane_idx, start_ticks] = *info;
        auto * lane = track->lanes ()->lanes ().at (actual_lane_idx).get ();
        auto   created = to_clip (
          dispatcher->invoke (
            operations::clip_add_audio_operation (), lane,
            dsp::TimelineTick{ start_ticks }, std::nullopt),
          operations::detail::result_keys::audio_clip, actual_lane_idx);
        if (!created.has_value ())
          return std::nullopt;
        // The clip is created without frames: the first block of the
        // take is written to its source here.
        auto &source =
          created->clip.get_object_as<structure::arrangement::AudioClip> ()
            ->get_children_view ()
            .front ()
            ->file_audio_source ();
        source.set_name (
          utils::Utf8String::from_qstring (
            QObject::tr ("Recording %1").arg (track->name ())));
        source.append_frames (initial_frames);
        return created;
      },
      .midi_clip =
        [dispatcher, to_clip, get_lane_info] (
          structure::tracks::TrackUuid track_id, units::sample_t start_position,
          size_t lane_index) -> engine::RecordingMaterializer::ClipCreationResult {
        auto info = get_lane_info (track_id, start_position, lane_index);
        if (!info.has_value ())
          return std::nullopt;
        auto [track, actual_lane_idx, start_ticks] = *info;
        auto * lane = track->lanes ()->lanes ().at (actual_lane_idx).get ();
        return to_clip (
          dispatcher->invoke (
            operations::clip_add_midi_operation (), lane,
            dsp::TimelineTick{ start_ticks }, std::nullopt, std::nullopt,
            std::nullopt),
          operations::detail::result_keys::midi_clip, actual_lane_idx);
      },
      .chord_clip =
        [dispatcher, to_clip,
         project_guard = QPointer<structure::project::Project> (project ())] (
          structure::tracks::TrackUuid track_id, units::sample_t start_position)
        -> engine::RecordingMaterializer::ClipCreationResult {
        if (project_guard.isNull ())
          return std::nullopt;
        auto * track = project_guard->tracklist ()->get_track (track_id);
        if (
          track == nullptr
          || track->type () != structure::tracks::Track::Type::Chord)
          return std::nullopt;
        auto * chord_track =
          qobject_cast<structure::tracks::ChordTrack *> (track);
        if (chord_track == nullptr)
          return std::nullopt;
        const auto start_ticks = project_guard->tempo_map ().samples_to_tick (
          units::precise_sample_t (start_position));
        return to_clip (
          dispatcher->invoke (
            operations::clip_add_chord_operation (), chord_track,
            dsp::TimelineTick{ start_ticks.asQuantity () }, std::nullopt,
            std::nullopt),
          operations::detail::result_keys::chord_clip, 0);
      },
      .midi_note =
        [dispatcher, report_failure,
         project_guard = QPointer<structure::project::Project> (project ())] (
          structure::arrangement::MidiClip &clip, units::sample_t start_position,
          units::sample_t end_position, int pitch, int velocity, int channel) {
          if (project_guard.isNull ())
            return;
          const auto &tempo_map = project_guard->tempo_map ();
          const auto  start_ticks = tempo_map.samples_to_tick (
            units::precise_sample_t (start_position));
          const auto end_ticks =
            tempo_map.samples_to_tick (units::precise_sample_t (end_position));
          const auto length = (end_ticks - start_ticks).asQuantity ();
          report_failure (
            "Adding the recorded note",
            dispatcher->invoke (
              operations::note_add_operation (), &clip,
              dsp::ContentTick{ start_ticks.asQuantity () }, pitch, length,
              velocity, channel));
        },
      .midi_control_event =
        [dispatcher, report_failure,
         project_guard = QPointer<structure::project::Project> (project ())] (
          structure::arrangement::MidiClip &clip, units::sample_t position,
          structure::arrangement::MidiControlEvent::EventType type, int channel,
          int controller, int value) {
          if (project_guard.isNull ())
            return;
          const auto ticks = project_guard->tempo_map ().samples_to_tick (
            units::precise_sample_t (position));
          report_failure (
            "Adding the recorded MIDI event",
            dispatcher->invoke (
              operations::midi_add_control_event_operation (), &clip,
              dsp::ContentTick{ ticks.asQuantity () }, type, channel,
              controller, value));
        },
      .chord_object =
        [creator =
           QPointer<ArrangerObjectCreator> (arranger_object_creator_.get ()),
         project_guard = QPointer<structure::project::Project> (project ()),
         pad_bank_ptr = QPointer<structure::project::ChordPadBank> (
           ui_state ()->chordPadBank ())] (
          structure::arrangement::ChordClip &clip,
          units::sample_t start_position, int note_number) {
          if (
            project_guard.isNull () || pad_bank_ptr.isNull ()
            || creator.isNull ())
            return;
          auto * descriptor = pad_bank_ptr->chord_for_note (
            static_cast<midi_byte_t> (note_number));
          if (descriptor == nullptr)
            return;
          const auto ticks = project_guard->tempo_map ().samples_to_tick (
            units::precise_sample_t (start_position));
          creator->addChordObjectFromDescriptor (
            &clip, ticks.asDouble (), descriptor);
        },
    },
    [app_settings_ptr = &app_settings ()] () {
      using engine::RecordingMode;
      return static_cast<RecordingMode> (std::clamp (
        app_settings_ptr->recordingMode (), 0,
        static_cast<int> (RecordingMode::TakesMuted)));
    },
    this);
}

ProjectSession::~ProjectSession ()
{
  // The recording callback of the project reaches the recording
  // coordinator and the materializer, so the engine stops before they
  // are destroyed
  project ()->engine ()->deactivate ();
  recording_materializer_.reset ();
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

ArrangerObjectCreator *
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

TransportController *
ProjectSession::transportController () const
{
  return transport_controller_.get ();
}

SelectionSource *
ProjectSession::selectionSource () const
{
  return selection_source_.get ();
}

engine::RecordingCoordinator *
ProjectSession::recordingCoordinator () const
{
  return recording_coordinator_.get ();
}

actions::ArrangerObjectSelectionOperator *
ProjectSession::arrangerObjectSelectionOperator () const
{
  return arranger_object_selection_operator_.get ();
}

qquick::QFutureQmlWrapper *
ProjectSession::save ()
{
  auto * wrapper = new qquick::QFutureQmlWrapperT<QString> (start_save ());
  QQmlEngine::setObjectOwnership (wrapper, QQmlEngine::JavaScriptOwnership);

  return wrapper;
}

qquick::QFutureQmlWrapper *
ProjectSession::saveAs (
  const QUrl    &parent_directory,
  const QString &name,
  bool           overwrite_existing_project)
{
  auto * wrapper = new qquick::QFutureQmlWrapperT<QString> (start_save_as (
    utils::Utf8String::from_qurl (parent_directory).to_path (),
    utils::Utf8String::from_qstring (name), overwrite_existing_project));
  QQmlEngine::setObjectOwnership (wrapper, QQmlEngine::JavaScriptOwnership);

  return wrapper;
}

} // namespace zrythm::frontends::gui
