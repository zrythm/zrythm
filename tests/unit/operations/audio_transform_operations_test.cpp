// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "dsp/audio_pool.h"
#include "dsp/file_audio_source.h"
#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/tick_types.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/audio_source_object.h"
#include "structure/project/port_connections_manager.h"
#include "structure/project/project_registry.h"
#include "structure/scenes/clip_slot.h"
#include "structure/scenes/scene.h"
#include "structure/tracks/channel_send_routing.h"
#include "structure/tracks/chord_track.h"
#include "structure/tracks/marker_track.h"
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
#include "utils/io_utils.h"
#include "utils/object_registry.h"
#include "utils/qt.h"
#include "utils/refusal.h"
#include "utils/registry_utils.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QObject>
#include <QSignalSpy>
#include <QString>

#include "helpers/arranger_object_parts.h"
#include "helpers/ramp_audio_source.h"
#include "helpers/scoped_qcoreapplication.h"

#include "operations/arranger_object_operations.h"
#include "operations/builtin_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include "operations_test_helpers.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

namespace
{

namespace AudioFunction = structure::arrangement::AudioFunction;
using structure::arrangement::ArrangerObjectOwner;
using structure::arrangement::AudioClip;
using structure::arrangement::AudioSourceObject;
using structure::arrangement::MidiClip;

class AudioTransformOperationsTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    app_ = std::make_unique<test_helpers::ScopedQCoreApplication> ();
    tempo_map_ = std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
    tempo_map_wrapper_ = std::make_unique<dsp::TempoMapWrapper> (*tempo_map_);
    composite_registry_ = std::make_unique<utils::CompositeObjectRegistry> (
      registry_, app_registry_);
    track_collection_ =
      std::make_unique<structure::tracks::TrackCollection> (registry_);
    track_routing_ =
      std::make_unique<structure::tracks::TrackRouting> (registry_);
    channel_send_routing_ = std::make_unique<
      structure::tracks::ChannelSendRouting> (*track_collection_);
    singleton_tracks_ = std::make_unique<structure::tracks::SingletonTracks> ();
    port_connections_manager_ =
      std::make_unique<structure::project::PortConnectionsManager> ();

    const structure::tracks::FinalTrackDependencies track_deps{
      *tempo_map_wrapper_, registry_, {}, processing_registry_
    };
    track_factory_ = std::make_unique<structure::tracks::TrackFactory> (
      [track_deps] () { return track_deps; });

    marker_track_ref_ =
      track_factory_->create_empty_track<structure::tracks::MarkerTrack> ();
    chord_track_ref_ =
      track_factory_->create_empty_track<structure::tracks::ChordTrack> ();
    singleton_tracks_->setMarkerTrack (
      marker_track_ref_->get_object_as<structure::tracks::MarkerTrack> ());
    singleton_tracks_->setChordTrack (
      chord_track_ref_->get_object_as<structure::tracks::ChordTrack> ());

    arranger_parts_ = std::make_unique<test_helpers::ArrangerObjectParts> (
      *tempo_map_wrapper_, registry_, *track_collection_);
    undo_stack_ = std::make_unique<undo::UndoStack> ([] (auto action, auto) {
      action ();
    });

    register_builtin_operations (operation_registry_);
    environment_ = std::make_unique<OperationEnvironment> (
      *composite_registry_, registry_, *undo_stack_, *track_collection_,
      *track_factory_, *track_routing_, *channel_send_routing_,
      *singleton_tracks_, *port_connections_manager_,
      arranger_parts_->arranger_object_factory (),
      arranger_parts_->tempo_object_manager (), *tempo_map_wrapper_,
      arranger_parts_->scenes ());
    dispatcher_ = std::make_unique<OperationDispatcher> (
      operation_registry_, *environment_);
  }

  void TearDown () override
  {
    dispatcher_.reset ();
    environment_.reset ();
    arranger_parts_.reset ();
    singleton_tracks_.reset ();
    channel_send_routing_.reset ();
    track_routing_.reset ();
    track_collection_.reset ();
    marker_track_ref_.reset ();
    chord_track_ref_.reset ();
    track_factory_.reset ();
    port_connections_manager_.reset ();
    undo_stack_.reset ();
    composite_registry_.reset ();
    tempo_map_wrapper_.reset ();
    tempo_map_.reset ();
    app_.reset ();
  }

  OperationReport dispatch (OperationId id, const nlohmann::json &params) const
  {
    const auto * op = operation_registry_.find (id);
    if (op == nullptr)
      {
        return {};
      }
    const auto revision =
      op->requires_expected_revision ()
        ? std::optional<std::uint64_t>{ undo_stack_->revision () }
        : std::nullopt;
    return dispatcher_->dispatch (
      id, params, DispatchOptions{ .expected_revision = revision });
  }

  structure::tracks::AudioTrack * add_audio_track ()
  {
    auto track_ref =
      track_factory_->create_empty_track<structure::tracks::AudioTrack> ();
    auto * track = track_ref.get_object_as<structure::tracks::AudioTrack> ();
    track_collection_->add_track (track_ref);
    track->lanes ()->create_missing_lanes (0);
    return track;
  }

  structure::tracks::MidiTrack * add_midi_track ()
  {
    auto track_ref =
      track_factory_->create_empty_track<structure::tracks::MidiTrack> ();
    auto * track = track_ref.get_object_as<structure::tracks::MidiTrack> ();
    track_collection_->add_track (track_ref);
    track->lanes ()->create_missing_lanes (0);
    return track;
  }

  structure::scenes::Scene * add_scene ()
  {
    auto scene = utils::make_qobject_unique<structure::scenes::Scene> (
      registry_, *track_collection_);
    auto * raw = scene.get ();
    arranger_parts_->scenes ().insert_scene (
      std::move (scene), arranger_parts_->scenes ().rowCount ());
    return raw;
  }

  AudioClip *
  add_audio_clip (structure::tracks::AudioTrack * track, int ramp_frames = 8)
  {
    auto * lane = track->lanes ()->getFirstLane ();
    EXPECT_TRUE (
      dispatcher_
        ->invoke (clip_add_audio_operation (), lane, at (0.0), std::nullopt)
        .applied ());
    auto * clip =
      lane->ArrangerObjectOwner<AudioClip>::get_children_view ().back ();
    if (ramp_frames > 0)
      {
        test_helpers::attach_ramp_source (
          registry_, *tempo_map_wrapper_, *clip, ramp_frames);
      }
    return clip;
  }

  std::unique_ptr<test_helpers::ScopedQCoreApplication> app_;
  std::unique_ptr<dsp::TempoMap>                        tempo_map_;
  std::unique_ptr<dsp::TempoMapWrapper>                 tempo_map_wrapper_;
  // Declared before registry_ so that it is destroyed after it: the tracks
  // of registry_ hold references on the processors in it
  utils::ObjectRegistry                                  processing_registry_;
  structure::project::ProjectRegistry                    registry_;
  utils::ObjectRegistry                                  app_registry_;
  std::unique_ptr<utils::CompositeObjectRegistry>        composite_registry_;
  std::unique_ptr<structure::tracks::TrackCollection>    track_collection_;
  std::unique_ptr<structure::tracks::TrackRouting>       track_routing_;
  std::unique_ptr<structure::tracks::ChannelSendRouting> channel_send_routing_;
  std::unique_ptr<structure::tracks::SingletonTracks>    singleton_tracks_;
  std::unique_ptr<structure::project::PortConnectionsManager>
                                                   port_connections_manager_;
  std::unique_ptr<structure::tracks::TrackFactory> track_factory_;
  std::optional<structure::tracks::TrackUuidReference> marker_track_ref_;
  std::optional<structure::tracks::TrackUuidReference> chord_track_ref_;
  std::unique_ptr<test_helpers::ArrangerObjectParts>   arranger_parts_;
  std::unique_ptr<undo::UndoStack>                     undo_stack_;
  OperationRegistry                                    operation_registry_;
  std::unique_ptr<OperationEnvironment>                environment_;
  std::unique_ptr<OperationDispatcher>                 dispatcher_;
};

// --- clip.add_audio_transform ---

TEST_F (
  AudioTransformOperationsTest,
  AddAudioTransformAppendsWholeClipInvertAndReturnsEntry)
{
  auto *     track = add_audio_track ();
  auto *     clip = add_audio_clip (track, 8);
  QSignalSpy rendered_spy (clip, &AudioClip::renderedAudioChanged);
  const int  undo_before = undo_stack_->count ();

  const auto report = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*clip) },
      { "transform", { { "kind", "invert_polarity" } } },
    });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (undo_stack_->count (), undo_before + 1);
  EXPECT_EQ (
    undo_stack_->text (undo_before), QStringLiteral ("Apply Invert Polarity"));
  EXPECT_EQ (rendered_spy.size (), 1);
  ASSERT_EQ (report.affected_objects.size (), 1u);
  EXPECT_EQ (report.affected_objects.front ().uuid, id_of (*clip));
  EXPECT_EQ (report.affected_objects.front ().kind, "audio_clip");

  const double expected_start = 0.0;
  const double expected_end = clip->source_length_ticks ().asDouble ();
  EXPECT_EQ (report.result.at ("index").get<int> (), 0);
  const auto &described = report.result.at ("entry");
  EXPECT_EQ (described.at ("kind").get<std::string> (), "invert_polarity");
  EXPECT_DOUBLE_EQ (described.at ("start_ticks").get<double> (), expected_start);
  EXPECT_DOUBLE_EQ (described.at ("end_ticks").get<double> (), expected_end);
  EXPECT_TRUE (described.at ("enabled").get<bool> ());

  // Rendered audio is inverted while pooled samples remain untouched.
  const auto window = AudioFunction::audio_clip_content_window (*clip);
  ASSERT_TRUE (window.has_value ());
  EXPECT_FLOAT_EQ (window->getSample (0, 3), -3.f);
  EXPECT_FLOAT_EQ (window->getSample (1, 7), -7.f);
  {
    auto &source =
      clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
        .front ()
        ->file_audio_source ();
    utils::audio::AudioBuffer samples (source.get_num_channels (), 8);
    const auto                read =
      source.read_span (units::samples (0), units::samples (8), samples);
    ASSERT_TRUE (read.has_value ()) << read.error ();
    EXPECT_FLOAT_EQ (samples.getSample (0, 3), 3.f);
  }

  undo_stack_->undo ();
  EXPECT_TRUE (clip->transform_entries ().empty ());
  undo_stack_->redo ();
  EXPECT_EQ (clip->transform_entries ().size (), 1u);
}

TEST_F (
  AudioTransformOperationsTest,
  AddAudioTransformFadeAndNormalizeFreezeOptionsAndGain)
{
  auto * track = add_audio_track ();
  auto * clip = add_audio_clip (track, 88200);

  const auto fade = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*clip) },
      { "transform",
        {
          { "kind", "fade_in" },
          { "curve_algorithm", "Exponent" },
          { "curviness", 0.25 },
        } },
      { "range", { { "start_ticks", 10.0 }, { "end_ticks", 20.0 } } },
    });
  ASSERT_TRUE (fade.applied ()) << fade.message;
  EXPECT_EQ (fade.result.at ("index").get<int> (), 0);
  EXPECT_EQ (fade.result.at ("entry").at ("kind"), "fade_in");
  EXPECT_DOUBLE_EQ (fade.result.at ("entry").at ("start_ticks"), 10.0);
  EXPECT_DOUBLE_EQ (fade.result.at ("entry").at ("end_ticks"), 20.0);
  EXPECT_EQ (fade.result.at ("entry").at ("curve_algorithm"), "Exponent");
  EXPECT_DOUBLE_EQ (fade.result.at ("entry").at ("curviness"), 0.25);

  // Fade without range applies across the clip's full audio source with
  // defaults.
  const auto whole_fade = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*clip) },
      { "transform", { { "kind", "fade_out" } } },
    });
  ASSERT_TRUE (whole_fade.applied ()) << whole_fade.message;
  EXPECT_EQ (whole_fade.result.at ("index").get<int> (), 1);
  EXPECT_EQ (whole_fade.result.at ("entry").at ("kind"), "fade_out");
  EXPECT_DOUBLE_EQ (
    whole_fade.result.at ("entry").at ("start_ticks").get<double> (), 0.0);
  EXPECT_DOUBLE_EQ (
    whole_fade.result.at ("entry").at ("end_ticks").get<double> (),
    clip->source_length_ticks ().asDouble ());
  EXPECT_EQ (
    whole_fade.result.at ("entry").at ("curve_algorithm"), "SuperEllipse");
  EXPECT_DOUBLE_EQ (
    whole_fade.result.at ("entry").at ("curviness").get<double> (), 0.5);

  // Peak normalize over an 8-frame ramp clip freezes gain = 1/7.
  auto *     small_clip = add_audio_clip (track, 8);
  const auto norm_peak = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*small_clip) },
      { "transform", { { "kind", "normalize_peak" } } },
    });
  ASSERT_TRUE (norm_peak.applied ()) << norm_peak.message;
  EXPECT_EQ (norm_peak.result.at ("index").get<int> (), 0);
  EXPECT_NEAR (
    norm_peak.result.at ("entry").at ("gain").get<double> (), 1.0 / 7.0, 1e-6);

  // RMS normalize on the same clip sees the already-normalized audio.
  const auto norm_rms = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*small_clip) },
      { "transform", { { "kind", "normalize_rms" } } },
    });
  ASSERT_TRUE (norm_rms.applied ()) << norm_rms.message;
  EXPECT_EQ (norm_rms.result.at ("index").get<int> (), 1);
  EXPECT_GT (norm_rms.result.at ("entry").at ("gain").get<double> (), 1.0);
}

TEST_F (
  AudioTransformOperationsTest,
  AddAudioTransformCoversFullSourceRegardlessOfBoundsOrLoop)
{
  auto * track = add_audio_track ();
  auto * clip = add_audio_clip (track, 2000);
  clip->position ()->setTicks (0.0);
  clip->length ()->setTicks (
    tempo_map_->samples_to_tick (units::samples (2000)).asDouble ());
  clip->clipStartPosition ()->setTicks (0.0);
  clip->loopStartPosition ()->setTicks (
    tempo_map_->samples_to_tick (units::samples (250)).asDouble ());
  clip->loopEndPosition ()->setTicks (
    tempo_map_->samples_to_tick (units::samples (750)).asDouble ());
  ASSERT_TRUE (clip->looped ());

  const auto report = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*clip) },
      { "transform", { { "kind", "normalize_peak" } } },
    });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_DOUBLE_EQ (
    report.result.at ("entry").at ("start_ticks").get<double> (), 0.0);
  EXPECT_DOUBLE_EQ (
    report.result.at ("entry").at ("end_ticks").get<double> (),
    clip->source_length_ticks ().asDouble ());
  EXPECT_NEAR (
    report.result.at ("entry").at ("gain").get<double> (), 1.0 / 1999.0, 1e-6);

  // Shortened clip still defaults to the full source length, and an explicit
  // range beyond clip length and loopEnd analyzes the source audio there.
  auto * shortened = add_audio_clip (track, 2000);
  shortened->setTrackBounds (false);
  shortened->position ()->setTicks (0.0);
  shortened->loopEndPosition ()->setTicks (
    tempo_map_->samples_to_tick (units::samples (750)).asDouble ());
  shortened->length ()->setTicks (
    tempo_map_->samples_to_tick (units::samples (500)).asDouble ());
  ASSERT_TRUE (shortened->looped ());

  const auto tail_norm = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*shortened) },
      { "transform", { { "kind", "normalize_peak" } } },
      { "range",
        {
          { "start_ticks",
            tempo_map_->samples_to_tick (units::samples (1000)).asDouble () },
          { "end_ticks",
            tempo_map_->samples_to_tick (units::samples (1500)).asDouble () },
        } },
    });
  ASSERT_TRUE (tail_norm.applied ()) << tail_norm.message;
  EXPECT_NEAR (
    tail_norm.result.at ("entry").at ("gain").get<double> (), 1.0 / 1499.0,
    1e-6);

  const auto shortened_report = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*shortened) },
      { "transform", { { "kind", "fade_out" } } },
    });
  ASSERT_TRUE (shortened_report.applied ()) << shortened_report.message;
  EXPECT_DOUBLE_EQ (
    shortened_report.result.at ("entry").at ("start_ticks").get<double> (), 0.0);
  EXPECT_DOUBLE_EQ (
    shortened_report.result.at ("entry").at ("end_ticks").get<double> (),
    shortened->source_length_ticks ().asDouble ());

  // Non-zero clipStart and loopStart still default to [0, source_length_ticks).
  auto * wrapped = add_audio_clip (track, 2000);
  wrapped->position ()->setTicks (0.0);
  wrapped->length ()->setTicks (
    tempo_map_->samples_to_tick (units::samples (2000)).asDouble ());
  wrapped->loopEndPosition ()->setTicks (
    tempo_map_->samples_to_tick (units::samples (750)).asDouble ());
  wrapped->loopStartPosition ()->setTicks (
    tempo_map_->samples_to_tick (units::samples (250)).asDouble ());
  wrapped->clipStartPosition ()->setTicks (
    tempo_map_->samples_to_tick (units::samples (500)).asDouble ());
  ASSERT_TRUE (wrapped->looped ());

  const auto wrapped_report = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*wrapped) },
      { "transform", { { "kind", "invert_polarity" } } },
    });
  ASSERT_TRUE (wrapped_report.applied ()) << wrapped_report.message;
  EXPECT_DOUBLE_EQ (
    wrapped_report.result.at ("entry").at ("start_ticks").get<double> (), 0.0);
  EXPECT_DOUBLE_EQ (
    wrapped_report.result.at ("entry").at ("end_ticks").get<double> (),
    wrapped->source_length_ticks ().asDouble ());
}

TEST_F (
  AudioTransformOperationsTest,
  AddAudioTransformRefusesInvalidClipAndTransformInputs)
{
  auto * track = add_audio_track ();
  auto * empty_clip = add_audio_clip (track, 0);
  auto * clip = add_audio_clip (track, 8);

  // Clip without an audio source is refused.
  const auto no_audio = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*empty_clip) },
      { "transform", { { "kind", "invert_polarity" } } },
    });
  EXPECT_TRUE (no_audio.refused ());
  EXPECT_EQ (no_audio.refusal_kind, utils::RefusalKind::InvalidState);

  // Detached audio clip is refused.
  auto detached_ref =
    utils::create_object<AudioClip> (registry_, *tempo_map_wrapper_, registry_);
  test_helpers::attach_ramp_source (
    registry_, *tempo_map_wrapper_, *detached_ref.get_object_as<AudioClip> (),
    8);
  const auto detached = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*detached_ref) },
      { "transform", { { "kind", "invert_polarity" } } },
    });
  EXPECT_TRUE (detached.refused ());
  EXPECT_EQ (detached.refusal_kind, utils::RefusalKind::InvalidState);

  // Range with only start_ticks is refused with MissingParameter.
  const auto half_range = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*clip) },
      { "transform", { { "kind", "reverse" } } },
      { "range", { { "start_ticks", 0.0 } } },
    });
  EXPECT_TRUE (half_range.refused ());
  EXPECT_EQ (half_range.refusal_kind, utils::RefusalKind::MissingParameter);

  // Reversed or empty range is refused with InvalidParameter.
  const auto empty_range = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*clip) },
      { "transform", { { "kind", "fade_in" } } },
      { "range", { { "start_ticks", 10.0 }, { "end_ticks", 10.0 } } },
    });
  EXPECT_TRUE (empty_range.refused ());
  EXPECT_EQ (empty_range.refusal_kind, utils::RefusalKind::InvalidParameter);
  const auto reversed_range = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*clip) },
      { "transform", { { "kind", "fade_in" } } },
      { "range", { { "start_ticks", 20.0 }, { "end_ticks", 10.0 } } },
    });
  EXPECT_TRUE (reversed_range.refused ());
  EXPECT_EQ (reversed_range.refusal_kind, utils::RefusalKind::InvalidParameter);

  // Range starting at or past the source length is refused with OutOfRange;
  // a range starting inside the source and overshooting end_ticks still applies.
  const double source_ticks = clip->sourceLengthTicks ();
  const auto   past_source = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*clip) },
      { "transform", { { "kind", "reverse" } } },
      { "range",
        { { "start_ticks", source_ticks },
          { "end_ticks", source_ticks + 10.0 } } },
    });
  EXPECT_TRUE (past_source.refused ());
  EXPECT_EQ (past_source.refusal_kind, utils::RefusalKind::OutOfRange);
  const auto partial_overshoot = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*clip) },
      { "transform", { { "kind", "reverse" } } },
      { "range",
        { { "start_ticks", 0.0 }, { "end_ticks", source_ticks + 10.0 } } },
    });
  EXPECT_TRUE (partial_overshoot.applied ()) << partial_overshoot.message;

  // Non-audio clip UUID is refused with NotFound.
  auto * midi_track = add_midi_track ();
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_add_midi_operation (), midi_track->lanes ()->getFirstLane (),
        at (0.0), units::ticks (960.0), std::nullopt, std::nullopt)
      .applied ());
  auto * midi_clip =
    midi_track->lanes ()
      ->getFirstLane ()
      ->ArrangerObjectOwner<MidiClip>::get_children_view ()
      .front ();
  const auto wrong_clip = dispatch (
    {
      "clip", "add_audio_transform"
  },
    {
      { "clip", id_of (*midi_clip) },
      { "transform", { { "kind", "invert_polarity" } } },
    });
  EXPECT_TRUE (wrong_clip.refused ());
  EXPECT_EQ (wrong_clip.refusal_kind, utils::RefusalKind::NotFound);
}

// --- clip.get transform_entries ---

TEST_F (
  AudioTransformOperationsTest,
  ClipGetIncludesOrderedTransformEntriesForAudioClipsOnly)
{
  auto * track = add_audio_track ();
  auto * clip = add_audio_clip (track, 8);

  const auto empty_get = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*clip) } });
  ASSERT_TRUE (empty_get.applied ()) << empty_get.message;
  ASSERT_TRUE (empty_get.result.at ("clip").contains ("transform_entries"));
  EXPECT_TRUE (empty_get.result.at ("clip").at ("transform_entries").empty ());

  ASSERT_TRUE (
    dispatch (
      {
        "clip", "add_audio_transform"
  },
      {
        { "clip", id_of (*clip) },
        { "transform", { { "kind", "normalize_peak" } } },
      })
      .applied ());
  ASSERT_TRUE (
    dispatch (
      {
        "clip", "add_audio_transform"
  },
      {
        { "clip", id_of (*clip) },
        { "transform",
          {
            { "kind", "fade_out" },
            { "curve_algorithm", "Vital" },
            { "curviness", -0.5 },
          } },
        { "range", { { "start_ticks", 0.1 }, { "end_ticks", 0.3 } } },
      })
      .applied ());
  ASSERT_TRUE (
    dispatch (
      {
        "clip", "set_audio_transform_enabled"
  },
      { { "clip", id_of (*clip) }, { "index", 1 }, { "enabled", false } })
      .applied ());

  const auto populated_get = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*clip) } });
  ASSERT_TRUE (populated_get.applied ());
  const auto &entries =
    populated_get.result.at ("clip").at ("transform_entries");
  ASSERT_EQ (entries.size (), 2u);
  EXPECT_EQ (entries.at (0).at ("kind"), "normalize_peak");
  EXPECT_TRUE (entries.at (0).at ("enabled").get<bool> ());
  EXPECT_NEAR (entries.at (0).at ("gain").get<double> (), 1.0 / 7.0, 1e-6);

  EXPECT_EQ (entries.at (1).at ("kind"), "fade_out");
  EXPECT_FALSE (entries.at (1).at ("enabled").get<bool> ());
  EXPECT_DOUBLE_EQ (entries.at (1).at ("start_ticks").get<double> (), 0.1);
  EXPECT_DOUBLE_EQ (entries.at (1).at ("end_ticks").get<double> (), 0.3);
  EXPECT_EQ (entries.at (1).at ("curve_algorithm"), "Vital");
  EXPECT_DOUBLE_EQ (entries.at (1).at ("curviness").get<double> (), -0.5);

  // Non-audio clips do not carry transform_entries.
  auto * midi_track = add_midi_track ();
  ASSERT_TRUE (
    dispatcher_
      ->invoke (
        clip_add_midi_operation (), midi_track->lanes ()->getFirstLane (),
        at (0.0), units::ticks (960.0), std::nullopt, std::nullopt)
      .applied ());
  auto * midi_clip =
    midi_track->lanes ()
      ->getFirstLane ()
      ->ArrangerObjectOwner<MidiClip>::get_children_view ()
      .front ();
  const auto midi_get = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*midi_clip) } });
  ASSERT_TRUE (midi_get.applied ());
  EXPECT_FALSE (midi_get.result.at ("clip").contains ("transform_entries"));
}

// --- clip.move_audio_transform / remove / set_enabled ---

TEST_F (
  AudioTransformOperationsTest,
  MoveRemoveAndToggleAudioTransformsSupportUndoAndRefuseOutOfRange)
{
  auto * track = add_audio_track ();
  auto * clip = add_audio_clip (track, 8);

  // Moving or removing on an empty stack is refused with OutOfRange.
  const auto empty_move = dispatch (
    {
      "clip", "move_audio_transform"
  },
    { { "clip", id_of (*clip) }, { "from_index", 0 }, { "to_index", 0 } });
  EXPECT_TRUE (empty_move.refused ());
  EXPECT_EQ (empty_move.refusal_kind, utils::RefusalKind::OutOfRange);
  const auto empty_remove = dispatch (
    {
      "clip", "remove_audio_transform"
  },
    { { "clip", id_of (*clip) }, { "index", 0 } });
  EXPECT_TRUE (empty_remove.refused ());
  EXPECT_EQ (empty_remove.refusal_kind, utils::RefusalKind::OutOfRange);

  ASSERT_TRUE (
    dispatch (
      {
        "clip", "add_audio_transform"
  },
      {
        { "clip", id_of (*clip) },
        { "transform", { { "kind", "invert_polarity" } } },
      })
      .applied ());
  ASSERT_TRUE (
    dispatch (
      {
        "clip", "add_audio_transform"
  },
      {
        { "clip", id_of (*clip) },
        { "transform", { { "kind", "reverse" } } },
      })
      .applied ());

  const int undo_after_adds = undo_stack_->count ();

  // Move to the same index is a valid no-op.
  const auto same_move = dispatch (
    {
      "clip", "move_audio_transform"
  },
    { { "clip", id_of (*clip) }, { "from_index", 0 }, { "to_index", 0 } });
  ASSERT_TRUE (same_move.applied ());
  EXPECT_EQ (undo_stack_->count (), undo_after_adds);
  EXPECT_TRUE (same_move.affected_objects.empty ());

  // Reorder 0 -> 1.
  const auto move = dispatch (
    {
      "clip", "move_audio_transform"
  },
    { { "clip", id_of (*clip) }, { "from_index", 0 }, { "to_index", 1 } });
  ASSERT_TRUE (move.applied ()) << move.message;
  EXPECT_EQ (undo_stack_->count (), undo_after_adds + 1);
  EXPECT_EQ (
    undo_stack_->text (undo_after_adds),
    QStringLiteral ("Reorder Transform Entries"));
  EXPECT_EQ (
    clip->transform_entries ().front ().kindId (), QStringLiteral ("reverse"));
  EXPECT_EQ (move.affected_objects.size (), 1u);

  // Out-of-range move index is refused.
  const auto bad_move = dispatch (
    {
      "clip", "move_audio_transform"
  },
    { { "clip", id_of (*clip) }, { "from_index", 0 }, { "to_index", 2 } });
  EXPECT_TRUE (bad_move.refused ());
  EXPECT_EQ (bad_move.refusal_kind, utils::RefusalKind::OutOfRange);

  // Bypass entry 0.
  const auto bypass = dispatch (
    {
      "clip", "set_audio_transform_enabled"
  },
    { { "clip", id_of (*clip) }, { "index", 0 }, { "enabled", false } });
  ASSERT_TRUE (bypass.applied ()) << bypass.message;
  EXPECT_FALSE (clip->transform_entries ().front ().is_enabled ());
  EXPECT_EQ (
    undo_stack_->text (undo_after_adds + 1), QStringLiteral ("Bypass Reverse"));

  // Setting the same enabled state again is a no-op.
  const int  undo_after_bypass = undo_stack_->count ();
  const auto noop_bypass = dispatch (
    {
      "clip", "set_audio_transform_enabled"
  },
    { { "clip", id_of (*clip) }, { "index", 0 }, { "enabled", false } });
  ASSERT_TRUE (noop_bypass.applied ());
  EXPECT_EQ (undo_stack_->count (), undo_after_bypass);
  EXPECT_TRUE (noop_bypass.affected_objects.empty ());

  // Re-enable entry 0.
  const auto enable = dispatch (
    {
      "clip", "set_audio_transform_enabled"
  },
    { { "clip", id_of (*clip) }, { "index", 0 }, { "enabled", true } });
  ASSERT_TRUE (enable.applied ());
  EXPECT_TRUE (clip->transform_entries ().front ().is_enabled ());
  EXPECT_EQ (
    undo_stack_->text (undo_after_bypass), QStringLiteral ("Enable Reverse"));

  // Remove entry 0.
  const auto remove = dispatch (
    {
      "clip", "remove_audio_transform"
  },
    { { "clip", id_of (*clip) }, { "index", 0 } });
  ASSERT_TRUE (remove.applied ()) << remove.message;
  ASSERT_EQ (clip->transform_entries ().size (), 1u);
  EXPECT_EQ (
    clip->transform_entries ().front ().kindId (),
    QStringLiteral ("invert-polarity"));
  EXPECT_EQ (
    undo_stack_->text (undo_after_bypass + 1),
    QStringLiteral ("Remove Reverse"));

  // Out-of-range remove and toggle are refused.
  const auto bad_remove = dispatch (
    {
      "clip", "remove_audio_transform"
  },
    { { "clip", id_of (*clip) }, { "index", 1 } });
  EXPECT_TRUE (bad_remove.refused ());
  EXPECT_EQ (bad_remove.refusal_kind, utils::RefusalKind::OutOfRange);

  const auto bad_toggle = dispatch (
    {
      "clip", "set_audio_transform_enabled"
  },
    { { "clip", id_of (*clip) }, { "index", 1 }, { "enabled", false } });
  EXPECT_TRUE (bad_toggle.refused ());
  EXPECT_EQ (bad_toggle.refusal_kind, utils::RefusalKind::OutOfRange);

  // Undo restores removal, toggle, and move.
  undo_stack_->undo ();
  ASSERT_EQ (clip->transform_entries ().size (), 2u);
  undo_stack_->undo ();
  EXPECT_FALSE (clip->transform_entries ().front ().is_enabled ());
  undo_stack_->undo ();
  EXPECT_TRUE (clip->transform_entries ().front ().is_enabled ());
  undo_stack_->undo ();
  EXPECT_EQ (
    clip->transform_entries ().front ().kindId (),
    QStringLiteral ("invert-polarity"));

  // Reorder backwards 1 -> 0 and verify undo restores the previous order.
  const auto move_back = dispatch (
    {
      "clip", "move_audio_transform"
  },
    { { "clip", id_of (*clip) }, { "from_index", 1 }, { "to_index", 0 } });
  ASSERT_TRUE (move_back.applied ()) << move_back.message;
  EXPECT_EQ (
    clip->transform_entries ().front ().kindId (), QStringLiteral ("reverse"));
  undo_stack_->undo ();
  EXPECT_EQ (
    clip->transform_entries ().front ().kindId (),
    QStringLiteral ("invert-polarity"));
}

// --- clip.bake_audio ---

TEST_F (
  AudioTransformOperationsTest,
  BakeAudioMaterializesTransformsOnTimelineAndClipSlotClips)
{
  auto       temp_dir = utils::io::make_tmp_dir ();
  const auto pool_dir =
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "pool";
  dsp::AudioPool pool (
    registry_, [pool_dir] () { return pool_dir; },
    [] () { return units::sample_rate (44100); });

  auto * track = add_audio_track ();
  auto * clip = add_audio_clip (track, 8);
  clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
    .front ()
    ->file_audio_source ()
    .set_store (pool.get_block_store ());
  const auto original_source_id =
    clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
      .front ()
      ->audio_source_ref ()
      .id ();

  // Baking without entries is refused.
  const auto no_entries = dispatch (
    {
      "clip", "bake_audio"
  },
    { { "clip", id_of (*clip) } });
  EXPECT_TRUE (no_entries.refused ());
  EXPECT_EQ (no_entries.refusal_kind, utils::RefusalKind::InvalidState);

  // Baking a zero-frame clip is refused with InvalidState.
  auto *     empty_clip = add_audio_clip (track, 0);
  const auto bake_empty = dispatch (
    {
      "clip", "bake_audio"
  },
    { { "clip", id_of (*empty_clip) } });
  EXPECT_TRUE (bake_empty.refused ());
  EXPECT_EQ (bake_empty.refusal_kind, utils::RefusalKind::InvalidState);

  ASSERT_TRUE (
    dispatch (
      {
        "clip", "add_audio_transform"
  },
      {
        { "clip", id_of (*clip) },
        { "transform", { { "kind", "invert_polarity" } } },
      })
      .applied ());

  // Baking when all entries are bypassed is refused.
  ASSERT_TRUE (
    dispatch (
      {
        "clip", "set_audio_transform_enabled"
  },
      { { "clip", id_of (*clip) }, { "index", 0 }, { "enabled", false } })
      .applied ());
  const auto all_bypassed = dispatch (
    {
      "clip", "bake_audio"
  },
    { { "clip", id_of (*clip) } });
  EXPECT_TRUE (all_bypassed.refused ());
  EXPECT_EQ (all_bypassed.refusal_kind, utils::RefusalKind::InvalidState);

  ASSERT_TRUE (
    dispatch (
      {
        "clip", "set_audio_transform_enabled"
  },
      { { "clip", id_of (*clip) }, { "index", 0 }, { "enabled", true } })
      .applied ());

  const int  undo_before_bake = undo_stack_->count ();
  const auto baked = dispatch (
    {
      "clip", "bake_audio"
  },
    { { "clip", id_of (*clip) } });
  ASSERT_TRUE (baked.applied ()) << baked.message;
  EXPECT_EQ (undo_stack_->count (), undo_before_bake + 1);
  EXPECT_EQ (
    undo_stack_->text (undo_before_bake),
    QStringLiteral ("Bake Transform Entries"));
  ASSERT_EQ (baked.affected_objects.size (), 1u);
  EXPECT_EQ (baked.affected_objects.front ().uuid, id_of (*clip));
  EXPECT_TRUE (clip->transform_entries ().empty ());
  EXPECT_NE (
    clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
      .front ()
      ->audio_source_ref ()
      .id (),
    original_source_id);

  auto &new_source =
    clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  utils::audio::AudioBuffer rendered (2, 8);
  const auto                read =
    new_source.read_span (units::samples (0), units::samples (8), rendered);
  ASSERT_TRUE (read.has_value ()) << read.error ();
  EXPECT_FLOAT_EQ (rendered.getSample (0, 3), -3.f);

  undo_stack_->undo ();
  EXPECT_EQ (
    clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
      .front ()
      ->audio_source_ref ()
      .id (),
    original_source_id);
  ASSERT_EQ (clip->transform_entries ().size (), 1u);

  // Audio transforms and baking also work on clip-slot audio clips.
  auto * scene = add_scene ();
  auto * slot = scene->clipSlots ()->clipSlotForTrack (track);
  ASSERT_NE (slot, nullptr);
  ASSERT_TRUE (
    dispatcher_
      ->invoke (clip_add_audio_operation (), slot, std::nullopt, std::nullopt)
      .applied ());
  auto * slot_clip = qobject_cast<AudioClip *> (slot->clip ());
  ASSERT_NE (slot_clip, nullptr);
  test_helpers::attach_ramp_source (
    registry_, *tempo_map_wrapper_, *slot_clip, 8);
  slot_clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
    .front ()
    ->file_audio_source ()
    .set_store (pool.get_block_store ());

  ASSERT_TRUE (
    dispatch (
      {
        "clip", "add_audio_transform"
  },
      {
        { "clip", id_of (*slot_clip) },
        { "transform", { { "kind", "invert_polarity" } } },
      })
      .applied ());
  const auto slot_bake = dispatch (
    {
      "clip", "bake_audio"
  },
    { { "clip", id_of (*slot_clip) } });
  ASSERT_TRUE (slot_bake.applied ()) << slot_bake.message;
  EXPECT_TRUE (slot_clip->transform_entries ().empty ());
}

TEST_F (
  AudioTransformOperationsTest,
  BakeAudioReturnsErrorReportWhenPoolWriteFails)
{
  auto       temp_dir = utils::io::make_tmp_dir ();
  const auto blocking_file =
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "not_a_dir";
  utils::io::set_file_contents (blocking_file, "x", 1);
  const auto     invalid_pool_dir = blocking_file / "pool";
  dsp::AudioPool pool (
    registry_, [invalid_pool_dir] () { return invalid_pool_dir; },
    [] () { return units::sample_rate (44100); });

  auto * track = add_audio_track ();
  auto * clip = add_audio_clip (track, 8);
  clip->ArrangerObjectOwner<AudioSourceObject>::get_children_view ()
    .front ()
    ->file_audio_source ()
    .set_store (pool.get_block_store ());
  ASSERT_TRUE (
    dispatch (
      {
        "clip", "add_audio_transform"
  },
      {
        { "clip", id_of (*clip) },
        { "transform", { { "kind", "invert_polarity" } } },
      })
      .applied ());

  const int  undo_before = undo_stack_->count ();
  const auto failed = dispatch (
    {
      "clip", "bake_audio"
  },
    { { "clip", id_of (*clip) } });
  EXPECT_TRUE (failed.failed ());
  EXPECT_EQ (failed.status, OperationStatus::Error);
  EXPECT_FALSE (failed.message.empty ());
  EXPECT_EQ (undo_stack_->count (), undo_before);
  EXPECT_EQ (clip->transform_entries ().size (), 1u);
}

} // namespace

} // namespace zrythm::operations
