// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <chrono>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "dsp/file_audio_source.h"
#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/tick_types.h"
#include "dsp/timebase.h"
#include "plugins/plugin.h"
#include "plugins/plugin_catalog.h"
#include "plugins/plugin_descriptor.h"
#include "plugins/plugin_group.h"
#include "plugins/plugin_protocol.h"
#include "services/clipboard.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/project/clipboard_payload.h"
#include "structure/project/port_connections_manager.h"
#include "structure/project/project_registry.h"
#include "structure/tracks/automation_track.h"
#include "structure/tracks/automation_tracklist.h"
#include "structure/tracks/channel_send_routing.h"
#include "structure/tracks/singleton_tracks.h"
#include "structure/tracks/track_all.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/track_lane.h"
#include "structure/tracks/track_lane_list.h"
#include "structure/tracks/track_routing.h"
#include "undo/undo_stack.h"
#include "utils/audio.h"
#include "utils/composite_object_registry.h"
#include "utils/main_thread_dispatcher.h"
#include "utils/object_registry.h"
#include "utils/refusal.h"
#include "utils/registry_utils.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QObject>
#include <QString>
#include <QUuid>

#include "helpers/arranger_object_parts.h"
#include "helpers/job_helpers.h"
#include "helpers/mock_plugin_host_window.h"
#include "helpers/scoped_qcoreapplication.h"
#include "helpers/test_plugin_factory.h"

#include "operations/arranger_operations.h"
#include "operations/builtin_operations.h"
#include "operations/clipboard_operations.h"
#include "operations/job.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include "operations/param_types.h"
#include "operations/track_operations.h"
#include "operations_test_helpers.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <type_safe/strong_typedef.hpp>

namespace zrythm::operations
{

namespace
{

using structure::arrangement::ArrangerObject;
using structure::arrangement::ArrangerObjectOwner;
using structure::arrangement::AudioClip;
using structure::arrangement::AudioSourceObject;
using structure::arrangement::AutomationClip;
using structure::arrangement::AutomationPoint;
using structure::arrangement::ChordClip;
using structure::arrangement::ChordObject;
using structure::arrangement::Marker;
using structure::arrangement::MidiClip;
using structure::arrangement::MidiControlEvent;
using structure::arrangement::MidiNote;
using structure::arrangement::ScaleObject;
using structure::arrangement::TempoObject;
using structure::arrangement::TimeSignatureObject;

constexpr double kBarTicks = 3840.0;

template <typename ObjectT>
const ObjectT *
find_owned_object (
  const ArrangerObjectOwner<ObjectT> &owner,
  std::string_view                    uuid_str)
{
  const auto target_id = structure::arrangement::ArrangerObjectUuid (
    QUuid::fromString (
      utils::Utf8String::from_utf8_encoded_string (uuid_str).to_qstring ()));
  for (const auto * candidate : owner.get_children_view ())
    {
      if (candidate->get_uuid () == target_id)
        {
          return candidate;
        }
    }
  return nullptr;
}

/**
 * Self-contained project registry, factories, tracks and operation dispatcher
 * wired to a shared Clipboard.
 */
struct ClipboardProjectHost
{
  ClipboardProjectHost (
    services::Clipboard                &clipboard,
    utils::MainThreadClosureDispatcher &main_dispatcher,
    QString                             project_id)
      : project_id_ (std::move (project_id)),
        composite_registry_ (registry_, app_registry_),
        track_collection_ (registry_), track_routing_ (registry_),
        channel_send_routing_ (track_collection_),
        arranger_parts_ (tempo_map_wrapper_, registry_, track_collection_)
  {
    const structure::tracks::FinalTrackDependencies track_deps{
      tempo_map_wrapper_, registry_, {}, processing_registry_
    };
    track_factory_ = std::make_unique<structure::tracks::TrackFactory> (
      [track_deps] { return track_deps; });
    global_modulators_ = std::make_unique<plugins::PluginGroup> (
      registry_, processing_registry_, plugins::PluginGroup::DeviceGroupType::CV,
      plugins::PluginGroup::ProcessingTypeHint::Custom);
    plugin_factory_ = std::make_unique<test_helpers::TestPluginFactory> (
      registry_, plugin_catalog_, main_dispatcher,
      test_helpers::make_mock_plugin_host_window_factory (
        std::make_shared<test_helpers::MockPluginHostWindowState> ()));
    registry_.set_deserialization_dependencies (
      { *track_factory_, arranger_parts_.arranger_object_factory (),
        *plugin_factory_, tempo_map_wrapper_ });

    undo_stack_ = std::make_unique<undo::UndoStack> ([this] (auto action, auto) {
      ++engine_request_count_;
      if (
        drop_push_requests_from_ == 0
        || engine_request_count_ < drop_push_requests_from_)
        {
          action ();
        }
    });

    auto marker_ref =
      track_factory_->create_empty_track<structure::tracks::MarkerTrack> ();
    auto chord_ref =
      track_factory_->create_empty_track<structure::tracks::ChordTrack> ();
    auto master_ref =
      track_factory_->create_empty_track<structure::tracks::MasterTrack> ();
    singleton_tracks_.setMarkerTrack (
      marker_ref.get_object_as<structure::tracks::MarkerTrack> ());
    singleton_tracks_.setChordTrack (
      chord_ref.get_object_as<structure::tracks::ChordTrack> ());
    singleton_tracks_.setMasterTrack (
      master_ref.get_object_as<structure::tracks::MasterTrack> ());
    track_collection_.add_track (marker_ref);
    track_collection_.add_track (chord_ref);
    track_collection_.add_track (master_ref);

    register_builtin_operations (operation_registry_);
    environment_ = std::make_unique<OperationEnvironment> (
      composite_registry_, registry_, *undo_stack_, track_collection_,
      *track_factory_, track_routing_, channel_send_routing_, singleton_tracks_,
      port_connections_manager_, arranger_parts_.arranger_object_factory (),
      arranger_parts_.tempo_object_manager (), tempo_map_wrapper_,
      arranger_parts_.scenes (), nullptr, SessionHooks{},
      ClipboardSupport (clipboard, registry_, [this] { return project_id_; }),
      PluginSupport{ plugin_catalog_, *plugin_factory_, *global_modulators_ });
    dispatcher_ = std::make_unique<OperationDispatcher> (
      operation_registry_, *environment_);
  }

  OperationReport dispatch (
    OperationId            id,
    nlohmann::json         args = nlohmann::json::object (),
    const DispatchOptions &options = {}) const
  {
    const auto * op = operation_registry_.find (id);
    if (
      !options.expected_revision.has_value () && op != nullptr
      && op->requires_expected_revision ())
      {
        auto with_revision = options;
        with_revision.expected_revision = undo_stack_->revision ();
        return operation_registry_.dispatch (
          id, args, *environment_, with_revision);
      }
    return operation_registry_.dispatch (id, args, *environment_, options);
  }

  std::size_t arranger_object_count () const
  {
    return nlohmann::json (registry_)
      .at (structure::project::ProjectRegistry::kArrangerObjectsKey)
      .size ();
  }

  structure::tracks::MidiTrack * add_midi_track ()
  {
    auto ref =
      track_factory_->create_empty_track<structure::tracks::MidiTrack> ();
    track_collection_.add_track (ref);
    return ref.get_object_as<structure::tracks::MidiTrack> ();
  }

  structure::tracks::AudioTrack * add_audio_track ()
  {
    auto ref =
      track_factory_->create_empty_track<structure::tracks::AudioTrack> ();
    track_collection_.add_track (ref);
    return ref.get_object_as<structure::tracks::AudioTrack> ();
  }

  /** Adds a track of the type @p type and returns it. */
  structure::tracks::Track &add_track (structure::tracks::Track::Type type)
  {
    auto   track_ref = track_factory_->create_empty_track (type);
    auto * track = track_ref.get ();
    track_collection_.add_track (track_ref);
    return *track;
  }

  /** Adds an audio bus and returns it. */
  structure::tracks::Track &add_audio_bus ()
  {
    return add_track (structure::tracks::Track::Type::AudioBus);
  }

  /**
   * Adds a bundled plugin named @p name of the category @p category
   * to the catalog and, through plugin.add, to the track with the UUID
   * string @p track_uuid or to a new track of its type, and returns
   * the UUID string of the plugin.
   */
  std::string add_plugin (
    const std::string      &name,
    plugins::PluginCategory category,
    std::string             track_uuid = {})
  {
    auto descriptor = std::make_unique<plugins::PluginDescriptor> ();
    descriptor->name_ = utils::Utf8String::from_utf8_encoded_string (name);
    descriptor->protocol_ = plugins::Protocol::ProtocolType::Internal;
    descriptor->unique_id_ = utils::Utf8String::from_utf8_encoded_string (name);
    descriptor->num_audio_ins_ =
      category == plugins::PluginCategory::Instrument ? 0 : 2;
    descriptor->num_audio_outs_ = 2;
    descriptor->num_midi_ins_ = 1;
    descriptor->num_cv_outs_ =
      category == plugins::PluginCategory::Modulator ? 1 : 0;
    descriptor->category_ = category;
    plugin_catalog_.add_descriptor (std::move (descriptor));

    nlohmann::json args{
      { "descriptor", { { "protocol", "Internal" }, { "unique_id", name } } }
    };
    if (!track_uuid.empty ())
      {
        args["track"] = std::move (track_uuid);
      }
    const auto report = dispatch ({ "plugin", "add" }, std::move (args));
    EXPECT_TRUE (report.applied ()) << report.message;
    return report.result.at ("plugin").get<std::string> ();
  }

  /**
   * Adds a bundled audio effect named @p name to the inserts of the
   * audio bus with the UUID string @p bus_uuid, and returns the UUID
   * string of the plugin.
   */
  std::string add_effect (const std::string &name, std::string bus_uuid)
  {
    return add_plugin (
      name, plugins::PluginCategory::Reverb, std::move (bus_uuid));
  }

  /** The UUID string of @p track, in the form the results carry it. */
  static std::string uuid_of (const structure::tracks::Track &track)
  {
    return uuid_to_string (track);
  }

  /** The names of the plugins of @p group, in group order. */
  static std::vector<std::string>
  plugin_names_in (const plugins::PluginGroup &group)
  {
    return group.get_plugins (false)
           | std::views::transform ([] (const auto &plugin_ref) {
               return std::string (plugin_ref.get ()->get_name ().view ());
             })
           | std::ranges::to<std::vector> ();
  }

  Marker * add_marker (Marker::MarkerType type, double ticks)
  {
    auto ref =
      utils::create_object<Marker> (registry_, tempo_map_wrapper_, type);
    auto * marker = ref.get_object_as<Marker> ();
    marker->position ()->setTicks (ticks);
    singleton_tracks_.markerTrack ()->ArrangerObjectOwner<Marker>::add_object (
      ref);
    return marker;
  }

  MidiClip *
  add_midi_clip (structure::tracks::MidiTrack &track, double ticks, double len)
  {
    auto ref =
      utils::create_object<MidiClip> (registry_, tempo_map_wrapper_, registry_);
    auto * clip = ref.get_object_as<MidiClip> ();
    clip->position ()->setTicks (ticks);
    clip->length ()->setTicks (len);
    track.lanes ()->getFirstLane ()->ArrangerObjectOwner<MidiClip>::add_object (
      ref);
    return clip;
  }

  AudioClip * add_audio_clip (
    structure::tracks::AudioTrack &track,
    double                         ticks,
    double                         len,
    bool                           with_source = false)
  {
    auto ref = utils::create_object<AudioClip> (
      registry_, tempo_map_wrapper_, registry_);
    auto * clip = ref.get_object_as<AudioClip> ();
    clip->position ()->setTicks (ticks);
    clip->length ()->setTicks (len);
    if (with_source)
      {
        auto fas_ref = utils::create_object<dsp::FileAudioSource> (
          registry_, utils::audio::AudioBuffer (2, 64),
          dsp::FileAudioSource::BitDepth::BIT_DEPTH_16,
          units::sample_rate (44100), units::bpm (120.0),
          utils::Utf8String::from_utf8_encoded_string ("test"));
        auto src_ref = utils::create_object<AudioSourceObject> (
          registry_, tempo_map_wrapper_, registry_, fas_ref);
        clip->ArrangerObjectOwner<AudioSourceObject>::add_object (src_ref);
      }
    track.lanes ()->getFirstLane ()->ArrangerObjectOwner<AudioClip>::add_object (
      ref);
    return clip;
  }

  MidiNote * add_note (MidiClip &clip, double ticks, double len)
  {
    auto   ref = utils::create_object<MidiNote> (registry_, tempo_map_wrapper_);
    auto * note = ref.get_object_as<MidiNote> ();
    note->position ()->setTicks (ticks);
    note->length ()->setTicks (len);
    clip.ArrangerObjectOwner<MidiNote>::add_object (ref);
    return note;
  }

  QString              project_id_;
  dsp::TempoMap        tempo_map_{ units::sample_rate (44100.0) };
  dsp::TempoMapWrapper tempo_map_wrapper_{ tempo_map_ };
  // Declared before registry_ so that it is destroyed after it: the tracks
  // of registry_ hold references on the processors in it
  utils::ObjectRegistry                            processing_registry_;
  structure::project::ProjectRegistry              registry_;
  utils::ObjectRegistry                            app_registry_;
  utils::CompositeObjectRegistry                   composite_registry_;
  structure::tracks::SingletonTracks               singleton_tracks_;
  structure::tracks::TrackCollection               track_collection_;
  structure::tracks::TrackRouting                  track_routing_;
  structure::tracks::ChannelSendRouting            channel_send_routing_;
  structure::project::PortConnectionsManager       port_connections_manager_;
  test_helpers::ArrangerObjectParts                arranger_parts_;
  std::unique_ptr<structure::tracks::TrackFactory> track_factory_;
  plugins::discovery::PluginCatalog                plugin_catalog_;
  // Declared before plugin_factory_ and environment_, which reach them
  std::unique_ptr<plugins::PluginGroup>            global_modulators_;
  std::unique_ptr<test_helpers::TestPluginFactory> plugin_factory_;
  std::unique_ptr<undo::UndoStack>                 undo_stack_;
  OperationRegistry                                operation_registry_;
  std::unique_ptr<OperationEnvironment>            environment_;
  std::unique_ptr<OperationDispatcher>             dispatcher_;
  int                                              engine_request_count_{};
  int                                              drop_push_requests_from_{};
};

class ClipboardOperationsTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    app_ = std::make_unique<test_helpers::ScopedQCoreApplication> ();
    dispatcher_context_ = std::make_unique<QObject> ();
    main_dispatcher_ = std::make_unique<utils::MainThreadClosureDispatcher> (
      *dispatcher_context_, std::chrono::milliseconds{ 10 });
    host_ = std::make_unique<ClipboardProjectHost> (
      clipboard_, *main_dispatcher_, QStringLiteral ("project-a"));
  }

  void TearDown () override
  {
    host_.reset ();
    main_dispatcher_.reset ();
    dispatcher_context_.reset ();
    app_.reset ();
  }

  std::unique_ptr<ClipboardProjectHost> make_other_project ()
  {
    return std::make_unique<ClipboardProjectHost> (
      clipboard_, *main_dispatcher_, QStringLiteral ("project-b"));
  }

  std::unique_ptr<test_helpers::ScopedQCoreApplication> app_;
  std::unique_ptr<QObject>                              dispatcher_context_;
  std::unique_ptr<utils::MainThreadClosureDispatcher>   main_dispatcher_;
  services::Clipboard                                   clipboard_;
  std::unique_ptr<ClipboardProjectHost>                 host_;
};

TEST_F (ClipboardOperationsTest, ClipboardGetReportsEmptyAndPopulatedPayloads)
{
  auto report = host_->dispatch ({ "clipboard", "get" });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.result.at ("empty").get<bool> ());
  EXPECT_EQ (report.result.at ("count").get<std::size_t> (), 0u);

  auto * marker = host_->add_marker (Marker::MarkerType::Custom, 960.0);
  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (
        arranger_copy_operation (), std::vector<ArrangerObject *>{ marker })
      .applied ());

  report = host_->dispatch ({ "clipboard", "get" });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_FALSE (report.result.at ("empty").get<bool> ());
  EXPECT_EQ (report.result.at ("type").get<std::string> (), "arranger_objects");
  EXPECT_EQ (report.result.at ("count").get<std::size_t> (), 1u);
  EXPECT_FALSE (report.result.contains ("source_project_id"));
  EXPECT_TRUE (report.result.at ("same_project").get<bool> ());

  auto other = make_other_project ();
  report = other->dispatch ({ "clipboard", "get" });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_FALSE (report.result.at ("same_project").get<bool> ());

  // Tracks and plugins payload types report their wire names.
  clipboard_.set_payload (
    structure::project::ClipboardPayload::create (
      host_->registry_, structure::project::ClipboardPayload::Type::Tracks, {},
      QStringLiteral ("project-a")));
  report = host_->dispatch ({ "clipboard", "get" });
  ASSERT_TRUE (report.applied ());
  EXPECT_EQ (report.result.at ("type").get<std::string> (), "tracks");

  clipboard_.set_payload (
    structure::project::ClipboardPayload::create (
      host_->registry_, structure::project::ClipboardPayload::Type::Plugins, {},
      QStringLiteral ("project-a")));
  report = host_->dispatch ({ "clipboard", "get" });
  ASSERT_TRUE (report.applied ());
  EXPECT_EQ (report.result.at ("type").get<std::string> (), "plugins");

  // Unwired environment refuses clipboard operations with Unavailable.
  OperationEnvironment unwired (
    host_->composite_registry_, host_->registry_, *host_->undo_stack_,
    host_->track_collection_, *host_->track_factory_, host_->track_routing_,
    host_->channel_send_routing_, host_->singleton_tracks_,
    host_->port_connections_manager_,
    host_->arranger_parts_.arranger_object_factory (),
    host_->arranger_parts_.tempo_object_manager (), host_->tempo_map_wrapper_,
    host_->arranger_parts_.scenes ());
  OperationDispatcher unwired_dispatcher (host_->operation_registry_, unwired);
  report = unwired_dispatcher.invoke (clipboard_get_operation ());
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
  report = unwired_dispatcher.invoke (
    arranger_copy_operation (), std::vector<ArrangerObject *>{ marker });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
}

TEST_F (
  ClipboardOperationsTest,
  ArrangerCopyStoresAnchorAndLaneIndicesAndRefusesInvalidInputs)
{
  auto * marker = host_->add_marker (Marker::MarkerType::Custom, 480.0);
  auto * start_marker = host_->add_marker (Marker::MarkerType::Start, 0.0);
  auto * midi_track = host_->add_midi_track ();
  auto * clip1 = host_->add_midi_clip (*midi_track, 2000.0, 4000.0);
  auto * clip2 = host_->add_midi_clip (*midi_track, 7000.0, 2000.0);
  auto * note1 = host_->add_note (*clip1, 100.0, 400.0);
  auto * note2 = host_->add_note (*clip2, 200.0, 400.0);
  auto * audio_track = host_->add_audio_track ();
  auto * audio_clip =
    host_->add_audio_clip (*audio_track, 3000.0, 1000.0, /*with_source=*/true);
  auto * audio_source =
    audio_clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
      .front ();
  auto orphan_ref = utils::create_object<ScaleObject> (
    host_->registry_, host_->tempo_map_wrapper_);
  auto * orphan = orphan_ref.get_object_as<ScaleObject> ();

  // Copy marker + lane clip: Control operation pushes no undo step, stores
  // earliest position as anchor and lane index of the lane clip.
  auto report = host_->dispatcher_->invoke (
    arranger_copy_operation (), std::vector<ArrangerObject *>{ marker, clip1 });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.result.at ("copied").get<std::size_t> (), 2u);
  EXPECT_EQ (host_->undo_stack_->count (), 0);
  EXPECT_TRUE (report.affected_objects.empty ());
  const auto &payload = clipboard_.payload ();
  ASSERT_TRUE (payload.has_value ());
  EXPECT_DOUBLE_EQ (
    payload->metadata ()
      .at (structure::project::ClipboardPayload::kAnchorTicksMetadataKey)
      .get<double> (),
    480.0);
  EXPECT_EQ (
    payload->metadata ()
      .at (structure::project::ClipboardPayload::kLaneIndicesMetadataKey)
      .at (id_of (*clip1))
      .get<std::size_t> (),
    0u);

  // Pre-start clip child with negative content ticks encodes and decodes
  // through the clipboard schema for cross-instance paste.
  auto * pre_start_note = host_->add_note (*clip1, -120.0, 240.0);
  report = host_->dispatcher_->invoke (
    arranger_copy_operation (), std::vector<ArrangerObject *>{ pre_start_note });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (clipboard_.payload ().has_value ());
  const auto decoded_negative_anchor =
    structure::project::ClipboardPayload::decode_from_clipboard_text (
      clipboard_.payload ()->encode_to_clipboard_text ());
  ASSERT_TRUE (decoded_negative_anchor.has_value ());
  EXPECT_DOUBLE_EQ (
    decoded_negative_anchor->metadata ()
      .at (structure::project::ClipboardPayload::kAnchorTicksMetadataKey)
      .get<double> (),
    -120.0);

  // Refusals: duplicate UUID, parent+child, mixed spaces, different clips,
  // start marker, audio source, unowned object.
  report = host_->dispatcher_->invoke (
    arranger_copy_operation (), std::vector<ArrangerObject *>{ marker, marker });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  report = host_->dispatcher_->invoke (
    arranger_copy_operation (), std::vector<ArrangerObject *>{ clip1, note1 });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  report = host_->dispatcher_->invoke (
    arranger_copy_operation (), std::vector<ArrangerObject *>{ marker, note1 });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  report = host_->dispatcher_->invoke (
    arranger_copy_operation (), std::vector<ArrangerObject *>{ note1, note2 });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  report = host_->dispatcher_->invoke (
    arranger_copy_operation (), std::vector<ArrangerObject *>{ start_marker });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);

  report = host_->dispatcher_->invoke (
    arranger_copy_operation (), std::vector<ArrangerObject *>{ audio_source });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);

  report = host_->dispatcher_->invoke (
    arranger_copy_operation (), std::vector<ArrangerObject *>{ orphan });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
}

TEST_F (
  ClipboardOperationsTest,
  ArrangerCutCopiesAndDeletesInOneUndoStepAndStaysAtomicOnRefusal)
{
  auto * marker = host_->add_marker (Marker::MarkerType::Custom, 960.0);
  auto * start_marker = host_->add_marker (Marker::MarkerType::Start, 0.0);
  auto * midi_track = host_->add_midi_track ();
  auto * clip = host_->add_midi_clip (*midi_track, 1920.0, 2000.0);
  auto * lane = midi_track->lanes ()->getFirstLane ();
  auto   tempo_ref = utils::create_object<TempoObject> (
    host_->registry_, host_->tempo_map_wrapper_);
  auto * tempo = tempo_ref.get_object_as<TempoObject> ();
  tempo->position ()->setTicks (3840.0);
  host_->arranger_parts_.tempo_object_manager ()
    .ArrangerObjectOwner<TempoObject>::add_object (tempo_ref);

  // Refusal on start marker leaves clipboard empty and project untouched.
  auto report = host_->dispatcher_->invoke (
    arranger_cut_operation (),
    std::vector<ArrangerObject *>{ marker, start_marker });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_FALSE (clipboard_.payload ().has_value ());
  EXPECT_EQ (host_->undo_stack_->count (), 0);
  EXPECT_TRUE (
    host_->singleton_tracks_.markerTrack ()
      ->ArrangerObjectOwner<Marker>::contains_object (marker->get_uuid ()));

  // Refused engine pause leaves both project and clipboard untouched.
  host_->drop_push_requests_from_ = host_->engine_request_count_ + 1;
  report = host_->dispatcher_->invoke (
    arranger_cut_operation (), std::vector<ArrangerObject *>{ marker, tempo });
  EXPECT_TRUE (report.failed ());
  EXPECT_FALSE (clipboard_.payload ().has_value ());
  EXPECT_EQ (host_->undo_stack_->count (), 0);
  EXPECT_TRUE (
    host_->singleton_tracks_.markerTrack ()
      ->ArrangerObjectOwner<Marker>::contains_object (marker->get_uuid ()));
  host_->drop_push_requests_from_ = 0;

  // Successful cut copies and deletes both objects in one undo step.
  const auto marker_id = marker->get_uuid ();
  const auto clip_id = clip->get_uuid ();
  report = host_->dispatcher_->invoke (
    arranger_cut_operation (), std::vector<ArrangerObject *>{ marker, clip });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.result.at ("cut").get<std::size_t> (), 2u);
  EXPECT_EQ (report.affected_objects.size (), 2u);
  ASSERT_TRUE (clipboard_.payload ().has_value ());
  EXPECT_EQ (clipboard_.payload ()->roots ().size (), 2u);
  EXPECT_FALSE (
    host_->singleton_tracks_.markerTrack ()
      ->ArrangerObjectOwner<Marker>::contains_object (marker_id));
  EXPECT_FALSE (lane->ArrangerObjectOwner<MidiClip>::contains_object (clip_id));
  EXPECT_EQ (host_->undo_stack_->count (), 1);

  // Single undo restores both objects.
  host_->undo_stack_->undo ();
  EXPECT_TRUE (
    host_->singleton_tracks_.markerTrack ()
      ->ArrangerObjectOwner<Marker>::contains_object (marker_id));
  EXPECT_TRUE (lane->ArrangerObjectOwner<MidiClip>::contains_object (clip_id));

  // A clipboard text-source write failure after deletions returns Error with
  // command_texts and affected_objects populated, result null, and the
  // previous clipboard payload intact.
  services::Clipboard failing_clipboard (
    services::Clipboard::TextSource{
      .read_text = [] { return QString{}; },
      .write_text =
        [] (const QString &) {
          throw std::runtime_error ("OS clipboard unavailable");
        } });
  ClipboardProjectHost failing_host (
    failing_clipboard, *main_dispatcher_, QStringLiteral ("project-fail"));
  auto * failing_marker =
    failing_host.add_marker (Marker::MarkerType::Custom, 480.0);
  report = failing_host.dispatcher_->invoke (
    arranger_cut_operation (), std::vector<ArrangerObject *>{ failing_marker });
  EXPECT_TRUE (report.failed ());
  EXPECT_TRUE (report.result.is_null ());
  EXPECT_EQ (report.command_texts.size (), 1u);
  EXPECT_EQ (report.affected_objects.size (), 1u);
  EXPECT_FALSE (failing_clipboard.payload ().has_value ());
  EXPECT_FALSE (
    failing_host.singleton_tracks_.markerTrack ()->ArrangerObjectOwner<Marker>::
      contains_object (failing_marker->get_uuid ()));
}

TEST_F (
  ClipboardOperationsTest,
  ArrangerPasteOnTimelineAttachesTimelineObjectsAndAutomationClips)
{
  auto * marker = host_->add_marker (Marker::MarkerType::Custom, 0.0);
  auto * midi_track = host_->add_midi_track ();
  auto * midi_clip = host_->add_midi_clip (*midi_track, 960.0, 1920.0);
  auto * scale_ref_owner = host_->singleton_tracks_.chordTrack ();
  auto   scale_ref = utils::create_object<ScaleObject> (
    host_->registry_, host_->tempo_map_wrapper_);
  auto * scale = scale_ref.get_object_as<ScaleObject> ();
  scale->position ()->setTicks (1920.0);
  scale_ref_owner->ArrangerObjectOwner<ScaleObject>::add_object (scale_ref);
  auto chord_clip_ref = utils::create_object<ChordClip> (
    host_->registry_, host_->tempo_map_wrapper_, host_->registry_);
  auto * chord_clip = chord_clip_ref.get_object_as<ChordClip> ();
  chord_clip->position ()->setTicks (1920.0);
  chord_clip->length ()->setTicks (960.0);
  scale_ref_owner->ArrangerObjectOwner<ChordClip>::add_object (chord_clip_ref);
  auto ts_ref = utils::create_object<TimeSignatureObject> (
    host_->registry_, host_->tempo_map_wrapper_);
  auto * ts = ts_ref.get_object_as<TimeSignatureObject> ();
  ts->position ()->setTicks (0.0);
  host_->arranger_parts_.tempo_object_manager ()
    .ArrangerObjectOwner<TimeSignatureObject>::add_object (ts_ref);

  // Copy and paste marker + MIDI clip + scale + chord clip + time signature
  // at bar 2 (3840 ticks) via JSON dispatch.
  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (
        arranger_copy_operation (),
        std::vector<ArrangerObject *>{ marker, midi_clip, scale, chord_clip, ts })
      .applied ());

  auto report = host_->dispatch (
    {
      "arranger", "paste"
  },
    nlohmann::json{ { "ticks", kBarTicks }, { "track", id_of (*midi_track) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (report.result.at ("objects").size (), 5u);
  EXPECT_FALSE (report.result.contains ("warnings"));
  EXPECT_EQ (host_->undo_stack_->count (), 1);

  const auto  &pasted_ids = report.result.at ("objects");
  const auto * pasted_marker = find_owned_object<Marker> (
    *host_->singleton_tracks_.markerTrack (),
    pasted_ids.at (0).get<std::string> ());
  const auto * pasted_midi_clip = find_owned_object<MidiClip> (
    *midi_track->lanes ()->getFirstLane (),
    pasted_ids.at (1).get<std::string> ());
  const auto * pasted_scale = find_owned_object<ScaleObject> (
    *scale_ref_owner, pasted_ids.at (2).get<std::string> ());
  const auto * pasted_chord_clip = find_owned_object<ChordClip> (
    *scale_ref_owner, pasted_ids.at (3).get<std::string> ());
  const auto * pasted_ts = find_owned_object<TimeSignatureObject> (
    host_->arranger_parts_.tempo_object_manager (),
    pasted_ids.at (4).get<std::string> ());
  ASSERT_NE (pasted_marker, nullptr);
  ASSERT_NE (pasted_midi_clip, nullptr);
  ASSERT_NE (pasted_scale, nullptr);
  ASSERT_NE (pasted_chord_clip, nullptr);
  ASSERT_NE (pasted_ts, nullptr);
  EXPECT_DOUBLE_EQ (pasted_marker->position ()->ticks (), kBarTicks);
  EXPECT_DOUBLE_EQ (pasted_midi_clip->position ()->ticks (), kBarTicks + 960.0);
  EXPECT_DOUBLE_EQ (pasted_scale->position ()->ticks (), kBarTicks + 1920.0);
  EXPECT_DOUBLE_EQ (
    pasted_chord_clip->position ()->ticks (), kBarTicks + 1920.0);
  EXPECT_DOUBLE_EQ (pasted_ts->position ()->ticks (), kBarTicks);

  // Single undo removes all 5 pasted objects from their owners.
  host_->undo_stack_->undo ();
  EXPECT_EQ (
    host_->singleton_tracks_.markerTrack ()
      ->ArrangerObjectOwner<Marker>::get_children_view ()
      .size (),
    1u);
  EXPECT_EQ (
    midi_track->lanes ()
      ->getFirstLane ()
      ->ArrangerObjectOwner<MidiClip>::get_children_view ()
      .size (),
    1u);
  EXPECT_EQ (
    scale_ref_owner->ArrangerObjectOwner<ScaleObject>::get_children_view ()
      .size (),
    1u);
  EXPECT_EQ (
    scale_ref_owner->ArrangerObjectOwner<ChordClip>::get_children_view ().size (),
    1u);
  EXPECT_EQ (
    host_->arranger_parts_.tempo_object_manager ()
      .ArrangerObjectOwner<TimeSignatureObject>::get_children_view ()
      .size (),
    1u);

  // Pasting a second time produces fresh, independent UUIDs.
  auto second = host_->dispatch (
    {
      "arranger", "paste"
  },
    nlohmann::json{
      { "ticks", kBarTicks * 2.0 }, { "track", id_of (*midi_track) } });
  ASSERT_TRUE (second.applied ()) << second.message;
  ASSERT_EQ (second.result.at ("objects").size (), 5u);
  EXPECT_NE (
    report.result.at ("objects").at (0), second.result.at ("objects").at (0));

  // Same-project AudioClip pastes onto an AudioTrack at the shifted position.
  auto * audio_track = host_->add_audio_track ();
  auto * audio_clip =
    host_->add_audio_clip (*audio_track, 480.0, 1000.0, /*with_source=*/true);
  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (
        arranger_copy_operation (), std::vector<ArrangerObject *>{ audio_clip })
      .applied ());
  auto audio_paste = host_->dispatch (
    {
      "arranger", "paste"
  },
    nlohmann::json{ { "ticks", 3000.0 }, { "track", id_of (*audio_track) } });
  ASSERT_TRUE (audio_paste.applied ()) << audio_paste.message;
  ASSERT_EQ (audio_paste.result.at ("objects").size (), 1u);
  EXPECT_FALSE (audio_paste.result.contains ("warnings"));
  const auto * pasted_audio = find_owned_object<AudioClip> (
    *audio_track->lanes ()->getFirstLane (),
    audio_paste.result.at ("objects").at (0).get<std::string> ());
  ASSERT_NE (pasted_audio, nullptr);
  EXPECT_DOUBLE_EQ (pasted_audio->position ()->ticks (), 3000.0);

  // Automation clip pastes into an explicit automation_track parameter.
  auto * atl = audio_track->automationTracklist ();
  ASSERT_NE (atl, nullptr);
  ASSERT_FALSE (atl->automation_tracks ().empty ());
  auto * auto_track = atl->automation_tracks ().front ();
  auto   auto_clip_ref = utils::create_object<AutomationClip> (
    host_->registry_, host_->tempo_map_wrapper_, host_->registry_);
  auto * auto_clip = auto_clip_ref.get_object_as<AutomationClip> ();
  auto_clip->position ()->setTicks (480.0);
  auto_clip->length ()->setTicks (960.0);
  auto_track->ArrangerObjectOwner<AutomationClip>::add_object (auto_clip_ref);

  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (
        arranger_copy_operation (), std::vector<ArrangerObject *>{ auto_clip })
      .applied ());
  auto auto_paste = host_->dispatch (
    {
      "arranger", "paste"
  },
    nlohmann::json{
      { "ticks", 2400.0 }, { "automation_track", id_of (*auto_track) } });
  ASSERT_TRUE (auto_paste.applied ()) << auto_paste.message;
  ASSERT_EQ (auto_paste.result.at ("objects").size (), 1u);
  const auto * pasted_auto_clip = find_owned_object<AutomationClip> (
    *auto_track, auto_paste.result.at ("objects").at (0).get<std::string> ());
  ASSERT_NE (pasted_auto_clip, nullptr);
  EXPECT_DOUBLE_EQ (pasted_auto_clip->position ()->ticks (), 2400.0);
  EXPECT_EQ (
    auto_track->ArrangerObjectOwner<AutomationClip>::get_children_view ().size (),
    2u);

  // Single undo removes the pasted automation clip.
  host_->undo_stack_->undo ();
  EXPECT_EQ (
    auto_track->ArrangerObjectOwner<AutomationClip>::get_children_view ().size (),
    1u);
}

TEST_F (
  ClipboardOperationsTest,
  ArrangerPasteOnTimelineRefusesInvalidPayloadsAndRollsBackImports)
{
  auto * marker = host_->add_marker (Marker::MarkerType::Custom, 0.0);
  auto * audio_track = host_->add_audio_track ();
  auto * midi_track = host_->add_midi_track ();
  auto * audio_clip = host_->add_audio_clip (*audio_track, 960.0, 1000.0);
  auto   ts_ref = utils::create_object<TimeSignatureObject> (
    host_->registry_, host_->tempo_map_wrapper_);
  auto * ts = ts_ref.get_object_as<TimeSignatureObject> ();
  ts->position ()->setTicks (0.0);
  host_->arranger_parts_.tempo_object_manager ()
    .ArrangerObjectOwner<TimeSignatureObject>::add_object (ts_ref);

  // Empty clipboard -> InvalidState.
  auto report = host_->dispatch (
    {
      "arranger", "paste"
  },
    { { "ticks", 0.0 } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);

  // Tracks and plugins payloads -> InvalidState.
  clipboard_.set_payload (
    structure::project::ClipboardPayload::create (
      host_->registry_, structure::project::ClipboardPayload::Type::Tracks, {},
      QStringLiteral ("project-a")));
  report = host_->dispatch (
    {
      "arranger", "paste"
  },
    { { "ticks", 0.0 } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);

  clipboard_.set_payload (
    structure::project::ClipboardPayload::create (
      host_->registry_, structure::project::ClipboardPayload::Type::Plugins, {},
      QStringLiteral ("project-a")));
  report = host_->dispatch (
    {
      "arranger", "paste"
  },
    { { "ticks", 0.0 } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);

  // Arranger payload smuggling a track bucket -> InvalidState before import.
  {
    const auto base_payload = structure::project::ClipboardPayload::create (
      host_->registry_,
      structure::project::ClipboardPayload::Type::ArrangerObjects,
      { type_safe::get (marker->get_uuid ()) }, QStringLiteral ("project-a"));
    nlohmann::json j = base_payload;
    nlohmann::json track_json;
    host_->registry_.serialize_object_by_uuid (
      type_safe::get (midi_track->get_uuid ()), track_json);
    j["registry"][structure::project::ProjectRegistry::kTracksKey].push_back (
      std::move (track_json));
    clipboard_.set_payload (j.get<structure::project::ClipboardPayload> ());
    report = host_->dispatch (
      {
        "arranger", "paste"
    },
      { { "ticks", 0.0 } });
    EXPECT_TRUE (report.refused ());
    EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
  }

  // Duplicate root UUIDs are rejected both by the clipboard schema decoder and
  // by arranger.paste before import.
  {
    const auto before_dup = host_->arranger_object_count ();
    const auto base_payload = structure::project::ClipboardPayload::create (
      host_->registry_,
      structure::project::ClipboardPayload::Type::ArrangerObjects,
      { type_safe::get (marker->get_uuid ()) }, QStringLiteral ("project-a"));
    nlohmann::json j = base_payload;
    j["roots"].push_back (j["roots"].at (0));
    auto dup_payload = j.get<structure::project::ClipboardPayload> ();
    EXPECT_FALSE (
      structure::project::ClipboardPayload::decode_from_clipboard_text (
        dup_payload.encode_to_clipboard_text ())
        .has_value ());
    clipboard_.set_payload (std::move (dup_payload));
    report = host_->dispatch (
      {
        "arranger", "paste"
    },
      { { "ticks", kBarTicks } });
    EXPECT_TRUE (report.refused ());
    EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
    EXPECT_EQ (host_->arranger_object_count (), before_dup);
  }

  // Incompatible target track for audio clip -> Unsupported, no leaked imports.
  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (
        arranger_copy_operation (), std::vector<ArrangerObject *>{ audio_clip })
      .applied ());
  const auto before = host_->arranger_object_count ();
  report = host_->dispatch (
    {
      "arranger", "paste"
  },
    { { "ticks", 0.0 }, { "track", id_of (*midi_track) } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_EQ (host_->arranger_object_count (), before);

  // Off-bar time signature -> OutOfRange, imports rolled back.
  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (arranger_copy_operation (), std::vector<ArrangerObject *>{ ts })
      .applied ());
  report = host_->dispatch (
    {
      "arranger", "paste"
  },
    { { "ticks", 100.0 } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_EQ (host_->arranger_object_count (), before);

  // Lying anchor shifting before tick 0 -> OutOfRange, imports rolled back.
  {
    auto payload = structure::project::ClipboardPayload::create (
      host_->registry_,
      structure::project::ClipboardPayload::Type::ArrangerObjects,
      { type_safe::get (ts->get_uuid ()) }, QStringLiteral ("project-a"));
    nlohmann::json j = payload;
    j["metadata"]
     [structure::project::ClipboardPayload::kAnchorTicksMetadataKey] = 1000000.0;
    clipboard_.set_payload (j.get<structure::project::ClipboardPayload> ());
    report = host_->dispatch (
      {
        "arranger", "paste"
    },
      { { "ticks", kBarTicks } });
    EXPECT_TRUE (report.refused ());
    EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
    EXPECT_EQ (host_->arranger_object_count (), before);
  }

  // Surplus unreferenced entry in payload is swept on paste.
  {
    auto payload = structure::project::ClipboardPayload::create (
      host_->registry_,
      structure::project::ClipboardPayload::Type::ArrangerObjects,
      { type_safe::get (ts->get_uuid ()) }, QStringLiteral ("project-a"));
    nlohmann::json j = payload;
    nlohmann::json surplus_json;
    host_->registry_.serialize_object_by_uuid (
      type_safe::get (marker->get_uuid ()), surplus_json);
    j["registry"][structure::project::ProjectRegistry::kArrangerObjectsKey]
      .push_back (std::move (surplus_json));
    clipboard_.set_payload (j.get<structure::project::ClipboardPayload> ());
    report = host_->dispatch (
      {
        "arranger", "paste"
    },
      { { "ticks", kBarTicks } });
    ASSERT_TRUE (report.applied ()) << report.message;
    EXPECT_EQ (host_->arranger_object_count (), before + 1);
  }

  // Refused engine pause leaves nothing attached and sweeps imported objects.
  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (
        arranger_copy_operation (), std::vector<ArrangerObject *>{ marker, ts })
      .applied ());
  const auto before_pause_refusal = host_->arranger_object_count ();
  const int  undo_before = host_->undo_stack_->count ();
  host_->drop_push_requests_from_ = host_->engine_request_count_ + 1;
  report = host_->dispatch (
    {
      "arranger", "paste"
  },
    { { "ticks", kBarTicks } });
  EXPECT_TRUE (report.failed ());
  EXPECT_EQ (host_->undo_stack_->count (), undo_before);
  EXPECT_EQ (host_->arranger_object_count (), before_pause_refusal);
  host_->drop_push_requests_from_ = 0;

  // Unregistered track passed directly via C++ invoke -> InvalidState before
  // importing anything.
  structure::tracks::MidiTrack unregistered_track (
    structure::tracks::FinalTrackDependencies{
      host_->tempo_map_wrapper_,
      host_->registry_,
      {},
      host_->processing_registry_ });
  report = host_->dispatcher_->invoke (
    arranger_paste_operation (), dsp::TimelineTick{ units::ticks (kBarTicks) },
    std::optional<structure::tracks::Track *>{ &unregistered_track },
    std::optional<structure::tracks::AutomationTrack *>{});
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_EQ (host_->arranger_object_count (), before_pause_refusal);

  // Automation track belonging to an undoably deleted track (kept alive in the
  // registry by a reference, like an undo command) -> InvalidState;
  // automation track with no parameter -> Unsupported.
  auto *     deleted_track = host_->add_audio_track ();
  const auto deleted_track_ref =
    host_->track_collection_.track_ref_at_id (deleted_track->get_uuid ());
  auto * deleted_auto_track =
    deleted_track->automationTracklist ()->automation_tracks ().front ();
  host_->track_collection_.remove_track (deleted_track->get_uuid ());
  report = host_->dispatch (
    {
      "arranger", "paste"
  },
    { { "ticks", kBarTicks },
      { "automation_track", id_of (*deleted_auto_track) } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);

  auto empty_at_ref = utils::create_object<structure::tracks::AutomationTrack> (
    host_->registry_, host_->tempo_map_wrapper_, host_->registry_);
  auto * empty_auto_track =
    audio_track->automationTracklist ()->add_automation_track (empty_at_ref);
  ASSERT_EQ (empty_auto_track->parameter (), nullptr);
  report = host_->dispatch (
    {
      "arranger", "paste"
  },
    { { "ticks", kBarTicks },
      { "automation_track", id_of (*empty_auto_track) } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
}

TEST_F (
  ClipboardOperationsTest,
  ArrangerPasteCrossProjectFiltersPoolBoundAudioAndWarns)
{
  auto * marker = host_->add_marker (Marker::MarkerType::Custom, 0.0);
  auto * audio_track = host_->add_audio_track ();
  auto * audio_clip =
    host_->add_audio_clip (*audio_track, 1920.0, 1000.0, /*with_source=*/true);

  // Audio-only payload pasted into another project without the pool source is
  // refused because nothing pasteable remains.
  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (
        arranger_copy_operation (), std::vector<ArrangerObject *>{ audio_clip })
      .applied ());
  auto   target = make_other_project ();
  auto * target_audio_track = target->add_audio_track ();
  auto   report = target->dispatch (
    {
      "arranger", "paste"
  },
    { { "ticks", 3840.0 }, { "track", id_of (*target_audio_track) } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_EQ (target->undo_stack_->count (), 0);

  // Mixed marker + audio clip payload drops the audio clip, pastes the marker,
  // and includes a plain warning about the skipped audio clip.
  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (
        arranger_copy_operation (),
        std::vector<ArrangerObject *>{ marker, audio_clip })
      .applied ());
  report = target->dispatch (
    {
      "arranger", "paste"
  },
    { { "ticks", 3840.0 }, { "track", id_of (*target_audio_track) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (report.result.at ("objects").size (), 1u);
  ASSERT_TRUE (report.result.contains ("warnings"));
  ASSERT_EQ (report.result.at ("warnings").size (), 1u);
  EXPECT_EQ (
    report.result.at ("warnings").at (0).get<std::string> (),
    "1 audio clip was skipped because its audio file is not in this project");
  EXPECT_EQ (target->undo_stack_->count (), 1);
}

TEST_F (
  ClipboardOperationsTest,
  ClipPasteContentsPastesChildrenAndValidatesClipBoundsThroughContentWarp)
{
  auto * midi_track = host_->add_midi_track ();
  auto * midi_clip = host_->add_midi_clip (*midi_track, 1920.0, 4000.0);
  auto * note = host_->add_note (*midi_clip, 1000.0, 960.0);
  auto * audio_track = host_->add_audio_track ();
  auto * audio_clip =
    host_->add_audio_clip (*audio_track, 0.0, 2000.0, /*with_source=*/true);
  auto * chord_clip = [&] {
    auto ref = utils::create_object<ChordClip> (
      host_->registry_, host_->tempo_map_wrapper_, host_->registry_);
    auto * c = ref.get_object_as<ChordClip> ();
    c->position ()->setTicks (0.0);
    c->length ()->setTicks (4000.0);
    host_->singleton_tracks_.chordTrack ()
      ->ArrangerObjectOwner<ChordClip>::add_object (ref);
    return c;
  }();
  auto chord_ref = utils::create_object<ChordObject> (
    host_->registry_, host_->tempo_map_wrapper_);
  auto * chord = chord_ref.get_object_as<ChordObject> ();
  chord->position ()->setTicks (500.0);
  chord_clip->ArrangerObjectOwner<ChordObject>::add_object (chord_ref);

  // Copy note and paste into midi_clip at content tick 300.
  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (arranger_copy_operation (), std::vector<ArrangerObject *>{ note })
      .applied ());
  auto report = host_->dispatch (
    {
      "clip", "paste_contents"
  },
    { { "clip", id_of (*midi_clip) }, { "ticks", 300.0 } });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (report.result.at ("objects").size (), 1u);
  EXPECT_FALSE (report.result.contains ("warnings"));
  EXPECT_EQ (
    midi_clip->ArrangerObjectOwner<MidiNote>::get_children_view ().size (), 2u);
  const auto pasted_uuid = structure::arrangement::ArrangerObjectUuid (
    QUuid::fromString (
      utils::Utf8String::from_utf8_encoded_string (
        report.result.at ("objects").at (0).get<std::string> ())
        .to_qstring ()));
  const auto * pasted_note = [&] () -> const MidiNote * {
    for (
      const auto * candidate :
      midi_clip->ArrangerObjectOwner<MidiNote>::get_children_view ())
      {
        if (candidate->get_uuid () == pasted_uuid)
          return candidate;
      }
    return nullptr;
  }();
  ASSERT_NE (pasted_note, nullptr);
  EXPECT_DOUBLE_EQ (pasted_note->position ()->ticks (), 300.0);
  EXPECT_DOUBLE_EQ (pasted_note->length ()->ticks (), 960.0);

  // MIDI control event pastes into midi_clip; automation point pastes into
  // an automation clip.
  auto cc_ref = utils::create_object<MidiControlEvent> (
    host_->registry_, host_->tempo_map_wrapper_);
  auto * cc = cc_ref.get_object_as<MidiControlEvent> ();
  cc->position ()->setTicks (120.0);
  midi_clip->ArrangerObjectOwner<MidiControlEvent>::add_object (cc_ref);
  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (arranger_copy_operation (), std::vector<ArrangerObject *>{ cc })
      .applied ());
  report = host_->dispatch (
    {
      "clip", "paste_contents"
  },
    { { "clip", id_of (*midi_clip) }, { "ticks", 600.0 } });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (report.result.at ("objects").size (), 1u);
  const auto * pasted_cc = find_owned_object<MidiControlEvent> (
    *midi_clip, report.result.at ("objects").at (0).get<std::string> ());
  ASSERT_NE (pasted_cc, nullptr);
  EXPECT_DOUBLE_EQ (pasted_cc->position ()->ticks (), 600.0);

  auto * auto_track =
    audio_track->automationTracklist ()->automation_tracks ().front ();
  auto auto_clip_ref = utils::create_object<AutomationClip> (
    host_->registry_, host_->tempo_map_wrapper_, host_->registry_);
  auto * auto_clip = auto_clip_ref.get_object_as<AutomationClip> ();
  auto_clip->position ()->setTicks (0.0);
  auto_clip->length ()->setTicks (4000.0);
  auto_track->ArrangerObjectOwner<AutomationClip>::add_object (auto_clip_ref);
  auto ap_ref = utils::create_object<AutomationPoint> (
    host_->registry_, host_->tempo_map_wrapper_);
  auto * ap = ap_ref.get_object_as<AutomationPoint> ();
  ap->position ()->setTicks (240.0);
  auto_clip->ArrangerObjectOwner<AutomationPoint>::add_object (ap_ref);
  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (arranger_copy_operation (), std::vector<ArrangerObject *>{ ap })
      .applied ());
  report = host_->dispatch (
    {
      "clip", "paste_contents"
  },
    { { "clip", id_of (*auto_clip) }, { "ticks", 840.0 } });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (report.result.at ("objects").size (), 1u);
  const auto * pasted_ap = find_owned_object<AutomationPoint> (
    *auto_clip, report.result.at ("objects").at (0).get<std::string> ());
  ASSERT_NE (pasted_ap, nullptr);
  EXPECT_DOUBLE_EQ (pasted_ap->position ()->ticks (), 840.0);

  // Restore note on the clipboard for the refusal checks below.
  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (arranger_copy_operation (), std::vector<ArrangerObject *>{ note })
      .applied ());

  // Pasting MIDI note into chord_clip -> Unsupported, no leaked imports.
  const auto before = host_->arranger_object_count ();
  report = host_->dispatch (
    {
      "clip", "paste_contents"
  },
    { { "clip", id_of (*chord_clip) }, { "ticks", 0.0 } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_EQ (host_->arranger_object_count (), before);

  // AudioClip is refused by PasteableClipParam.
  report = host_->dispatch (
    {
      "clip", "paste_contents"
  },
    { { "clip", id_of (*audio_clip) }, { "ticks", 0.0 } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);

  // Lying anchor shifting note before content tick 0 -> OutOfRange, rolled back.
  {
    auto payload = structure::project::ClipboardPayload::create (
      host_->registry_,
      structure::project::ClipboardPayload::Type::ArrangerObjects,
      { type_safe::get (note->get_uuid ()) }, QStringLiteral ("project-a"));
    nlohmann::json j = payload;
    j["metadata"]
     [structure::project::ClipboardPayload::kAnchorTicksMetadataKey] = 4000.0;
    clipboard_.set_payload (j.get<structure::project::ClipboardPayload> ());
    report = host_->dispatch (
      {
        "clip", "paste_contents"
    },
      { { "clip", id_of (*midi_clip) }, { "ticks", 0.0 } });
    EXPECT_TRUE (report.refused ());
    EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
    EXPECT_EQ (host_->arranger_object_count (), before);
  }

  // Non-identity warp upper bound: source BPM 60 under 120 BPM (1 content tick
  // = 2 timeline ticks), so pasting at 0.6 * kMaxTicks exceeds kMaxTicks on the
  // timeline.
  midi_clip->set_source_bpm (units::bpm (60.0));
  midi_clip->timebaseProvider ()->setOverride (dsp::Timebase::Absolute);
  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (arranger_copy_operation (), std::vector<ArrangerObject *>{ note })
      .applied ());
  report = host_->dispatch (
    {
      "clip", "paste_contents"
  },
    { { "clip", id_of (*midi_clip) }, { "ticks", kMaxTicks * 0.6 } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_EQ (host_->arranger_object_count (), before);

  // Mixed note + chord payload pasted into midi_clip attaches note and sweeps
  // skipped chord object.
  {
    auto payload = structure::project::ClipboardPayload::create (
      host_->registry_,
      structure::project::ClipboardPayload::Type::ArrangerObjects,
      { type_safe::get (note->get_uuid ()), type_safe::get (chord->get_uuid ()) },
      QStringLiteral ("project-a"));
    nlohmann::json j = payload;
    j["metadata"]
     [structure::project::ClipboardPayload::kAnchorTicksMetadataKey] = 500.0;
    clipboard_.set_payload (j.get<structure::project::ClipboardPayload> ());
    const auto chords_before = host_->registry_.count_matching<ChordObject> ();
    report = host_->dispatch (
      {
        "clip", "paste_contents"
    },
      { { "clip", id_of (*midi_clip) }, { "ticks", 0.0 } });
    ASSERT_TRUE (report.applied ()) << report.message;
    EXPECT_EQ (report.result.at ("objects").size (), 1u);
    EXPECT_EQ (host_->registry_.count_matching<ChordObject> (), chords_before);
  }

  // Unowned (deleted) clip -> InvalidState.
  auto orphan_clip_ref = utils::create_object<MidiClip> (
    host_->registry_, host_->tempo_map_wrapper_, host_->registry_);
  auto * orphan_clip = orphan_clip_ref.get_object_as<MidiClip> ();
  report = host_->dispatch (
    {
      "clip", "paste_contents"
  },
    { { "clip", id_of (*orphan_clip) }, { "ticks", 0.0 } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
}

// ============================================================================
// Plugins
// ============================================================================

/** The arguments that name the plugins with the UUID strings @p uuids. */
nlohmann::json
plugin_uuids_arg (std::vector<std::string> uuids)
{
  return {
    { "plugins", std::move (uuids) }
  };
}

/**
 * The arguments of plugin.paste for the group @p group of @p track,
 * with @p extra arguments.
 */
nlohmann::json
plugin_target_args (
  const structure::tracks::Track &track,
  std::string                     group,
  nlohmann::json                  extra = nlohmann::json::object ())
{
  auto args = nlohmann::json{
    { "track", ClipboardProjectHost::uuid_of (track) },
    { "group", std::move (group)                     }
  };
  args.update (std::move (extra));
  return args;
}

/** The names @p texts, for a comparison with plugin_names_in(). */
std::vector<std::string>
plugin_names (std::initializer_list<const char *> texts)
{
  return texts | std::ranges::to<std::vector<std::string>> ();
}

/**
 * Adds the LADSPA plugin "Slow" to the catalog and, through
 * plugin.add, to the inserts of @p source, and returns the UUID string
 * of the plugin. The plugin is in its group when the call returns.
 */
std::string
add_slow_plugin_to (ClipboardProjectHost &host, structure::tracks::Track &source)
{
  host.plugin_factory_->add_ladspa_plugin ("Slow");
  const auto added = host.dispatch (
    {
      "plugin", "add"
  },
    nlohmann::json{
      { "descriptor",
        { { "protocol", "LADSPA" },
          { "unique_id", "9123" },
          { "path_or_id", "/plugins/Slow" } } },
      { "track", ClipboardProjectHost::uuid_of (source) } });
  EXPECT_TRUE (added.applied ()) << added.message;
  EXPECT_TRUE (added.job.has_value ());
  if (!added.job.has_value ())
    {
      return {};
    }
  host.plugin_factory_->finish_next ();
  EXPECT_TRUE (
    test_helpers::wait_for_job_end (host.environment_->jobs (), added.job->id));
  return added.result.at ("plugin").get<std::string> ();
}

// plugin.copy puts the plugins on the clipboard, and plugin.paste puts
// new plugins in the target group at the position given, in one undo
// step; the copied plugins stay where they are
TEST_F (ClipboardOperationsTest, PluginCopyAndPastePutNewPluginsInTheTargetGroup)
{
  auto &source = host_->add_audio_bus ();
  auto &target = host_->add_audio_bus ();
  const auto a = host_->add_effect ("a", ClipboardProjectHost::uuid_of (source));
  const auto b = host_->add_effect ("b", ClipboardProjectHost::uuid_of (source));
  const auto existing =
    host_->add_effect ("x", ClipboardProjectHost::uuid_of (target));
  (void) existing;
  const auto undo_count = host_->undo_stack_->count ();

  auto report =
    host_->dispatch ({ "plugin", "copy" }, plugin_uuids_arg ({ a, b }));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (clipboard_.has_plugins ());
  EXPECT_EQ (report.result.at ("plugins"), (nlohmann::json::array ({ a, b })));
  EXPECT_EQ (host_->undo_stack_->count (), undo_count);

  report = host_->dispatch (
    {
      "plugin", "paste"
  },
    plugin_target_args (target, "inserts", { { "index", 1 } }));
  ASSERT_TRUE (report.applied ()) << report.message;
  // a bundled plugin instantiates in the call, so there is no job
  EXPECT_FALSE (report.job.has_value ());
  const auto pasted = report.result.at ("plugins");
  ASSERT_EQ (pasted.size (), 2);
  EXPECT_NE (pasted[0].get<std::string> (), a);
  EXPECT_EQ (report.result.at ("track"), ClipboardProjectHost::uuid_of (target));
  EXPECT_EQ (report.result.at ("group"), "inserts");
  EXPECT_EQ (
    ClipboardProjectHost::plugin_names_in (*target.channel ()->inserts ()),
    plugin_names ({ "x", "a", "b" }));
  EXPECT_EQ (
    ClipboardProjectHost::plugin_names_in (*source.channel ()->inserts ()),
    plugin_names ({ "a", "b" }));
  EXPECT_EQ (
    report.command_texts,
    (std::vector<std::string>{ "Add Plugin", "Add Plugin" }));
  ASSERT_EQ (report.affected_objects.size (), 2);
  EXPECT_EQ (host_->undo_stack_->count (), undo_count + 1);

  // one undo removes the pasted plugins together, and one redo brings
  // them back
  ASSERT_TRUE (host_->dispatch ({ "history", "undo" }).applied ());
  EXPECT_EQ (target.channel ()->inserts ()->rowCount (), 1);
  ASSERT_TRUE (host_->dispatch ({ "history", "redo" }).applied ());
  EXPECT_EQ (target.channel ()->inserts ()->rowCount (), 3);
}

// plugin.cut builds the clipboard contents before it removes the
// plugins: a refused cut changes nothing, and an applied cut removes
// the plugins in one undo step that the clipboard survives
TEST_F (
  ClipboardOperationsTest,
  PluginCutRemovesThePluginsInOneStepAndKeepsThemOnTheClipboard)
{
  auto      &bus = host_->add_audio_bus ();
  const auto bus_uuid = ClipboardProjectHost::uuid_of (bus);
  const auto a = host_->add_effect ("a", bus_uuid);
  const auto b = host_->add_effect ("b", bus_uuid);
  const auto c = host_->add_effect ("c", bus_uuid);
  const auto undo_count = host_->undo_stack_->count ();

  // a plugin that does not exist refuses the cut
  auto report = host_->dispatch (
    { "plugin", "cut" },
    plugin_uuids_arg ({ a, "00000000-0000-0000-0000-000000000001" }));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_FALSE (clipboard_.has_plugins ());
  EXPECT_EQ (
    ClipboardProjectHost::plugin_names_in (*bus.channel ()->inserts ()),
    plugin_names ({ "a", "b", "c" }));

  report = host_->dispatch ({ "plugin", "cut" }, plugin_uuids_arg ({ a, c }));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.result.at ("plugins"), (nlohmann::json::array ({ a, c })));
  EXPECT_EQ (
    ClipboardProjectHost::plugin_names_in (*bus.channel ()->inserts ()),
    plugin_names ({ "b" }));
  EXPECT_EQ (
    report.command_texts, (std::vector<std::string>{ "Remove 2 Plugin(s)" }));
  EXPECT_EQ (host_->undo_stack_->count (), undo_count + 1);
  EXPECT_EQ (
    host_->undo_stack_->text (undo_count), QStringLiteral ("Cut 2 Plugins"));
  ASSERT_TRUE (clipboard_.has_plugins ());
  EXPECT_EQ (clipboard_.payload ()->roots ().size (), 2);

  // one undo brings the plugins back, and the clipboard keeps them
  ASSERT_TRUE (host_->dispatch ({ "history", "undo" }).applied ());
  EXPECT_EQ (
    ClipboardProjectHost::plugin_names_in (*bus.channel ()->inserts ()),
    plugin_names ({ "a", "b", "c" }));
  EXPECT_EQ (clipboard_.payload ()->roots ().size (), 2);
}

// plugin.paste refuses an empty clipboard, a clipboard without
// plugins, a plugin of another kind, a second instrument for a track
// and a plugin that is not installed; a refused paste changes nothing
TEST_F (ClipboardOperationsTest, PluginPasteRefusesWhatItCannotPaste)
{
  auto      &bus = host_->add_audio_bus ();
  const auto bus_uuid = ClipboardProjectHost::uuid_of (bus);
  // the instrument got a track of its own, which is the last track
  const auto instrument =
    host_->add_plugin ("Instrument", plugins::PluginCategory::Instrument);
  auto &instrument_track = *host_->track_collection_.tracks ().back ().get ();
  auto &other_instrument_track =
    host_->add_track (structure::tracks::Track::Type::Instrument);
  const auto gone = host_->add_effect ("Gone", bus_uuid);
  const auto undo_count = host_->undo_stack_->count ();
  const auto paste_into = [&] (const structure::tracks::Track &track) {
    return host_->dispatch (
      { "plugin", "paste" }, plugin_target_args (track, "inserts"));
  };
  const auto copy = [&] (const std::string &plugin) {
    return host_->dispatch ({ "plugin", "copy" }, plugin_uuids_arg ({ plugin }));
  };

  // an empty clipboard
  auto report = paste_into (bus);
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_NE (report.message.find ("empty"), std::string::npos);

  // a clipboard that holds arranger objects
  auto * marker = host_->add_marker (Marker::MarkerType::Custom, 960.0);
  ASSERT_TRUE (
    host_->dispatcher_
      ->invoke (
        arranger_copy_operation (), std::vector<ArrangerObject *>{ marker })
      .applied ());
  report = paste_into (bus);
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_NE (report.message.find ("does not hold plugins"), std::string::npos);

  // an instrument cannot join the inserts
  ASSERT_TRUE (copy (instrument).applied ());
  report = paste_into (bus);
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_NE (
    report.message.find ("cannot join the inserts group"), std::string::npos);

  // an instrument group holds one plugin
  report = host_->dispatch (
    { "plugin", "paste" }, plugin_target_args (instrument_track, "instrument"));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_NE (
    report.message.find ("an instrument group holds one plugin"),
    std::string::npos);
  report = host_->dispatch (
    { "plugin", "paste" },
    plugin_target_args (other_instrument_track, "instrument"));
  ASSERT_TRUE (report.applied ()) << report.message;

  // a plugin that is not installed any more
  ASSERT_TRUE (copy (gone).applied ());
  host_->plugin_catalog_.clear ();
  const auto plugin_count = host_->registry_.count_matching<plugins::Plugin> ();
  report = paste_into (bus);
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (report.message.find ("not installed"), std::string::npos);
  EXPECT_EQ (host_->registry_.count_matching<plugins::Plugin> (), plugin_count);

  EXPECT_EQ (bus.channel ()->inserts ()->rowCount (), 1);
  EXPECT_EQ (host_->undo_stack_->count (), undo_count + 1);
}

// plugin.duplicate puts the copies after the last of the plugins, in
// one undo step, and leaves the clipboard as it is
TEST_F (ClipboardOperationsTest, PluginDuplicatePutsTheCopiesAfterThePlugins)
{
  auto      &bus = host_->add_audio_bus ();
  auto      &other_bus = host_->add_audio_bus ();
  const auto a = host_->add_effect ("a", ClipboardProjectHost::uuid_of (bus));
  const auto b = host_->add_effect ("b", ClipboardProjectHost::uuid_of (bus));
  const auto copied =
    host_->add_effect ("Copied", ClipboardProjectHost::uuid_of (other_bus));
  ASSERT_TRUE (
    host_->dispatch ({ "plugin", "copy" }, plugin_uuids_arg ({ copied }))
      .applied ());
  const auto undo_count = host_->undo_stack_->count ();

  const auto report =
    host_->dispatch ({ "plugin", "duplicate" }, plugin_uuids_arg ({ a }));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_FALSE (report.job.has_value ());
  const auto copy_uuid = report.result.at ("plugins")[0].get<std::string> ();
  EXPECT_NE (copy_uuid, a);
  EXPECT_EQ (report.result.at ("track"), ClipboardProjectHost::uuid_of (bus));
  EXPECT_EQ (report.result.at ("group"), "inserts");
  EXPECT_EQ (
    ClipboardProjectHost::plugin_names_in (*bus.channel ()->inserts ()),
    plugin_names ({ "a", "a", "b" }));
  EXPECT_EQ (report.command_texts, (std::vector<std::string>{ "Add Plugin" }));
  EXPECT_EQ (host_->undo_stack_->count (), undo_count + 1);
  EXPECT_EQ (
    host_->undo_stack_->text (undo_count),
    QStringLiteral ("Duplicate 1 Plugins"));
  ASSERT_TRUE (host_->dispatch ({ "history", "undo" }).applied ());
  EXPECT_EQ (
    ClipboardProjectHost::plugin_names_in (*bus.channel ()->inserts ()),
    plugin_names ({ "a", "b" }));

  // the clipboard still holds the plugin copied before
  ASSERT_TRUE (clipboard_.payload ().has_value ());
  const auto clipboard_roots = clipboard_.payload ()->roots ();
  ASSERT_EQ (clipboard_roots.size (), 1);
  EXPECT_EQ (uuid_to_string (clipboard_roots.front ()), copied);
}

// plugin.duplicate of plugins that are in two groups is refused, and
// a modulator of a track is duplicated into the modulators of the track
TEST_F (ClipboardOperationsTest, PluginDuplicateOfTwoGroupsIsRefused)
{
  auto      &bus = host_->add_audio_bus ();
  const auto bus_uuid = ClipboardProjectHost::uuid_of (bus);
  const auto a = host_->add_effect ("a", bus_uuid);
  const auto modulator = host_->add_plugin (
    "Modulator", plugins::PluginCategory::Modulator, bus_uuid);
  const auto undo_count = host_->undo_stack_->count ();

  auto report = host_->dispatch (
    { "plugin", "duplicate" }, plugin_uuids_arg ({ a, modulator }));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (report.message.find ("one group"), std::string::npos);

  report = host_->dispatch (
    { "plugin", "duplicate" }, plugin_uuids_arg ({ modulator }));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.result.at ("group"), "modulators");
  EXPECT_EQ (bus.modulators ()->rowCount (), 2);
  EXPECT_EQ (host_->undo_stack_->count (), undo_count + 1);
}

// A pasted plugin that a JUCE format hosts is a job: the copy joins
// the target group when its instantiation ended, and the report of the
// job carries the edit
TEST_F (ClipboardOperationsTest, PluginPasteOfAPluginThatInstantiatesLaterIsAJob)
{
  auto      &source = host_->add_audio_bus ();
  auto      &target = host_->add_audio_bus ();
  const auto slow = add_slow_plugin_to (*host_, source);
  ASSERT_FALSE (slow.empty ());
  ASSERT_TRUE (
    host_->dispatch ({ "plugin", "copy" }, plugin_uuids_arg ({ slow }))
      .applied ());
  const auto undo_count = host_->undo_stack_->count ();

  const auto report = host_->dispatch (
    {
      "plugin", "paste"
  },
    plugin_target_args (target, "inserts", { { "index", 0 } }));
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  EXPECT_EQ (host_->plugin_factory_->pending_count (), 1u);
  EXPECT_EQ (target.channel ()->inserts ()->rowCount (), 0);
  const auto pasted_uuid = report.result.at ("plugins")[0].get<std::string> ();
  EXPECT_NE (pasted_uuid, slow);
  EXPECT_EQ (host_->undo_stack_->count (), undo_count);

  host_->plugin_factory_->finish_next ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (
      host_->environment_->jobs (), report.job->id));

  const auto job = host_->environment_->jobs ().find (report.job->id);
  ASSERT_TRUE (job.has_value ());
  EXPECT_EQ (job->state, JobState::Succeeded);
  const auto ended = host_->environment_->jobs ().report_of (report.job->id);
  ASSERT_TRUE (ended.has_value ());
  ASSERT_TRUE (ended->applied ()) << ended->message;
  EXPECT_EQ (
    ended->result.at ("plugins"), (nlohmann::json::array ({ pasted_uuid })));
  EXPECT_EQ (
    ended->result.at ("plugins"), (nlohmann::json::array ({ pasted_uuid })));
  EXPECT_EQ (ended->result.at ("track"), ClipboardProjectHost::uuid_of (target));
  EXPECT_EQ (ended->result.at ("group"), "inserts");
  EXPECT_EQ (ended->command_texts, (std::vector<std::string>{ "Add Plugin" }));
  EXPECT_EQ (host_->undo_stack_->count (), undo_count + 1);
  EXPECT_EQ (
    ClipboardProjectHost::plugin_names_in (*target.channel ()->inserts ()),
    plugin_names ({ "Slow" }));
}

// A pasted plugin that fails to instantiate fails the job with the
// error of the format; the import is swept, and the target and the
// history stay as they were
TEST_F (
  ClipboardOperationsTest,
  PluginPasteWhoseInstantiationFailsFailsTheJobAndSweepsTheImport)
{
  auto      &source = host_->add_audio_bus ();
  auto      &target = host_->add_audio_bus ();
  const auto slow = add_slow_plugin_to (*host_, source);
  ASSERT_FALSE (slow.empty ());
  ASSERT_TRUE (
    host_->dispatch ({ "plugin", "copy" }, plugin_uuids_arg ({ slow }))
      .applied ());
  const auto undo_count = host_->undo_stack_->count ();
  const auto plugin_count = host_->registry_.count_matching<plugins::Plugin> ();

  const auto report = host_->dispatch (
    { "plugin", "paste" }, plugin_target_args (target, "inserts"));
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  host_->plugin_factory_->fail_next ("the format could not load the plugin");
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (
      host_->environment_->jobs (), report.job->id));

  const auto job = host_->environment_->jobs ().find (report.job->id);
  ASSERT_TRUE (job.has_value ());
  EXPECT_EQ (job->state, JobState::Failed);
  EXPECT_EQ (
    job->error,
    "the plugin 'Slow' failed to instantiate: the format could not load "
    "the plugin");
  const auto ended = host_->environment_->jobs ().report_of (report.job->id);
  ASSERT_TRUE (ended.has_value ());
  EXPECT_TRUE (ended->failed ());
  EXPECT_TRUE (ended->command_texts.empty ());
  EXPECT_EQ (target.channel ()->inserts ()->rowCount (), 0);
  EXPECT_EQ (host_->undo_stack_->count (), undo_count);
  EXPECT_EQ (host_->registry_.count_matching<plugins::Plugin> (), plugin_count);
}

// The track of the target is removed while the pasted plugins
// instantiate: the job fails with a message that says so, and the
// import is swept
TEST_F (
  ClipboardOperationsTest,
  PluginPasteWhoseTrackIsRemovedWhileThePluginsInstantiateFailsTheJob)
{
  auto      &source = host_->add_audio_bus ();
  auto      &target = host_->add_audio_bus ();
  const auto slow = add_slow_plugin_to (*host_, source);
  ASSERT_FALSE (slow.empty ());
  ASSERT_TRUE (
    host_->dispatch ({ "plugin", "copy" }, plugin_uuids_arg ({ slow }))
      .applied ());
  const auto plugin_count = host_->registry_.count_matching<plugins::Plugin> ();

  const auto report = host_->dispatch (
    { "plugin", "paste" }, plugin_target_args (target, "inserts"));
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  host_->track_collection_.remove_track (target.get_uuid ());
  host_->plugin_factory_->finish_next ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (
      host_->environment_->jobs (), report.job->id));

  const auto job = host_->environment_->jobs ().find (report.job->id);
  ASSERT_TRUE (job.has_value ());
  EXPECT_EQ (job->state, JobState::Failed);
  EXPECT_EQ (
    job->error,
    "the track that was to hold the imported plugins was removed during "
    "the instantiation");
  EXPECT_EQ (host_->registry_.count_matching<plugins::Plugin> (), plugin_count);
}

// Track copy, paste, cut and duplicate use the clipboard and the project
// registry, report the affected track UUIDs, and undo as one step
TEST_F (ClipboardOperationsTest, TrackCopyPasteCutAndDuplicate)
{
  auto      &source = host_->add_audio_bus ();
  const auto source_id = ClipboardProjectHost::uuid_of (source);
  const auto undo_count = host_->undo_stack_->count ();
  const auto track_count = host_->track_collection_.track_count ();
  const auto tracks_arg = nlohmann::json{
    { "tracks", { source_id } }
  };

  const auto copied = host_->dispatch ({ "track", "copy" }, tracks_arg);
  ASSERT_TRUE (copied.applied ()) << copied.message;
  EXPECT_EQ (
    copied.result.at ("tracks"), (nlohmann::json::array ({ source_id })));
  EXPECT_EQ (host_->undo_stack_->count (), undo_count);

  const auto pasted =
    host_->dispatch ({ "track", "paste" }, nlohmann::json::object ());
  ASSERT_TRUE (pasted.applied ()) << pasted.message;
  ASSERT_FALSE (pasted.job.has_value ());
  ASSERT_EQ (pasted.result.at ("tracks").size (), 1u);
  const auto pasted_id = pasted.result.at ("tracks")[0].get<std::string> ();
  EXPECT_NE (pasted_id, source_id);
  EXPECT_EQ (host_->track_collection_.track_count (), track_count + 1);
  EXPECT_EQ (host_->undo_stack_->count (), undo_count + 1);

  host_->undo_stack_->undo ();
  EXPECT_EQ (host_->track_collection_.track_count (), track_count);
  host_->undo_stack_->redo ();
  EXPECT_EQ (host_->track_collection_.track_count (), track_count + 1);
  host_->undo_stack_->undo ();

  const auto duplicated = host_->dispatch ({ "track", "duplicate" }, tracks_arg);
  ASSERT_TRUE (duplicated.applied ()) << duplicated.message;
  ASSERT_FALSE (duplicated.job.has_value ());
  ASSERT_EQ (duplicated.result.at ("tracks").size (), 1u);
  EXPECT_EQ (host_->track_collection_.track_count (), track_count + 1);

  const auto cut = host_->dispatch ({ "track", "cut" }, tracks_arg);
  ASSERT_TRUE (cut.applied ()) << cut.message;
  EXPECT_FALSE (host_->track_collection_.contains (source.get_uuid ()));
  EXPECT_TRUE (clipboard_.has_tracks ());
  host_->undo_stack_->undo ();
  EXPECT_TRUE (host_->track_collection_.contains (source.get_uuid ()));
}

// Pasting a track whose copied plugin is still instantiating reports a
// job; the track joins the collection when the instantiation ends
TEST_F (ClipboardOperationsTest, TrackPasteWithALaterInstantiationIsAJob)
{
  auto      &source = host_->add_audio_bus ();
  const auto slow = add_slow_plugin_to (*host_, source);
  ASSERT_FALSE (slow.empty ());
  const auto tracks_arg = nlohmann::json{
    { "tracks", { ClipboardProjectHost::uuid_of (source) } }
  };
  ASSERT_TRUE (host_->dispatch ({ "track", "copy" }, tracks_arg).applied ());
  const auto track_count = host_->track_collection_.track_count ();
  const auto undo_count = host_->undo_stack_->count ();

  const auto report =
    host_->dispatch ({ "track", "paste" }, nlohmann::json::object ());
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  EXPECT_EQ (host_->plugin_factory_->pending_count (), 1u);
  EXPECT_EQ (host_->track_collection_.track_count (), track_count);
  EXPECT_EQ (host_->undo_stack_->count (), undo_count);

  host_->plugin_factory_->finish_next ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (
      host_->environment_->jobs (), report.job->id));
  const auto ended = host_->environment_->jobs ().report_of (report.job->id);
  ASSERT_TRUE (ended.has_value ());
  ASSERT_TRUE (ended->applied ()) << ended->message;
  ASSERT_EQ (ended->result.at ("tracks").size (), 1u);
  EXPECT_EQ (host_->track_collection_.track_count (), track_count + 1);
  EXPECT_EQ (host_->undo_stack_->count (), undo_count + 1);
  const auto pasted_uuid = QUuid::fromString (
    utils::Utf8String::from_utf8_encoded_string (
      ended->result.at ("tracks")[0].get<std::string> ())
      .to_qstring ());
  EXPECT_TRUE (host_->track_collection_.contains (
    structure::tracks::Track::Uuid (pasted_uuid)));
}

} // namespace

} // namespace zrythm::operations
