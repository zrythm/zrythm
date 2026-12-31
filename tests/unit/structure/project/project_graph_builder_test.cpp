// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <optional>

#include "dsp/audio_input_selection.h"
#include "dsp/audio_port.h"
#include "dsp/cv_port.h"
#include "dsp/engine.h"
#include "dsp/graph.h"
#include "dsp/graph_node.h"
#include "dsp/port_observation_manager.h"
#include "dsp/port_observation_token.h"
#include "dsp/port_observer.h"
#include "plugins/modulators/engines/macro_engine.h"
#include "plugins/modulators/modulator.h"
#include "plugins/plugin_catalog.h"
#include "plugins/plugin_configuration.h"
#include "structure/project/project.h"
#include "structure/project/project_graph_builder.h"
#include "structure/tracks/track_all.h"
#include "utils/app_settings.h"
#include "utils/io_utils.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/typed_uuid_reference.h"

#include "helpers/graph_wiring.h"
#include "helpers/mock_hardware_audio_interface.h"
#include "helpers/mock_hardware_midi_interface.h"
#include "helpers/mock_settings_backend.h"
#include "helpers/scoped_juce_qapplication.h"

#include <gtest/gtest.h>
#include <juce_audio_processors/juce_audio_processors.h>

namespace zrythm::structure::project
{
using namespace ::testing;

class ProjectGraphBuilderTest
    : public ::testing::Test,
      public test_helpers::ScopedJuceQApplication
{
protected:
  ProjectGraphBuilderTest ()
      : monitor_fader_ (
          utils::create_object<dsp::Fader> (
            registry_,
            registry_,
            dsp::PortType::Audio,
            u8"Test Control Room",
            dsp::Fader::Options{ .hard_limit_output = true })),
        metronome_ (
          utils::create_object<dsp::Metronome> (
            registry_,
            registry_,
            juce::AudioSampleBuffer (2, 512),
            juce::AudioSampleBuffer (2, 512),
            true,
            1.0f))
  {
  }

  void SetUp () override
  {
    temp_dir_obj_ = utils::io::make_tmp_dir ();
    project_dir_ =
      utils::Utf8String::from_qstring (temp_dir_obj_->path ()).to_path ();

    hw_interface_ =
      std::make_unique<test_helpers::MockHardwareAudioInterface> ();

    plugin_format_manager_ = std::make_shared<juce::AudioPluginFormatManager> ();
    juce::addDefaultFormatsToManager (*plugin_format_manager_);

    auto mock_backend = std::make_unique<test_helpers::MockSettingsBackend> ();
    mock_backend_ptr_ = mock_backend.get ();
    ON_CALL (*mock_backend_ptr_, value (_, _))
      .WillByDefault (Return (QVariant ()));

    app_settings_ = std::make_unique<utils::AppSettings> (
      std::move (mock_backend), utils::UserDirectories{});

    plugin_catalog_ = std::make_unique<plugins::discovery::PluginCatalog> ();
  }

  void TearDown () override
  {
    app_settings_.reset ();
    plugin_format_manager_.reset ();
    hw_interface_.reset ();
  }

  std::unique_ptr<Project> create_project ()
  {
    Project::ProjectDirectoryPathProvider path_provider = [this] () {
      return project_dir_;
    };

    plugins::PluginHostWindowFactory window_factory =
      [] (plugins::Plugin &) -> std::unique_ptr<plugins::PluginHostWindow> {
      return nullptr;
    };

    auto project = std::make_unique<Project> (
      *app_settings_, path_provider, *hw_interface_, midi_interface_,
      plugin_format_manager_, window_factory, *metronome_, *monitor_fader_,
      *plugin_catalog_);
    project->install_recording_callback (
      [] (
        const tracks::Track::Uuid &, units::sample_t, const dsp::ITransport &,
        const dsp::MidiEventBuffer *,
        std::optional<tracks::TrackProcessor::ConstStereoPortPair>,
        units::sample_u32_t) { });
    return project;
  }

  static tracks::AudioBusTrack * add_audio_bus_track (Project &project)
  {
    auto track_ref =
      project.track_factory_->create_empty_track<tracks::AudioBusTrack> ();
    auto * raw = track_ref.get_object_as<tracks::AudioBusTrack> ();
    raw->setName (u8"Audio Bus");
    project.tracklist ()->collection ()->add_track (track_ref);
    return raw;
  }

  static tracks::AudioTrack * add_audio_track (Project &project)
  {
    auto track_ref =
      project.track_factory_->create_empty_track<tracks::AudioTrack> ();
    auto * raw = track_ref.get_object_as<tracks::AudioTrack> ();
    raw->setName (u8"Audio Track");
    project.tracklist ()->collection ()->add_track (track_ref);
    return raw;
  }

  static plugins::modulators::Modulator * add_global_macro (Project &project)
  {
    const auto descriptor = plugins::modulators::Modulator::make_descriptor (
      plugins::modulators::MacroEngine::kDescriptorId);
    auto config =
      plugins::PluginConfiguration::create_new_for_descriptor (*descriptor);
    auto plugin_ref = project.plugin_factory_->create_plugin_from_setting (
      *config,
      plugins::PluginFactory::InstantiationFinishOptions{
        .handler_ = [] (plugins::PluginUuidReference, bool, const QString &) { },
        .handler_context_ = nullptr });
    project.modulators ()->append_plugin (plugin_ref);
    return plugin_ref.get_object_as<plugins::modulators::Modulator> ();
  }

  static plugins::modulators::Modulator *
  add_track_macro (Project &project, tracks::Track &track)
  {
    const auto descriptor = plugins::modulators::Modulator::make_descriptor (
      plugins::modulators::MacroEngine::kDescriptorId);
    auto config =
      plugins::PluginConfiguration::create_new_for_descriptor (*descriptor);
    auto plugin_ref = project.plugin_factory_->create_plugin_from_setting (
      *config,
      plugins::PluginFactory::InstantiationFinishOptions{
        .handler_ = [] (plugins::PluginUuidReference, bool, const QString &) { },
        .handler_context_ = nullptr });
    track.modulators ()->append_plugin (plugin_ref);
    return plugin_ref.get_object_as<plugins::modulators::Modulator> ();
  }

  static bool has_audio_input_connection (
    dsp::graph::Graph &graph,
    Project           &project,
    tracks::Track     &track)
  {
    auto * audio_in_processor = project.engine ()->audio_input_processor ();
    if (audio_in_processor == nullptr)
      return false;

    auto * src_port = audio_in_processor->find_output_port (0, true);
    if (src_port == nullptr)
      return false;

    auto * src_node = graph.find_node_for_processable (*src_port);
    auto * dst_node = graph.find_node_for_processable (
      track.get_track_processor ()->get_stereo_in_port ());
    if (src_node == nullptr || dst_node == nullptr)
      return false;

    const auto &feeds = src_node->feeds ();
    return std::ranges::any_of (feeds, [dst_node] (const auto &ref) {
      return &ref.get () == dst_node;
    });
  }

  /**
   * @brief Whether the node of @p source has an edge to the node of
   * @p destination.
   *
   * Reports a failure when one of the ports has no node.
   */
  static bool feeds (
    dsp::graph::Graph              &graph,
    const dsp::graph::IProcessable &source,
    const dsp::graph::IProcessable &destination)
  {
    auto * src_node = graph.find_node_for_processable (source);
    auto * dst_node = graph.find_node_for_processable (destination);
    EXPECT_NE (src_node, nullptr) << "The source port has no node";
    EXPECT_NE (dst_node, nullptr) << "The destination port has no node";
    if (src_node == nullptr || dst_node == nullptr)
      {
        return false;
      }
    return std::ranges::any_of (src_node->feeds (), [dst_node] (const auto &ref) {
      return &ref.get () == dst_node;
    });
  }

  std::unique_ptr<QTemporaryDir>                     temp_dir_obj_;
  std::filesystem::path                              project_dir_;
  std::unique_ptr<dsp::IHardwareAudioInterface>      hw_interface_;
  test_helpers::MockHardwareMidiInterface            midi_interface_;
  std::shared_ptr<juce::AudioPluginFormatManager>    plugin_format_manager_;
  test_helpers::MockSettingsBackend *                mock_backend_ptr_{};
  std::unique_ptr<utils::AppSettings>                app_settings_;
  utils::ObjectRegistry                              registry_;
  utils::TypedUuidReference<dsp::Fader>              monitor_fader_;
  utils::TypedUuidReference<dsp::Metronome>          metronome_;
  std::unique_ptr<plugins::discovery::PluginCatalog> plugin_catalog_;
};

TEST_F (ProjectGraphBuilderTest, DefaultTracksGraphIsValid)
{
  auto project = create_project ();
  project->add_default_tracks ();

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  EXPECT_TRUE (graph.is_valid ())
    << "Default tracks should produce a valid graph";
}

// An observer of a port that lives outside the processing registry of the
// project gets a node, connected to the node of the port
TEST_F (ProjectGraphBuilderTest, ObserverOfAForeignRegistryPortIsConnected)
{
  auto project = create_project ();
  project->add_default_tracks ();

  auto * monitor_out = &monitor_fader_->get_stereo_out_port ();
  auto * manager = project->portObservationManager ();
  ASSERT_NE (manager, nullptr);
  dsp::ObservationToken token (*manager, *monitor_out);
  auto *                observer = manager->get_observer (*monitor_out);
  ASSERT_NE (observer, nullptr);
  ASSERT_NE (monitor_out->owning_registry (), &observer->registry ());

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  EXPECT_TRUE (feeds (graph, *monitor_out, *observer));
}

// An observer whose port belongs to no processor of the graph gets no
// node, and a graph build through the dispatcher leaves it out of the
// terminals
TEST_F (ProjectGraphBuilderTest, ObserverOfAPortWithoutANodeHasNoNode)
{
  auto project = create_project ();
  project->add_default_tracks ();

  auto * manager = project->portObservationManager ();
  ASSERT_NE (manager, nullptr);
  auto port_ref = utils::create_object<dsp::AudioPort> (
    registry_, u8"Unconnected", dsp::PortFlow::Output,
    dsp::SpeakerArrangement::mono ());
  auto *                port = port_ref.get_object_as<dsp::AudioPort> ();
  dsp::ObservationToken token (*manager, *port);
  auto *                observer = manager->get_observer (*port);
  ASSERT_NE (observer, nullptr);

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  EXPECT_EQ (graph.find_node_for_processable (*port), nullptr);
  EXPECT_EQ (graph.find_node_for_processable (*observer), nullptr);

  // Registering the observer above already had the dispatcher build the
  // graph, since the manager announces each new observer. Build it once
  // more through the engine: the terminal provider of Project leaves
  // the observer out, so every terminal has a node
  project->audio_engine_->run_then_rebuild_graph ([] { });
  EXPECT_NE (manager->get_observer (*port), nullptr);
}

// The record of the monitor node lists the channel faders of the tracks
// with an audio output, in the order of the track list.
TEST_F (ProjectGraphBuilderTest, MonitorNodeListsTheChannelFadersWithAudioOutput)
{
  auto project = create_project ();
  project->add_default_tracks ();
  auto *             collection = project->tracklist ()->collection ();
  const dsp::Fader * master_fader =
    project->tracklist ()->singletonTracks ()->masterTrack ()->channel ()->fader ();

  const auto listen_candidates = [&] {
    dsp::graph::Graph   graph;
    ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
    builder.build_graph (graph);
    EXPECT_TRUE (graph.is_valid ());
    const auto  finalized_graph = std::move (graph).finalize ();
    const auto &wiring =
      test_helpers::wiring_of (finalized_graph, *monitor_fader_);
    return std::vector<const dsp::Fader *>{
      wiring.listen_candidates ().begin (), wiring.listen_candidates ().end ()
    };
  };

  // The chord and marker tracks have no channel
  EXPECT_THAT (listen_candidates (), ElementsAre (master_fader));

  auto audio_track =
    project->track_factory_->create_empty_track<tracks::AudioTrack> ();
  auto instrument_track =
    project->track_factory_->create_empty_track<tracks::InstrumentTrack> ();
  auto midi_track =
    project->track_factory_->create_empty_track<tracks::MidiTrack> ();
  auto folder_track =
    project->track_factory_->create_empty_track<tracks::FolderTrack> ();
  const dsp::Fader * audio_fader =
    audio_track.get_object_as<tracks::AudioTrack> ()->channel ()->fader ();
  const dsp::Fader * instrument_fader =
    instrument_track.get_object_as<tracks::InstrumentTrack> ()
      ->channel ()
      ->fader ();
  collection->add_track (audio_track);
  collection->add_track (instrument_track);
  collection->add_track (midi_track);
  collection->add_track (folder_track);

  // A MIDI track has a MIDI fader and a folder track has no channel
  EXPECT_THAT (
    listen_candidates (),
    ElementsAre (master_fader, audio_fader, instrument_fader));

  collection->remove_track (
    instrument_track.get_object_as<tracks::InstrumentTrack> ()->get_uuid ());

  EXPECT_THAT (listen_candidates (), ElementsAre (master_fader, audio_fader));
}

TEST_F (ProjectGraphBuilderTest, GlobalRackModulatorPluginIsPartOfGraph)
{
  auto project = create_project ();
  project->add_default_tracks ();
  auto * macro = add_global_macro (*project);
  ASSERT_NE (macro, nullptr);

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  EXPECT_NE (graph.find_node_for_processable (*macro), nullptr);
  EXPECT_TRUE (graph.is_valid ())
    << "A global-rack modulator plugin should not break the graph";
}

// A macro in a track's own rack joins the graph as a node
TEST_F (ProjectGraphBuilderTest, TrackRackModulatorPluginIsPartOfGraph)
{
  auto project = create_project ();
  project->add_default_tracks ();
  auto * track = add_audio_track (*project);
  ASSERT_NE (track->modulators (), nullptr);
  auto * macro = add_track_macro (*project, *track);
  ASSERT_NE (macro, nullptr);

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  EXPECT_NE (graph.find_node_for_processable (*macro), nullptr);
  EXPECT_TRUE (graph.is_valid ())
    << "A track-rack modulator plugin should not break the graph";
}

// The track processor feeds a rack member's audio and MIDI inputs only;
// CV inputs are reserved for user modulation connections.
TEST_F (ProjectGraphBuilderTest, TrackProcessorDoesNotFeedRackMemberCvInputs)
{
  auto project = create_project ();
  project->add_default_tracks ();
  auto * track = add_audio_track (*project);
  auto * macro = add_track_macro (*project, *track);
  ASSERT_NE (macro, nullptr);
  auto * cv_in =
    qobject_cast<dsp::CVPort *> (macro->get_all_input_ports ().front ().get ());
  ASSERT_NE (cv_in, nullptr);

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  const auto * cv_node = graph.find_node_for_processable (*cv_in);
  ASSERT_NE (cv_node, nullptr);
  const auto * track_processor_node =
    graph.find_node_for_processable (*track->get_track_processor ());
  ASSERT_NE (track_processor_node, nullptr);
  EXPECT_FALSE (
    std::ranges::any_of (
      cv_node->depends (),
      [track_processor_node] (const auto &parent) {
        return &parent.get () == track_processor_node;
      }))
    << "The track processor must not feed a rack member's CV input";
}

TEST_F (ProjectGraphBuilderTest, AudioBusTrackWithNoRouteTargetGraphIsValid)
{
  auto project = create_project ();
  project->add_default_tracks ();
  add_audio_bus_track (*project);

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  EXPECT_TRUE (graph.is_valid ())
    << "AudioBusTrack with no route target should still produce a valid graph";
}

TEST_F (ProjectGraphBuilderTest, AudioBusTrackRoutedToMasterGraphIsValid)
{
  auto project = create_project ();
  project->add_default_tracks ();
  auto * track = add_audio_bus_track (*project);

  project->tracklist ()->trackRouting ()->add_or_replace_route (
    track->get_uuid (),
    project->tracklist ()->singletonTracks ()->masterTrack ()->get_uuid ());

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  EXPECT_TRUE (graph.is_valid ())
    << "AudioBusTrack routed to master should produce a valid graph";
}

TEST_F (ProjectGraphBuilderTest, AudioInputProviderWithNoSelectionsGraphIsValid)
{
  auto project = create_project ();
  project->add_default_tracks ();
  add_audio_bus_track (*project);

  project->set_audio_input_selection_provider (
    [] (const structure::tracks::Track::Uuid &) -> dsp::AudioInputSelection * {
      return nullptr;
    });

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  EXPECT_TRUE (graph.is_valid ())
    << "Graph should be valid when provider returns nullptr for all tracks";
}

TEST_F (ProjectGraphBuilderTest, AudioInputConnectedWhenDeviceNameMatches)
{
  const auto device_name = "Test Device";
  auto * mock_hw = dynamic_cast<test_helpers::MockHardwareAudioInterface *> (
    hw_interface_.get ());
  ASSERT_NE (mock_hw, nullptr);
  mock_hw->set_device_info (
    {
      .device_name = utils::Utf8String::from_utf8_encoded_string (device_name),
      .sample_rate = units::sample_rate (48000),
      .block_length = units::samples (256),
      .input_channel_count = units::channels (2),
      .output_channel_count = units::channels (2),
    });

  auto project = create_project ();
  project->add_default_tracks ();
  auto * track = add_audio_track (*project);

  auto selection = std::make_unique<dsp::AudioInputSelection> ();
  selection->setDeviceName (QString::fromStdString (device_name));
  selection->setFirstChannel (0);
  selection->setStereo (true);
  auto * raw_sel = selection.get ();

  project->set_audio_input_selection_provider (
    [raw_sel] (const structure::tracks::Track::Uuid &)
      -> dsp::AudioInputSelection * { return raw_sel; });

  project->engine ()->activate ();

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  EXPECT_TRUE (has_audio_input_connection (graph, *project, *track));
}

TEST_F (ProjectGraphBuilderTest, AudioInputNotConnectedWhenDeviceNameDiffers)
{
  auto * mock_hw = dynamic_cast<test_helpers::MockHardwareAudioInterface *> (
    hw_interface_.get ());
  ASSERT_NE (mock_hw, nullptr);
  mock_hw->set_device_info (
    {
      .device_name =
        utils::Utf8String::from_utf8_encoded_string ("Current Device"),
      .sample_rate = units::sample_rate (48000),
      .block_length = units::samples (256),
      .input_channel_count = units::channels (2),
      .output_channel_count = units::channels (2),
    });

  auto project = create_project ();
  project->add_default_tracks ();
  auto * track = add_audio_track (*project);

  auto selection = std::make_unique<dsp::AudioInputSelection> ();
  selection->setDeviceName ("Different Device");
  selection->setFirstChannel (0);
  selection->setStereo (true);
  auto * raw_sel = selection.get ();

  project->set_audio_input_selection_provider (
    [raw_sel] (const structure::tracks::Track::Uuid &)
      -> dsp::AudioInputSelection * { return raw_sel; });

  project->engine ()->activate ();

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  EXPECT_FALSE (has_audio_input_connection (graph, *project, *track));
}

TEST_F (ProjectGraphBuilderTest, AudioInputNotConnectedWhenDeviceNameEmpty)
{
  auto * mock_hw = dynamic_cast<test_helpers::MockHardwareAudioInterface *> (
    hw_interface_.get ());
  ASSERT_NE (mock_hw, nullptr);
  mock_hw->set_device_info (
    {
      .device_name = utils::Utf8String::from_utf8_encoded_string ("Test Device"),
      .sample_rate = units::sample_rate (48000),
      .block_length = units::samples (256),
      .input_channel_count = units::channels (2),
      .output_channel_count = units::channels (2),
    });

  auto project = create_project ();
  project->add_default_tracks ();
  auto * track = add_audio_track (*project);

  auto selection = std::make_unique<dsp::AudioInputSelection> ();
  selection->setDeviceName ("");
  selection->setFirstChannel (0);
  selection->setStereo (true);
  auto * raw_sel = selection.get ();

  project->set_audio_input_selection_provider (
    [raw_sel] (const structure::tracks::Track::Uuid &)
      -> dsp::AudioInputSelection * { return raw_sel; });

  project->engine ()->activate ();

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  EXPECT_FALSE (has_audio_input_connection (graph, *project, *track));
}

TEST_F (ProjectGraphBuilderTest, ConnectionsWithMissingEndpointsAreHandled)
{
  auto project = create_project ();
  project->add_default_tracks ();
  auto * track = add_audio_bus_track (*project);

  auto *      mgr = project->port_connections_manager_.get ();
  const auto &dest_port = track->get_track_processor ()->get_stereo_in_port ();

  // connection whose source port does not exist in the registry: skipped
  // with a one-time warning (kept — graph building has no side effects on
  // project state)
  const auto bogus_src = dsp::PortUuid{ QUuid::createUuid () };
  mgr->add_default_connection (bogus_src, dest_port.get_uuid (), false);

  // connection from a registered port that has no graph node: skipped with
  // a one-time warning and kept (the port exists, so the wiring is still
  // meaningful)
  auto orphan_port_ref = utils::create_object<dsp::AudioPort> (
    project->get_registry (),
    utils::Utf8String::from_utf8_encoded_string ("Orphan"),
    dsp::PortFlow::Output, dsp::SpeakerArrangement::stereo ());
  const auto orphan_src = orphan_port_ref.id ();
  mgr->add_default_connection (orphan_src, dest_port.get_uuid (), false);

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  EXPECT_TRUE (graph.is_valid ());
  EXPECT_TRUE (mgr->connection_exists (bogus_src, dest_port.get_uuid ()));
  EXPECT_TRUE (mgr->connection_exists (orphan_src, dest_port.get_uuid ()));
}

// A saved connection whose source is an input port is skipped with a
// one-time warning and kept
TEST_F (ProjectGraphBuilderTest, ConnectionFromAnInputPortIsSkipped)
{
  auto project = create_project ();
  project->add_default_tracks ();
  auto * source_track = add_audio_track (*project);
  auto * destination_track = add_audio_track (*project);
  auto  &source = source_track->get_track_processor ()->get_stereo_in_port ();
  auto  &destination =
    destination_track->get_track_processor ()->get_stereo_in_port ();

  auto * mgr = project->port_connections_manager_.get ();
  mgr->add_default_connection (
    source.get_uuid (), destination.get_uuid (), false);

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  EXPECT_FALSE (feeds (graph, source, destination));
  EXPECT_TRUE (graph.is_valid ());
  EXPECT_TRUE (
    mgr->connection_exists (source.get_uuid (), destination.get_uuid ()));
}

// A saved connection between ports of different types is skipped with a
// one-time warning and kept
TEST_F (ProjectGraphBuilderTest, ConnectionBetweenDifferentPortTypesIsSkipped)
{
  auto project = create_project ();
  project->add_default_tracks ();
  auto * track = add_audio_track (*project);
  auto * macro = add_track_macro (*project, *track);
  ASSERT_NE (macro, nullptr);
  auto * cv_in =
    qobject_cast<dsp::CVPort *> (macro->get_all_input_ports ().front ().get ());
  ASSERT_NE (cv_in, nullptr);
  auto &stereo_out = track->get_track_processor ()->get_stereo_out_port ();

  auto * mgr = project->port_connections_manager_.get ();
  mgr->add_default_connection (
    stereo_out.get_uuid (), cv_in->get_uuid (), false);

  dsp::graph::Graph   graph;
  ProjectGraphBuilder builder (*project, *metronome_, *monitor_fader_);
  builder.build_graph (graph);

  EXPECT_FALSE (feeds (graph, stereo_out, *cv_in));
  EXPECT_TRUE (graph.is_valid ());
  EXPECT_TRUE (
    mgr->connection_exists (stereo_out.get_uuid (), cv_in->get_uuid ()));
}

} // namespace zrythm::structure::project
