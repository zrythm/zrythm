// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <string_view>

#include "structure/tracks/channel.h"
#include "structure/tracks/track_factory.h"
#include "utils/enum_utils.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"

#include "unit/dsp/graph_helpers.h"
#include <gtest/gtest.h>

namespace zrythm::structure::tracks
{

class TrackFactoryTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    // Create track registry
    registry_ = std::make_unique<utils::ObjectRegistry> ();

    // Create test dependencies
    tempo_map = std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
    tempo_map_wrapper = std::make_unique<dsp::TempoMapWrapper> (*tempo_map);
    transport_ = std::make_unique<dsp::graph_test::MockTransport> ();

    // Create factory dependencies
    FinalTrackDependencies deps{
      *tempo_map_wrapper,
      *registry_,
      {},
      *registry_,
    };

    // Create factory
    factory = std::make_unique<TrackFactory> (
      [deps] () -> FinalTrackDependencies { return deps; });
  }

  /**
   * @brief Clones a track with piano roll settings that differ from the
   * defaults and checks that the clone has them.
   */
  template <typename TrackT>
  void expect_clone_to_have_the_piano_roll_settings ()
  {
    auto   track_ref = factory->create_empty_track<TrackT> ();
    auto * track = track_ref.template get_object_as<TrackT> ();
    ASSERT_NE (track, nullptr);
    auto * mixin = track->pianoRollTrackMixin ();
    ASSERT_NE (mixin, nullptr);
    mixin->setDrumMode (true);
    mixin->setMidiChannel (7);
    mixin->setPassthroughMidiInput (true);

    auto   clone_ref = factory->clone_new_object_identity (*track);
    auto * clone = clone_ref.template get_object_as<TrackT> ();
    ASSERT_NE (clone, nullptr);
    EXPECT_NE (clone->get_uuid (), track->get_uuid ());
    const auto * clone_mixin = clone->pianoRollTrackMixin ();
    ASSERT_NE (clone_mixin, nullptr);
    EXPECT_TRUE (clone_mixin->drumMode ());
    EXPECT_EQ (clone_mixin->midiChannel (), 7);
    EXPECT_TRUE (clone_mixin->passthroughMidiInput ());
  }

  std::unique_ptr<dsp::TempoMap>                  tempo_map;
  std::unique_ptr<dsp::TempoMapWrapper>           tempo_map_wrapper;
  std::unique_ptr<dsp::graph_test::MockTransport> transport_;
  std::unique_ptr<utils::ObjectRegistry>          registry_;
  std::unique_ptr<TrackFactory>                   factory;
};

// Test basic track creation for different types
TEST_F (TrackFactoryTest, CreateBasicTracks)
{
  // Test AudioTrack creation
  auto   audio_track_builder = factory->get_builder<AudioTrack> ();
  auto   audio_track_ref = audio_track_builder.build ();
  auto * audio_track = audio_track_ref.get_object_as<AudioTrack> ();
  EXPECT_NE (audio_track, nullptr);
  EXPECT_EQ (audio_track->type (), Track::Type::Audio);
  EXPECT_TRUE (utils::contains (*registry_, audio_track->get_uuid ()));

  // Test MidiTrack creation
  auto   midi_track_builder = factory->get_builder<MidiTrack> ();
  auto   midi_track_ref = midi_track_builder.build ();
  auto * midi_track = midi_track_ref.get_object_as<MidiTrack> ();
  EXPECT_NE (midi_track, nullptr);
  EXPECT_EQ (midi_track->type (), Track::Type::Midi);
  EXPECT_TRUE (utils::contains (*registry_, midi_track->get_uuid ()));

  // Test InstrumentTrack creation
  auto   instrument_track_builder = factory->get_builder<InstrumentTrack> ();
  auto   instrument_track_ref = instrument_track_builder.build ();
  auto * instrument_track =
    instrument_track_ref.get_object_as<InstrumentTrack> ();
  EXPECT_NE (instrument_track, nullptr);
  EXPECT_EQ (instrument_track->type (), Track::Type::Instrument);
  EXPECT_TRUE (utils::contains (*registry_, instrument_track->get_uuid ()));

  // Test MasterTrack creation
  auto   master_track_builder = factory->get_builder<MasterTrack> ();
  auto   master_track_ref = master_track_builder.build ();
  auto * master_track = master_track_ref.get_object_as<MasterTrack> ();
  EXPECT_NE (master_track, nullptr);
  EXPECT_EQ (master_track->type (), Track::Type::Master);
  EXPECT_TRUE (utils::contains (*registry_, master_track->get_uuid ()));

  // Test ChordTrack creation
  auto   chord_track_builder = factory->get_builder<ChordTrack> ();
  auto   chord_track_ref = chord_track_builder.build ();
  auto * chord_track = chord_track_ref.get_object_as<ChordTrack> ();
  EXPECT_NE (chord_track, nullptr);
  EXPECT_EQ (chord_track->type (), Track::Type::Chord);
  EXPECT_TRUE (utils::contains (*registry_, chord_track->get_uuid ()));

  // Test MarkerTrack creation
  auto   marker_track_builder = factory->get_builder<MarkerTrack> ();
  auto   marker_track_ref = marker_track_builder.build ();
  auto * marker_track = marker_track_ref.get_object_as<MarkerTrack> ();
  EXPECT_NE (marker_track, nullptr);
  EXPECT_EQ (marker_track->type (), Track::Type::Marker);
  EXPECT_TRUE (utils::contains (*registry_, marker_track->get_uuid ()));

  // Test AudioBusTrack creation
  auto   audio_bus_track_builder = factory->get_builder<AudioBusTrack> ();
  auto   audio_bus_track_ref = audio_bus_track_builder.build ();
  auto * audio_bus_track = audio_bus_track_ref.get_object_as<AudioBusTrack> ();
  EXPECT_NE (audio_bus_track, nullptr);
  EXPECT_EQ (audio_bus_track->type (), Track::Type::AudioBus);
  EXPECT_TRUE (utils::contains (*registry_, audio_bus_track->get_uuid ()));

  // Test MidiBusTrack creation
  auto   midi_bus_track_builder = factory->get_builder<MidiBusTrack> ();
  auto   midi_bus_track_ref = midi_bus_track_builder.build ();
  auto * midi_bus_track = midi_bus_track_ref.get_object_as<MidiBusTrack> ();
  EXPECT_NE (midi_bus_track, nullptr);
  EXPECT_EQ (midi_bus_track->type (), Track::Type::MidiBus);
  EXPECT_TRUE (utils::contains (*registry_, midi_bus_track->get_uuid ()));

  // Test AudioGroupTrack creation
  auto   audio_group_track_builder = factory->get_builder<AudioGroupTrack> ();
  auto   audio_group_track_ref = audio_group_track_builder.build ();
  auto * audio_group_track =
    audio_group_track_ref.get_object_as<AudioGroupTrack> ();
  EXPECT_NE (audio_group_track, nullptr);
  EXPECT_EQ (audio_group_track->type (), Track::Type::AudioGroup);
  EXPECT_TRUE (utils::contains (*registry_, audio_group_track->get_uuid ()));

  // Test MidiGroupTrack creation
  auto   midi_group_track_builder = factory->get_builder<MidiGroupTrack> ();
  auto   midi_group_track_ref = midi_group_track_builder.build ();
  auto * midi_group_track =
    midi_group_track_ref.get_object_as<MidiGroupTrack> ();
  EXPECT_NE (midi_group_track, nullptr);
  EXPECT_EQ (midi_group_track->type (), Track::Type::MidiGroup);
  EXPECT_TRUE (utils::contains (*registry_, midi_group_track->get_uuid ()));

  // Test FolderTrack creation
  auto   folder_track_builder = factory->get_builder<FolderTrack> ();
  auto   folder_track_ref = folder_track_builder.build ();
  auto * folder_track = folder_track_ref.get_object_as<FolderTrack> ();
  EXPECT_NE (folder_track, nullptr);
  EXPECT_EQ (folder_track->type (), Track::Type::Folder);
  EXPECT_TRUE (utils::contains (*registry_, folder_track->get_uuid ()));
}

// Test builder pattern with build_for_deserialization
TEST_F (TrackFactoryTest, BuilderPatternDeserialization)
{
  // Test AudioTrack build_for_deserialization
  auto audio_track_builder = factory->get_builder<AudioTrack> ();
  auto audio_track = audio_track_builder.build_for_deserialization ();
  EXPECT_NE (audio_track, nullptr);
  EXPECT_EQ (audio_track->type (), Track::Type::Audio);
  // Should not be registered in registry for deserialization
  EXPECT_FALSE (utils::contains (*registry_, audio_track->get_uuid ()));

  // Test MidiTrack build_for_deserialization
  auto midi_track_builder = factory->get_builder<MidiTrack> ();
  auto midi_track = midi_track_builder.build_for_deserialization ();
  EXPECT_NE (midi_track, nullptr);
  EXPECT_EQ (midi_track->type (), Track::Type::Midi);
  EXPECT_FALSE (utils::contains (*registry_, midi_track->get_uuid ()));

  // Test InstrumentTrack build_for_deserialization
  auto instrument_track_builder = factory->get_builder<InstrumentTrack> ();
  auto instrument_track = instrument_track_builder.build_for_deserialization ();
  EXPECT_NE (instrument_track, nullptr);
  EXPECT_EQ (instrument_track->type (), Track::Type::Instrument);
  EXPECT_FALSE (utils::contains (*registry_, instrument_track->get_uuid ()));
}

// Test factory convenience methods
TEST_F (TrackFactoryTest, ConvenienceMethods)
{
  // Test create_empty_track with template parameter
  auto   audio_track_ref = factory->create_empty_track<AudioTrack> ();
  auto * audio_track = audio_track_ref.get_object_as<AudioTrack> ();
  EXPECT_NE (audio_track, nullptr);
  EXPECT_EQ (audio_track->type (), Track::Type::Audio);
  EXPECT_TRUE (utils::contains (*registry_, audio_track->get_uuid ()));

  auto   midi_track_ref = factory->create_empty_track<MidiTrack> ();
  auto * midi_track = midi_track_ref.get_object_as<MidiTrack> ();
  EXPECT_NE (midi_track, nullptr);
  EXPECT_EQ (midi_track->type (), Track::Type::Midi);
  EXPECT_TRUE (utils::contains (*registry_, midi_track->get_uuid ()));

  // Test create_empty_track with enum type
  auto   audio_track_ref2 = factory->create_empty_track (Track::Type::Audio);
  auto * audio_track2 = audio_track_ref2.get_object_as<AudioTrack> ();
  EXPECT_NE (audio_track2, nullptr);
  EXPECT_EQ (audio_track2->type (), Track::Type::Audio);
  EXPECT_TRUE (utils::contains (*registry_, audio_track2->get_uuid ()));

  auto   midi_track_ref2 = factory->create_empty_track (Track::Type::Midi);
  auto * midi_track2 = midi_track_ref2.get_object_as<MidiTrack> ();
  EXPECT_NE (midi_track2, nullptr);
  EXPECT_EQ (midi_track2->type (), Track::Type::Midi);
  EXPECT_TRUE (utils::contains (*registry_, midi_track2->get_uuid ()));

  auto instrument_track_ref =
    factory->create_empty_track (Track::Type::Instrument);
  auto * instrument_track =
    instrument_track_ref.get_object_as<InstrumentTrack> ();
  EXPECT_NE (instrument_track, nullptr);
  EXPECT_EQ (instrument_track->type (), Track::Type::Instrument);
  EXPECT_TRUE (utils::contains (*registry_, instrument_track->get_uuid ()));

  auto   master_track_ref = factory->create_empty_track (Track::Type::Master);
  auto * master_track = master_track_ref.get_object_as<MasterTrack> ();
  EXPECT_NE (master_track, nullptr);
  EXPECT_EQ (master_track->type (), Track::Type::Master);
  EXPECT_TRUE (utils::contains (*registry_, master_track->get_uuid ()));

  auto   chord_track_ref = factory->create_empty_track (Track::Type::Chord);
  auto * chord_track = chord_track_ref.get_object_as<ChordTrack> ();
  EXPECT_NE (chord_track, nullptr);
  EXPECT_EQ (chord_track->type (), Track::Type::Chord);
  EXPECT_TRUE (utils::contains (*registry_, chord_track->get_uuid ()));

  auto   marker_track_ref = factory->create_empty_track (Track::Type::Marker);
  auto * marker_track = marker_track_ref.get_object_as<MarkerTrack> ();
  EXPECT_NE (marker_track, nullptr);
  EXPECT_EQ (marker_track->type (), Track::Type::Marker);
  EXPECT_TRUE (utils::contains (*registry_, marker_track->get_uuid ()));

  auto audio_bus_track_ref = factory->create_empty_track (Track::Type::AudioBus);
  auto * audio_bus_track = audio_bus_track_ref.get_object_as<AudioBusTrack> ();
  EXPECT_NE (audio_bus_track, nullptr);
  EXPECT_EQ (audio_bus_track->type (), Track::Type::AudioBus);
  EXPECT_TRUE (utils::contains (*registry_, audio_bus_track->get_uuid ()));

  auto midi_bus_track_ref = factory->create_empty_track (Track::Type::MidiBus);
  auto * midi_bus_track = midi_bus_track_ref.get_object_as<MidiBusTrack> ();
  EXPECT_NE (midi_bus_track, nullptr);
  EXPECT_EQ (midi_bus_track->type (), Track::Type::MidiBus);
  EXPECT_TRUE (utils::contains (*registry_, midi_bus_track->get_uuid ()));

  auto audio_group_track_ref =
    factory->create_empty_track (Track::Type::AudioGroup);
  auto * audio_group_track =
    audio_group_track_ref.get_object_as<AudioGroupTrack> ();
  EXPECT_NE (audio_group_track, nullptr);
  EXPECT_EQ (audio_group_track->type (), Track::Type::AudioGroup);
  EXPECT_TRUE (utils::contains (*registry_, audio_group_track->get_uuid ()));

  auto midi_group_track_ref =
    factory->create_empty_track (Track::Type::MidiGroup);
  auto * midi_group_track =
    midi_group_track_ref.get_object_as<MidiGroupTrack> ();
  EXPECT_NE (midi_group_track, nullptr);
  EXPECT_EQ (midi_group_track->type (), Track::Type::MidiGroup);
  EXPECT_TRUE (utils::contains (*registry_, midi_group_track->get_uuid ()));

  auto   folder_track_ref = factory->create_empty_track (Track::Type::Folder);
  auto * folder_track = folder_track_ref.get_object_as<FolderTrack> ();
  EXPECT_NE (folder_track, nullptr);
  EXPECT_EQ (folder_track->type (), Track::Type::Folder);
  EXPECT_TRUE (utils::contains (*registry_, folder_track->get_uuid ()));
}

// Test object registration in registry
TEST_F (TrackFactoryTest, ObjectRegistration)
{
  // Create multiple tracks and verify they're all registered
  const int                       num_tracks = 5;
  std::vector<TrackUuidReference> track_refs;

  for (int i = 0; i < num_tracks; ++i)
    {
      auto ref = factory->create_empty_track<AudioTrack> ();
      track_refs.push_back (ref);
    }

  // Verify all tracks are registered in the unified registry
  for (const auto &ref : track_refs)
    {
      EXPECT_TRUE (utils::contains (*registry_, ref.id ()));

      auto * track = ref.get ();
      EXPECT_NE (track, nullptr);
      EXPECT_EQ (track->type (), Track::Type::Audio);
    }
}

// Test that newly created tracks have non-empty names
TEST_F (TrackFactoryTest, TrackNamesAreNonEmpty)
{
  // Test all track types to ensure they have non-empty names when created
  auto test_track_has_non_empty_name = [&] (Track::Type type) {
    auto track_ref = factory->create_empty_track (type);

    auto * track = track_ref.get ();
    EXPECT_NE (track, nullptr);

    auto name = track->get_name ();
    EXPECT_FALSE (name.empty ());
    EXPECT_FALSE (name.str ().empty ());
  };

  // Test all track types
  test_track_has_non_empty_name (Track::Type::Audio);
  test_track_has_non_empty_name (Track::Type::Midi);
  test_track_has_non_empty_name (Track::Type::Instrument);
  test_track_has_non_empty_name (Track::Type::Master);
  test_track_has_non_empty_name (Track::Type::Chord);
  test_track_has_non_empty_name (Track::Type::Marker);
  test_track_has_non_empty_name (Track::Type::AudioBus);
  test_track_has_non_empty_name (Track::Type::MidiBus);
  test_track_has_non_empty_name (Track::Type::AudioGroup);
  test_track_has_non_empty_name (Track::Type::MidiGroup);
  test_track_has_non_empty_name (Track::Type::Folder);
}

// Test that tracks created via builder have non-empty names
TEST_F (TrackFactoryTest, BuilderTrackNamesAreNonEmpty)
{
  // Test all track types via builder
  auto test_builder_track_has_non_empty_name = [&] (auto builder) {
    auto track_ref = builder.build ();

    auto * track = track_ref.get ();
    EXPECT_NE (track, nullptr);

    auto name = track->get_name ();
    EXPECT_FALSE (name.empty ());
    EXPECT_FALSE (name.str ().empty ());
  };

  // Test all track types via builder
  test_builder_track_has_non_empty_name (factory->get_builder<AudioTrack> ());
  test_builder_track_has_non_empty_name (factory->get_builder<MidiTrack> ());
  test_builder_track_has_non_empty_name (
    factory->get_builder<InstrumentTrack> ());
  test_builder_track_has_non_empty_name (factory->get_builder<MasterTrack> ());
  test_builder_track_has_non_empty_name (factory->get_builder<ChordTrack> ());
  test_builder_track_has_non_empty_name (factory->get_builder<MarkerTrack> ());
  test_builder_track_has_non_empty_name (factory->get_builder<AudioBusTrack> ());
  test_builder_track_has_non_empty_name (factory->get_builder<MidiBusTrack> ());
  test_builder_track_has_non_empty_name (
    factory->get_builder<AudioGroupTrack> ());
  test_builder_track_has_non_empty_name (
    factory->get_builder<MidiGroupTrack> ());
  test_builder_track_has_non_empty_name (factory->get_builder<FolderTrack> ());
}

// Test that a new track is named after its type
TEST_F (TrackFactoryTest, NewTracksAreNamedAfterTheirType)
{
  struct ExpectedName
  {
    Track::Type      type;
    std::string_view name;
  };
  constexpr std::array expected{
    ExpectedName{ .type = Track::Type::Instrument, .name = "Instrument"  },
    ExpectedName{ .type = Track::Type::Audio,      .name = "Audio"       },
    ExpectedName{ .type = Track::Type::Master,     .name = "Master"      },
    ExpectedName{ .type = Track::Type::Chord,      .name = "Chord"       },
    ExpectedName{ .type = Track::Type::Marker,     .name = "Marker"      },
    ExpectedName{ .type = Track::Type::AudioBus,   .name = "Audio FX"    },
    ExpectedName{ .type = Track::Type::AudioGroup, .name = "Audio Group" },
    ExpectedName{ .type = Track::Type::Midi,       .name = "MIDI"        },
    ExpectedName{ .type = Track::Type::MidiBus,    .name = "MIDI FX"     },
    ExpectedName{ .type = Track::Type::MidiGroup,  .name = "MIDI Group"  },
    ExpectedName{ .type = Track::Type::Folder,     .name = "Folder"      },
  };
  static_assert (expected.size () == ENUM_COUNT (Track::Type));

  for (const auto &[type, name] : expected)
    {
      const auto track_ref = factory->create_empty_track (type);
      auto *     track = track_ref.get ();
      ASSERT_NE (track, nullptr);
      EXPECT_EQ (track->get_name (), name);
    }
}

// Test that AudioTrack has a recording parameter (TrackFeatures::Recording)
TEST_F (TrackFactoryTest, AudioTrackHasRecordingCapability)
{
  auto   audio_track_ref = factory->create_empty_track<AudioTrack> ();
  auto * audio_track = audio_track_ref.get_object_as<AudioTrack> ();
  ASSERT_NE (audio_track, nullptr);
  EXPECT_NE (audio_track->recordingParam (), nullptr);
}

// Test that MidiTrack has a recording parameter (TrackFeatures::Recording)
TEST_F (TrackFactoryTest, MidiTrackHasRecordingCapability)
{
  auto   midi_track_ref = factory->create_empty_track<MidiTrack> ();
  auto * midi_track = midi_track_ref.get_object_as<MidiTrack> ();
  ASSERT_NE (midi_track, nullptr);
  EXPECT_NE (midi_track->recordingParam (), nullptr);
}

// Test that FolderTrack does not have a recording parameter
TEST_F (TrackFactoryTest, FolderTrackHasNoRecordingCapability)
{
  auto   folder_track_ref = factory->create_empty_track<FolderTrack> ();
  auto * folder_track = folder_track_ref.get_object_as<FolderTrack> ();
  ASSERT_NE (folder_track, nullptr);
  EXPECT_EQ (folder_track->recordingParam (), nullptr);
}

// Test that the recording parameter is not automatable
TEST_F (TrackFactoryTest, RecordingParamIsNotAutomatable)
{
  auto   audio_track_ref = factory->create_empty_track<AudioTrack> ();
  auto * audio_track = audio_track_ref.get_object_as<AudioTrack> ();
  ASSERT_NE (audio_track, nullptr);

  auto * param = audio_track->recordingParam ();
  ASSERT_NE (param, nullptr);
  EXPECT_FALSE (param->automatable ());
}

// Test that track channels match their track's input/output signal types
TEST_F (TrackFactoryTest, ChannelSignalTypesMatchTrackTypes)
{
  auto   instrument_track_ref = factory->create_empty_track<InstrumentTrack> ();
  auto * instrument_track =
    instrument_track_ref.get_object_as<InstrumentTrack> ();
  ASSERT_NE (instrument_track, nullptr);
  auto * instrument_channel = instrument_track->channel ();
  ASSERT_NE (instrument_channel, nullptr);
  EXPECT_TRUE (instrument_channel->has_midi_input ());
  EXPECT_TRUE (instrument_channel->is_audio ());
  EXPECT_EQ (instrument_channel->getMidiOut (), nullptr);

  auto   midi_track_ref = factory->create_empty_track<MidiTrack> ();
  auto * midi_track = midi_track_ref.get_object_as<MidiTrack> ();
  ASSERT_NE (midi_track, nullptr);
  auto * midi_channel = midi_track->channel ();
  ASSERT_NE (midi_channel, nullptr);
  EXPECT_TRUE (midi_channel->has_midi_input ());
  EXPECT_TRUE (midi_channel->is_midi ());
  EXPECT_EQ (midi_channel->audioOutPort (), nullptr);
  EXPECT_NE (midi_channel->getMidiOut (), nullptr);

  auto   audio_track_ref = factory->create_empty_track<AudioTrack> ();
  auto * audio_track = audio_track_ref.get_object_as<AudioTrack> ();
  ASSERT_NE (audio_track, nullptr);
  auto * audio_channel = audio_track->channel ();
  ASSERT_NE (audio_channel, nullptr);
  EXPECT_FALSE (audio_channel->has_midi_input ());
  EXPECT_TRUE (audio_channel->is_audio ());
  EXPECT_NE (audio_channel->audioOutPort (), nullptr);
  EXPECT_EQ (audio_channel->getMidiOut (), nullptr);
}

// Test that a cloned track has the piano roll settings of its source
TEST_F (TrackFactoryTest, CloneNewIdentityCopiesThePianoRollSettings)
{
  expect_clone_to_have_the_piano_roll_settings<MidiTrack> ();
  expect_clone_to_have_the_piano_roll_settings<InstrumentTrack> ();
}

} // namespace zrythm::structure::tracks
