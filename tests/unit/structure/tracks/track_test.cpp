// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/fader.h"
#include "dsp/midi_event.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/timebase.h"
#include "plugins/plugin_descriptor.h"
#include "structure/tracks/folder_track.h"
#include "structure/tracks/marker_track.h"
#include "structure/tracks/midi_track.h"
#include "structure/tracks/track.h"
#include "utils/icloneable.h"
#include "utils/midi.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"

#include <QSignalSpy>

#include "helpers/graph_wiring.h"

#include "unit/dsp/graph_helpers.h"
#include "unit/structure/tracks/mock_track.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace zrythm::structure::tracks
{

class TrackTest : public ::testing::Test
{
protected:
  std::unique_ptr<MockTrack> createMockTrack (
    Track::Type              type,
    dsp::PortType            in_type = dsp::PortType::Audio,
    dsp::PortType            out_type = dsp::PortType::Audio,
    MockTrack::TrackFeatures features =
      MockTrack::TrackFeatures::Automation | MockTrack::TrackFeatures::Lanes
      | MockTrack::TrackFeatures::Modulators
      | MockTrack::TrackFeatures::Recording)
  {
    return mock_track_factory_.createMockTrack (
      type, in_type, out_type, features);
  }

  MockTrackFactory mock_track_factory_;
};

TEST_F (TrackTest, TrackTypeEnum)
{
  EXPECT_EQ (
    static_cast<int> (Track::Type::Instrument),
    static_cast<int> (Track::get_type_for_class<InstrumentTrack> ()));
  EXPECT_EQ (
    static_cast<int> (Track::Type::Audio),
    static_cast<int> (Track::get_type_for_class<AudioTrack> ()));
  EXPECT_EQ (
    static_cast<int> (Track::Type::Midi),
    static_cast<int> (Track::get_type_for_class<MidiTrack> ()));
  EXPECT_EQ (
    static_cast<int> (Track::Type::Chord),
    static_cast<int> (Track::get_type_for_class<ChordTrack> ()));
  EXPECT_EQ (
    static_cast<int> (Track::Type::Master),
    static_cast<int> (Track::get_type_for_class<MasterTrack> ()));
  EXPECT_EQ (
    static_cast<int> (Track::Type::Marker),
    static_cast<int> (Track::get_type_for_class<MarkerTrack> ()));
  EXPECT_EQ (
    static_cast<int> (Track::Type::Folder),
    static_cast<int> (Track::get_type_for_class<FolderTrack> ()));
  EXPECT_EQ (
    static_cast<int> (Track::Type::AudioBus),
    static_cast<int> (Track::get_type_for_class<AudioBusTrack> ()));
  EXPECT_EQ (
    static_cast<int> (Track::Type::MidiBus),
    static_cast<int> (Track::get_type_for_class<MidiBusTrack> ()));
  EXPECT_EQ (
    static_cast<int> (Track::Type::AudioGroup),
    static_cast<int> (Track::get_type_for_class<AudioGroupTrack> ()));
  EXPECT_EQ (
    static_cast<int> (Track::Type::MidiGroup),
    static_cast<int> (Track::get_type_for_class<MidiGroupTrack> ()));
}

// A track's plugin groups are its channel's groups followed by its
// modulator rack; groups the track does not own are omitted.
TEST_F (TrackTest, PluginGroupsCoverChannelGroupsAndModulatorRack)
{
  const auto with_modulators =
    MockTrack::TrackFeatures::Automation | MockTrack::TrackFeatures::Modulators;

  auto track = createMockTrack (
    Track::Type::Audio, dsp::PortType::Audio, dsp::PortType::Audio,
    with_modulators);
  const auto groups = track->plugin_groups ();
  ASSERT_EQ (groups.size (), 4u);
  EXPECT_EQ (groups[0], track->channel ()->midiFx ());
  EXPECT_EQ (groups[1], track->channel ()->instruments ());
  EXPECT_EQ (groups[2], track->channel ()->inserts ());
  EXPECT_EQ (groups[3], track->modulators ());

  auto without_modulators = createMockTrack (
    Track::Type::Audio, dsp::PortType::Audio, dsp::PortType::Audio,
    MockTrack::TrackFeatures::Automation);
  EXPECT_EQ (without_modulators->plugin_groups ().size (), 3u);

  auto channel_less = createMockTrack (
    Track::Type::Marker, dsp::PortType::Audio, dsp::PortType::CV,
    MockTrack::TrackFeatures::Automation);
  EXPECT_TRUE (channel_less->plugin_groups ().empty ());
}

// The track processor and the faders of the track (its channel, the three
// plugin groups of the channel and its modulators group each have one) are
// registered in the processing registry of the dependencies of the track
// and in no other registry, and the ports of the processor in the project
// registry. The processor is deleted with the track.
TEST_F (TrackTest, ProcessorsAreOwnedByTheProcessingRegistry)
{
  // The processing registry is declared first so that it is destroyed
  // after the registry of the ports: the track releases its reference on
  // its processor while the processing registry still exists
  utils::ObjectRegistry processing_registry;
  utils::ObjectRegistry project_registry;
  auto tempo_map = std::make_unique<dsp::TempoMap> (units::sample_rate (48000));
  dsp::TempoMapWrapper tempo_map_wrapper (*tempo_map);
  const auto           processor_uuid = [&] {
    auto         track = std::make_unique<MidiTrack> (FinalTrackDependencies{
      tempo_map_wrapper, project_registry, TrackRecordingCallback{},
      processing_registry });
    const auto * processor = track->get_track_processor ();
    const auto   uuid = processor->raw_uuid ();
    EXPECT_FALSE (utils::contains (project_registry, processor->get_uuid ()));
    EXPECT_EQ (processing_registry.ref_count (uuid), 1);
    for (const auto &port_id : processor->get_all_port_ids ())
      {
        EXPECT_TRUE (utils::contains (project_registry, port_id));
      }
    EXPECT_EQ (processing_registry.count_matching<dsp::Fader> (), 5u);
    EXPECT_EQ (project_registry.count_matching<dsp::Fader> (), 0u);
    return uuid;
  }();
  EXPECT_FALSE (processing_registry.contains (processor_uuid));
  EXPECT_EQ (processing_registry.count_matching<dsp::Fader> (), 0u);
}

// A clone of a track copies the processor and the automation tracklist
// only when the track has them. A marker track and a folder track have
// neither: their clones carry the state of the track under a new
// identity, and no processor and no automation tracklist
TEST_F (TrackTest, CloneOfATrackWithoutProcessorAndAutomationTracklist)
{
  utils::ObjectRegistry processing_registry;
  utils::ObjectRegistry project_registry;
  auto tempo_map = std::make_unique<dsp::TempoMap> (units::sample_rate (48000));
  dsp::TempoMapWrapper         tempo_map_wrapper (*tempo_map);
  const FinalTrackDependencies deps{
    tempo_map_wrapper, project_registry, TrackRecordingCallback{},
    processing_registry
  };

  MarkerTrack marker_track (deps);
  marker_track.setName ("Markers");
  marker_track.setComment ("the clone source");

  FolderTrack folder_track (deps);
  folder_track.setName ("Folder");

  // The sources have no processor and no automation tracklist
  ASSERT_EQ (marker_track.get_track_processor (), nullptr);
  ASSERT_EQ (marker_track.automationTracklist (), nullptr);
  ASSERT_EQ (folder_track.get_track_processor (), nullptr);
  ASSERT_EQ (folder_track.automationTracklist (), nullptr);

  const auto marker_clone = utils::clone_unique (
    marker_track, utils::ObjectCloneType::NewIdentity, deps);
  const auto folder_clone = utils::clone_unique (
    folder_track, utils::ObjectCloneType::NewIdentity, deps);

  // The clone of the marker track
  EXPECT_EQ (marker_clone->type (), Track::Type::Marker);
  EXPECT_EQ (marker_clone->name (), QString ("Markers"));
  EXPECT_EQ (marker_clone->comment (), QString ("the clone source"));
  EXPECT_NE (marker_clone->get_uuid (), marker_track.get_uuid ());
  EXPECT_EQ (marker_clone->get_track_processor (), nullptr);
  EXPECT_EQ (marker_clone->automationTracklist (), nullptr);

  // The clone of the folder track
  EXPECT_EQ (folder_clone->type (), Track::Type::Folder);
  EXPECT_EQ (folder_clone->name (), QString ("Folder"));
  EXPECT_NE (folder_clone->get_uuid (), folder_track.get_uuid ());
  EXPECT_EQ (folder_clone->get_track_processor (), nullptr);
  EXPECT_EQ (folder_clone->automationTracklist (), nullptr);
}

TEST_F (TrackTest, TrackTypeProperties)
{
  EXPECT_TRUE (Track::type_has_piano_roll (Track::Type::Instrument));
  EXPECT_TRUE (Track::type_has_piano_roll (Track::Type::Midi));
  EXPECT_FALSE (Track::type_has_piano_roll (Track::Type::Audio));
  EXPECT_FALSE (Track::type_has_piano_roll (Track::Type::Master));

  EXPECT_TRUE (Track::type_has_inputs (Track::Type::Instrument));
  EXPECT_TRUE (Track::type_has_inputs (Track::Type::Midi));
  EXPECT_TRUE (Track::type_has_inputs (Track::Type::Audio));
  EXPECT_FALSE (Track::type_has_inputs (Track::Type::Master));

  EXPECT_TRUE (Track::type_can_be_group_target (Track::Type::AudioGroup));
  EXPECT_TRUE (Track::type_can_be_group_target (Track::Type::MidiGroup));
  EXPECT_TRUE (Track::type_can_be_group_target (Track::Type::Instrument));
  EXPECT_TRUE (Track::type_can_be_group_target (Track::Type::Master));
  EXPECT_FALSE (Track::type_can_be_group_target (Track::Type::Audio));
}

TEST_F (TrackTest, TrackTypeCompatibility)
{
  EXPECT_TRUE (
    Track::type_can_have_clip_type (
      Track::Type::Audio, arrangement::ArrangerObject::Type::AudioClip));
  EXPECT_FALSE (
    Track::type_can_have_clip_type (
      Track::Type::Midi, arrangement::ArrangerObject::Type::AudioClip));
  EXPECT_TRUE (
    Track::type_can_have_clip_type (
      Track::Type::Midi, arrangement::ArrangerObject::Type::MidiClip));
  EXPECT_TRUE (
    Track::type_can_have_clip_type (
      Track::Type::Instrument, arrangement::ArrangerObject::Type::MidiClip));
  EXPECT_TRUE (
    Track::type_can_have_clip_type (
      Track::Type::Chord, arrangement::ArrangerObject::Type::ChordClip));
  EXPECT_TRUE (
    Track::type_can_have_clip_type (
      Track::Type::Audio, arrangement::ArrangerObject::Type::AutomationClip));

  EXPECT_TRUE (
    Track::type_is_compatible_for_moving (
      Track::Type::Midi, Track::Type::Instrument));
  EXPECT_TRUE (
    Track::type_is_compatible_for_moving (
      Track::Type::Instrument, Track::Type::Midi));
  EXPECT_TRUE (
    Track::type_is_compatible_for_moving (
      Track::Type::Audio, Track::Type::Audio));
  EXPECT_FALSE (
    Track::type_is_compatible_for_moving (Track::Type::Audio, Track::Type::Midi));
}

TEST_F (TrackTest, TrackCopyableAndDeletable)
{
  EXPECT_FALSE (Track::type_is_copyable (Track::Type::Master));
  EXPECT_FALSE (Track::type_is_deletable (Track::Type::Master));
  EXPECT_FALSE (Track::type_is_copyable (Track::Type::Chord));
  EXPECT_FALSE (Track::type_is_deletable (Track::Type::Chord));
  EXPECT_FALSE (Track::type_is_copyable (Track::Type::Marker));
  EXPECT_FALSE (Track::type_is_deletable (Track::Type::Marker));

  EXPECT_TRUE (Track::type_is_copyable (Track::Type::Audio));
  EXPECT_TRUE (Track::type_is_deletable (Track::Type::Audio));
  EXPECT_TRUE (Track::type_is_copyable (Track::Type::Instrument));
  EXPECT_TRUE (Track::type_is_deletable (Track::Type::Instrument));
  EXPECT_TRUE (Track::type_is_copyable (Track::Type::Midi));
  EXPECT_TRUE (Track::type_is_deletable (Track::Type::Midi));
  EXPECT_TRUE (Track::type_is_copyable (Track::Type::AudioGroup));
  EXPECT_TRUE (Track::type_is_deletable (Track::Type::AudioGroup));
  EXPECT_TRUE (Track::type_is_copyable (Track::Type::MidiGroup));
  EXPECT_TRUE (Track::type_is_deletable (Track::Type::MidiGroup));
}

TEST_F (TrackTest, QmlProperties)
{
  auto track = createMockTrack (Track::Type::Audio);

  // Name
  EXPECT_EQ (track->name (), QString ());
  track->setName ("Test Track");
  EXPECT_EQ (track->name (), QString ("Test Track"));

  // Color
  EXPECT_FALSE (track->useColor ());
  EXPECT_FALSE (track->color ().isValid ());
  track->setColor (QColor (255, 0, 0));
  EXPECT_EQ (track->color (), QColor (255, 0, 0));

  // Comment
  EXPECT_EQ (track->comment (), QString ());
  track->setComment ("Test comment");
  EXPECT_EQ (track->comment (), QString ("Test comment"));

  // Icon
  EXPECT_EQ (track->icon (), QString ());
  track->setIcon ("test-icon");
  EXPECT_EQ (track->icon (), QString ("test-icon"));

  // Visible
  EXPECT_TRUE (track->visible ());
  track->setVisible (false);
  EXPECT_FALSE (track->visible ());

  // Enabled
  EXPECT_TRUE (track->enabled ());
  track->setEnabled (false);
  EXPECT_FALSE (track->enabled ());

  // Height
  EXPECT_EQ (track->height (), Track::DEF_HEIGHT);
  track->setHeight (100.0);
  EXPECT_EQ (track->height (), 100.0);
}

TEST_F (TrackTest, NameAndEnabledStateReachTheProcessorAndTheChannel)
{
  auto       track = createMockTrack (Track::Type::Audio);
  auto *     processor = track->get_track_processor ();
  const auto fader = track->channel ()->fader ();

  // The name reaches the processor, its ports and the fader
  track->setName ("Test Track");
  EXPECT_EQ (processor->get_node_name (), u8"Test Track Processor");
  EXPECT_EQ (
    processor->get_stereo_in_port ().get_full_designation (),
    u8"Test Track/TP Stereo in");
  EXPECT_EQ (fader->get_node_name (), u8"Test Track Fader");

  // The enabled state reaches the processor
  EXPECT_TRUE (processor->enabled ());
  track->setEnabled (false);
  EXPECT_FALSE (processor->enabled ());
}

// The MIDI input settings of the piano roll reach the track processor
TEST_F (TrackTest, MidiInputSettingsReachTheProcessor)
{
  auto track = createMockTrack (
    Track::Type::Midi, dsp::PortType::Midi, dsp::PortType::Midi,
    MockTrack::TrackFeatures::PianoRoll | MockTrack::TrackFeatures::Lanes);
  auto * mixin = track->pianoRollTrackMixin ();
  ASSERT_NE (mixin, nullptr);
  auto * processor = track->get_track_processor ();

  dsp::graph_test::MockTransport transport;
  const auto time_nfo = dsp::graph::ProcessBlockInfo::from_position_and_nframes (
    units::samples (0), units::samples (256));
  processor->prepare_for_processing (
    mock_track_factory_.sample_rate_, units::samples (256));
  const auto graph = test_helpers::make_processor_graph (*processor);

  // Sends a note-on on channel 1 through the MIDI input and returns the
  // status byte of the first event at the MIDI output
  const auto status_byte_of_the_first_output_event = [&] () -> midi_byte_t {
    auto &midi_in = processor->get_midi_in_port ();
    midi_in.buffer_.clear ();
    const auto note_on =
      dsp::midi_event::make_note_on (0, 60, 100, units::samples (0u));
    midi_in.buffer_.push_back (note_on.time_, note_on.data ());
    processor->process_block (
      test_helpers::wiring_of (graph, *processor), time_nfo, transport,
      *mock_track_factory_.tempo_map_);
    const auto &midi_out = processor->get_midi_out_port ().buffer_;
    if (midi_out.size () != 1)
      {
        ADD_FAILURE ()
          << "Expected one event at the MIDI output, got " << midi_out.size ();
        return midi_byte_t{};
      }
    return midi_out.front ().data ()[0];
  };

  // The events at the MIDI input get the MIDI channel of the piano roll.
  // Channel 3 is the low nibble 2 of the status byte.
  const auto note_on_on_channel_3 =
    static_cast<midi_byte_t> (utils::midi::MIDI_CH1_NOTE_ON | 2);
  mixin->setMidiChannel (3);
  EXPECT_EQ (status_byte_of_the_first_output_event (), note_on_on_channel_3);

  // While the input passes through, the events keep their channel
  mixin->setPassthroughMidiInput (true);
  EXPECT_EQ (
    status_byte_of_the_first_output_event (),
    static_cast<midi_byte_t> (utils::midi::MIDI_CH1_NOTE_ON));
}

TEST_F (TrackTest, TrackComponents)
{
  auto track = createMockTrack (Track::Type::Instrument);

  // Channel
  EXPECT_NE (track->channel (), nullptr);

  // Automation tracklist
  EXPECT_NE (track->automationTracklist (), nullptr);

  // Modulators
  EXPECT_NE (track->modulators (), nullptr);

  // Lanes
  EXPECT_NE (track->lanes (), nullptr);
}

TEST_F (TrackTest, TrackHeightCalculations)
{
  auto track = createMockTrack (Track::Type::Audio);

  // Default height
  EXPECT_EQ (track->height (), Track::DEF_HEIGHT);
  EXPECT_EQ (track->fullVisibleHeight (), Track::DEF_HEIGHT);

  // Set height
  track->setHeight (100.0);
  EXPECT_EQ (track->height (), 100.0);
  EXPECT_EQ (track->fullVisibleHeight (), 100.0);

  // Minimum height
  track->setHeight (Track::MIN_HEIGHT - 1);
  EXPECT_EQ (track->height (), Track::MIN_HEIGHT);
}

TEST_F (TrackTest, TrackTypeSpecificBehavior)
{
  // Audio track
  {
    auto audio_track = createMockTrack (Track::Type::Audio);
    EXPECT_FALSE (audio_track->has_piano_roll ());
    EXPECT_TRUE (audio_track->is_audio ());
    EXPECT_FALSE (audio_track->is_midi ());
    EXPECT_FALSE (audio_track->is_instrument ());
  }

  // MIDI track
  {
    auto midi_track = createMockTrack (
      Track::Type::Midi, dsp::PortType::Midi, dsp::PortType::Midi);
    EXPECT_TRUE (midi_track->has_piano_roll ());
    EXPECT_FALSE (midi_track->is_audio ());
    EXPECT_TRUE (midi_track->is_midi ());
    EXPECT_FALSE (midi_track->is_instrument ());
  }

  // Instrument track
  {
    auto instrument_track = createMockTrack (
      Track::Type::Instrument, dsp::PortType::Midi, dsp::PortType::Audio);
    EXPECT_TRUE (instrument_track->has_piano_roll ());
    EXPECT_FALSE (instrument_track->is_audio ());
    EXPECT_FALSE (instrument_track->is_midi ());
    EXPECT_TRUE (instrument_track->is_instrument ());
  }

  // Master track
  {
    auto master_track = createMockTrack (Track::Type::Master);
    EXPECT_FALSE (master_track->has_piano_roll ());
    EXPECT_TRUE (master_track->is_master ());
    EXPECT_FALSE (master_track->is_deletable ());
    EXPECT_FALSE (master_track->is_copyable ());
  }
}

TEST_F (TrackTest, FullVisibleHeightChangesWhenLanesAdded)
{
  auto track = createMockTrack (Track::Type::Audio);
  ASSERT_NE (track->lanes (), nullptr);
  ASSERT_EQ (track->lanes ()->size (), 2);
  track->lanes ()->setLanesVisible (true);

  QSignalSpy spy (track.get (), &Track::fullVisibleHeightChanged);
  const auto initial_height = track->fullVisibleHeight ();

  track->lanes ()->addLane ();
  EXPECT_EQ (track->lanes ()->size (), 3);
  EXPECT_GE (spy.count (), 1);
  EXPECT_GT (track->fullVisibleHeight (), initial_height);
}

TEST_F (TrackTest, FullVisibleHeightChangesWhenLaneHeightChanges)
{
  auto track = createMockTrack (Track::Type::Audio);
  ASSERT_NE (track->lanes (), nullptr);
  track->lanes ()->setLanesVisible (true);

  QSignalSpy spy (track.get (), &Track::fullVisibleHeightChanged);
  const auto initial_height = track->fullVisibleHeight ();

  track->lanes ()->at (0)->setHeight (200.0);
  EXPECT_GE (spy.count (), 1);
  EXPECT_GT (track->fullVisibleHeight (), initial_height);
}

TEST_F (TrackTest, FullVisibleHeightChangesWhenLanesRemoved)
{
  auto track = createMockTrack (Track::Type::Audio);
  ASSERT_NE (track->lanes (), nullptr);
  track->lanes ()->setLanesVisible (true);
  track->lanes ()->addLane ();
  ASSERT_EQ (track->lanes ()->size (), 3);

  QSignalSpy spy (track.get (), &Track::fullVisibleHeightChanged);
  const auto height_before = track->fullVisibleHeight ();

  track->lanes ()->removeLane (2);
  EXPECT_EQ (track->lanes ()->size (), 2);
  EXPECT_GE (spy.count (), 1);
  EXPECT_LT (track->fullVisibleHeight (), height_before);
}

TEST_F (TrackTest, FullVisibleHeightChangesWhenLanesVisibilityToggles)
{
  auto track = createMockTrack (Track::Type::Audio);
  ASSERT_NE (track->lanes (), nullptr);

  QSignalSpy spy (track.get (), &Track::fullVisibleHeightChanged);

  track->lanes ()->setLanesVisible (true);
  EXPECT_GE (spy.count (), 1);

  const auto visible_height = track->fullVisibleHeight ();
  track->lanes ()->setLanesVisible (false);
  EXPECT_GE (spy.count (), 2);
  EXPECT_LT (track->fullVisibleHeight (), visible_height);
}

// A track hosts a plugin matching its signal flow: instruments only on
// instrument tracks, MIDI modifiers on channels with MIDI input, audio
// effects on channels with audio output, modulators on tracks with a rack
TEST_F (TrackTest, CanHostPluginByDescriptorCategory)
{
  const auto with_rack =
    MockTrack::TrackFeatures::Automation | MockTrack::TrackFeatures::Modulators;

  plugins::PluginDescriptor instrument_descriptor;
  instrument_descriptor.category_ = plugins::PluginCategory::Instrument;

  plugins::PluginDescriptor midi_fx_descriptor;
  midi_fx_descriptor.num_midi_outs_ = 1;

  plugins::PluginDescriptor modulator_descriptor;
  modulator_descriptor.num_cv_outs_ = 1;

  plugins::PluginDescriptor audio_fx_descriptor;
  audio_fx_descriptor.num_audio_ins_ = 2;
  audio_fx_descriptor.num_audio_outs_ = 2;

  // Instrument track: MIDI in, audio out, modulator rack - hosts every
  // category
  auto instrument_track = createMockTrack (
    Track::Type::Instrument, dsp::PortType::Midi, dsp::PortType::Audio,
    with_rack);
  EXPECT_TRUE (instrument_track->canHostPlugin (&instrument_descriptor));
  EXPECT_TRUE (instrument_track->canHostPlugin (&midi_fx_descriptor));
  EXPECT_TRUE (instrument_track->canHostPlugin (&audio_fx_descriptor));
  EXPECT_TRUE (instrument_track->canHostPlugin (&modulator_descriptor));
  EXPECT_FALSE (instrument_track->canHostPlugin (nullptr));

  // MIDI track: MIDI in and out - hosts MIDI modifiers and modulators only
  auto midi_track = createMockTrack (
    Track::Type::Midi, dsp::PortType::Midi, dsp::PortType::Midi, with_rack);
  EXPECT_FALSE (midi_track->canHostPlugin (&instrument_descriptor));
  EXPECT_TRUE (midi_track->canHostPlugin (&midi_fx_descriptor));
  EXPECT_FALSE (midi_track->canHostPlugin (&audio_fx_descriptor));
  EXPECT_TRUE (midi_track->canHostPlugin (&modulator_descriptor));

  // Audio track: audio in and out - hosts audio effects and modulators only
  auto audio_track = createMockTrack (
    Track::Type::Audio, dsp::PortType::Audio, dsp::PortType::Audio, with_rack);
  EXPECT_FALSE (audio_track->canHostPlugin (&instrument_descriptor));
  EXPECT_FALSE (audio_track->canHostPlugin (&midi_fx_descriptor));
  EXPECT_TRUE (audio_track->canHostPlugin (&audio_fx_descriptor));
  EXPECT_TRUE (audio_track->canHostPlugin (&modulator_descriptor));

  // Audio track without a modulator rack
  auto track_without_rack = createMockTrack (
    Track::Type::Audio, dsp::PortType::Audio, dsp::PortType::Audio,
    MockTrack::TrackFeatures::Automation);
  EXPECT_FALSE (track_without_rack->canHostPlugin (&modulator_descriptor));
  EXPECT_TRUE (track_without_rack->canHostPlugin (&audio_fx_descriptor));

  // Track without a channel or modulator rack hosts nothing
  auto marker_track = createMockTrack (
    Track::Type::Marker, dsp::PortType::Audio, dsp::PortType::CV,
    MockTrack::TrackFeatures::Automation);
  EXPECT_FALSE (marker_track->canHostPlugin (&instrument_descriptor));
  EXPECT_FALSE (marker_track->canHostPlugin (&midi_fx_descriptor));
  EXPECT_FALSE (marker_track->canHostPlugin (&audio_fx_descriptor));
  EXPECT_FALSE (marker_track->canHostPlugin (&modulator_descriptor));
}

TEST_F (TrackTest, TimebaseProviderDefaultsToMusical)
{
  auto track = createMockTrack (Track::Type::Midi);
  ASSERT_NE (track->timebaseProvider (), nullptr);
  EXPECT_EQ (
    track->timebaseProvider ()->effectiveTimebase (), dsp::Timebase::Musical);
}

TEST_F (TrackTest, TimebaseProviderEmitsOnSet)
{
  auto       track = createMockTrack (Track::Type::Midi);
  QSignalSpy spy (
    track->timebaseProvider (),
    &dsp::TimebaseProvider::effectiveTimebaseChanged);
  track->timebaseProvider ()->setOverride (dsp::Timebase::Absolute);
  EXPECT_EQ (spy.count (), 1);
  EXPECT_EQ (
    track->timebaseProvider ()->effectiveTimebase (), dsp::Timebase::Absolute);
}

} // namespace zrythm::structure::tracks
