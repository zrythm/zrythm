// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

/**
 * @file
 * Integration tests for structural edits of a project whose engine runs.
 *
 * A real project runs its engine on the dummy audio interface, whose
 * thread passes one block per block duration. The test thread pushes
 * structural edits through the undo stack with the operations, with the
 * engine cooperation requester of a session, while the cycles run. The
 * drains that the rebuilds post run through the event loop of the
 * application.
 */

#include <cstddef>
#include <functional>
#include <memory>
#include <ranges>
#include <string>

#include "commands/command.h"
#include "dsp/engine.h"
#include "dsp/transport.h"
#include "plugins/plugin.h"
#include "plugins/plugin_catalog.h"
#include "plugins/plugin_descriptor.h"
#include "structure/project/project.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_processor.h"
#include "undo/engine_cooperation.h"
#include "undo/undo_stack.h"
#include "utils/icloneable.h"
#include "utils/qt.h"
#include "utils/utf8_string.h"

#include <QString>
#include <QTest>
#include <QUuid>

#include "helpers/project_fixture.h"
#include "helpers/test_plugin_finder.h"
#include "helpers/test_project_operations.h"

#include "operations/operation.h"
#include "operations/operation_dispatcher.h"
#include <gtest/gtest.h>
#include <juce_core/juce_core.h>
#include <nlohmann/json.hpp>

namespace zrythm
{
namespace
{

using operations::OperationId;
using operations::OperationReport;
using structure::tracks::Track;
using structure::tracks::TrackProcessor;

class ProjectGraphChangeTest : public test_helpers::ProjectTestFixture
{
protected:
  void SetUp () override
  {
    project_ = create_minimal_project ();
    ASSERT_NE (project_, nullptr);
    project_->add_default_tracks ();
    undo_stack_ = utils::make_qobject_unique<undo::UndoStack> (
      undo::make_engine_cooperation_requester (*project_->engine ()));
    operations_ = std::make_unique<test_helpers::TestProjectOperations> (
      *project_, *undo_stack_, *plugin_catalog_);
    caller_ = operations::make_caller ("the test");

    engine_ = project_->engine ();
    transport_ = project_->getTransport ();
    engine_->activate ();
    engine_->set_running (true);
    transport_->request_roll ();
    // The audio thread settles the roll request. The property timer of
    // the transport reports it on the main thread
    ASSERT_TRUE (QTest::qWaitFor ([this] () {
      return transport_->isRolling ();
    }));
  }

  /** Runs an operation as the caller of the test, with the current
   * revision. */
  OperationReport
  dispatch (OperationId id, nlohmann::json args = nlohmann::json::object ())
  {
    return operations_->dispatcher ().dispatch (
      id, args,
      operations::DispatchOptions{
        .expected_revision = undo_stack_->revision (), .caller = caller_ });
  }

  /** Adds an audio track through track.add. Returns the track, or null
   * when the edit did not apply. */
  Track * add_audio_track ()
  {
    const auto report = dispatch (
      OperationId{
        "track", "add"
    },
      { { "type", "Audio" } });
    if (!report.applied ())
      {
        ADD_FAILURE () << report.message;
        return nullptr;
      }
    return track_with_uuid (report.result.at ("track").get<std::string> ());
  }

  /** Removes @p track through track.remove. */
  bool remove_track (const Track &track)
  {
    const auto report = dispatch (
      OperationId{
        "track", "remove"
    },
      { { "tracks", nlohmann::json::array ({ uuid_string (track) }) } });
    EXPECT_TRUE (report.applied ()) << report.message;
    return report.applied ();
  }

  /** Waits until the audio thread passed @p count more blocks. The event
   * loop runs meanwhile, so the posted drains run. */
  bool wait_for_blocks (std::size_t count)
  {
    const auto before = hw_interface_->processed_block_count ();
    return QTest::qWaitFor ([&] () {
      return hw_interface_->processed_block_count () >= before + count;
    });
  }

  std::size_t track_count () const
  {
    return project_->tracklist ()->collection ()->track_count ();
  }

  /** Whether the output buffers of the processor of @p track are
   * allocated, which a generation that holds the processor prepared
   * does. */
  static bool processor_is_prepared (const Track &track)
  {
    return track.get_track_processor ()->get_stereo_out_port ().buffers ()
           != nullptr;
  }

  Track * track_with_uuid (const std::string &uuid) const
  {
    return qobject_cast<Track *> (project_->get_registry ().find_by_raw_uuid (
      QUuid (utils::Utf8String::from_utf8_encoded_string (uuid).to_qstring ())));
  }

  static std::string uuid_string (const Track &track)
  {
    return std::string (
      utils::Utf8String::from_qstring (
        type_safe::get (track.get_uuid ()).toString (QUuid::WithoutBraces))
        .view ());
  }

  /** Declared first: it is destroyed last, after everything that refers
   * to its objects. */
  std::unique_ptr<structure::project::Project>         project_;
  utils::QObjectUniquePtr<undo::UndoStack>             undo_stack_;
  std::unique_ptr<test_helpers::TestProjectOperations> operations_;
  operations::CallerId                                 caller_;
  dsp::AudioEngine *                                   engine_{};
  dsp::Transport *                                     transport_{};
};

// A routing edit pushed while the cycles run pauses nothing: the
// transport keeps rolling, the publish prepares the new track, and the
// drain of the event loop releases the processor of a removed track
TEST_F (ProjectGraphChangeTest, RoutingEditsRunWithoutAPauseWhileCyclesRun)
{
  const auto count_before = track_count ();

  auto * track = add_audio_track ();
  ASSERT_NE (track, nullptr);
  // The edit published the graph with the new track prepared, and the
  // transport kept rolling
  EXPECT_EQ (track_count (), count_before + 1);
  EXPECT_TRUE (processor_is_prepared (*track));
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);
  EXPECT_TRUE (wait_for_blocks (2));

  ASSERT_TRUE (remove_track (*track));
  EXPECT_EQ (track_count (), count_before);
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);
  // The installed graph still holds the track's processor prepared
  EXPECT_TRUE (processor_is_prepared (*track));

  // The audio thread installs the published graph, and the drain that the
  // publish posted releases the processor: it left the graph
  EXPECT_TRUE (QTest::qWaitFor ([&] () {
    return !processor_is_prepared (*track);
  }));
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);

  // The undo publishes the graph with the track again
  EXPECT_TRUE (undo_stack_->undo ());
  EXPECT_EQ (track_count (), count_before + 1);
  EXPECT_TRUE (processor_is_prepared (*track));
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);

  EXPECT_TRUE (undo_stack_->redo ());
  EXPECT_EQ (track_count (), count_before);
  EXPECT_TRUE (QTest::qWaitFor ([&] () {
    return !processor_is_prepared (*track);
  }));
}

// A plugin that joins the project while the cycles run is hosted by the
// published graph, and its removal and the undo of the removal pause
// nothing
TEST_F (ProjectGraphChangeTest, PluginAddedAndRemovedWhileCyclesRun)
{
  auto descriptor = test_helpers::find_test_clap_plugin_by_name ("Test Synth");
  ASSERT_NE (descriptor, nullptr);
  // plugin.add finds the plugin in the catalog of the session
  plugin_catalog_->add_descriptor (utils::clone_unique (*descriptor));

  std::string plugin_uuid;
  operations_->add_plugin (
    *descriptor, [&plugin_uuid] (plugins::PluginUuidReference plugin) {
      plugin_uuid = std::string (
        utils::Utf8String::from_qstring (
          type_safe::get (plugin.id ()).toString (QUuid::WithoutBraces))
          .view ());
    });
  // The plugin instantiates in a job that ends with the edit
  ASSERT_TRUE (QTest::qWaitFor ([&] () { return !plugin_uuid.empty (); }));
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);
  EXPECT_TRUE (wait_for_blocks (2));

  const auto report = dispatch (
    OperationId{
      "plugin", "remove"
  },
    { { "plugins", nlohmann::json::array ({ plugin_uuid }) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);

  EXPECT_TRUE (undo_stack_->undo ());
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);
  EXPECT_TRUE (wait_for_blocks (2));
}

// A change of the base tempo while the cycles run pauses nothing: the
// transport keeps rolling, and its undo does the same
TEST_F (ProjectGraphChangeTest, ATempoEditWhileCyclesRunKeepsTheRoll)
{
  EXPECT_TRUE (wait_for_blocks (2));

  const auto report = dispatch (
    OperationId{
      "tempo", "set_base_bpm"
  },
    { { "bpm", 140.0 } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_DOUBLE_EQ (project_->getTempoMap ()->baseBpm (), 140.0);
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);
  EXPECT_TRUE (wait_for_blocks (2));
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);

  EXPECT_TRUE (undo_stack_->undo ());
  EXPECT_DOUBLE_EQ (project_->getTempoMap ()->baseBpm (), 120.0);
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);
  EXPECT_TRUE (wait_for_blocks (2));
}

// A tempo event that is added, changed and removed while the cycles run
// pauses nothing, and neither do the undos
TEST_F (
  ProjectGraphChangeTest,
  ATempoEventAddedSetAndRemovedWhileCyclesRunKeepsTheRoll)
{
  EXPECT_TRUE (wait_for_blocks (2));

  const auto added = dispatch (
    OperationId{
      "tempo", "add"
  },
    { { "ticks", 1920 }, { "bpm", 150.0 }, { "curve_type", "Constant" } });
  ASSERT_TRUE (added.applied ()) << added.message;
  const auto event_uuid = added.result.at ("tempo").get<std::string> ();
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);
  const auto &map = project_->getTempoMap ()->get_tempo_map ();
  ASSERT_EQ (map.tempo_events ().size (), 1u);
  EXPECT_DOUBLE_EQ (map.tempo_events ()[0].bpm.in (units::bpm), 150.0);

  const auto set = dispatch (
    OperationId{
      "tempo", "set_tempo"
  },
    { { "tempo_event", event_uuid }, { "bpm", 160.0 } });
  ASSERT_TRUE (set.applied ()) << set.message;
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);
  ASSERT_EQ (map.tempo_events ().size (), 1u);
  EXPECT_DOUBLE_EQ (map.tempo_events ()[0].bpm.in (units::bpm), 160.0);

  const auto removed = dispatch (
    OperationId{
      "arranger", "remove"
  },
    { { "objects", nlohmann::json::array ({ event_uuid }) } });
  ASSERT_TRUE (removed.applied ()) << removed.message;
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);
  EXPECT_EQ (map.tempo_events ().size (), 0u);
  EXPECT_TRUE (wait_for_blocks (2));

  // The removal, the change and the addition are undone
  for (const auto undo_index : std::views::iota (0, 3))
    {
      ASSERT_TRUE (undo_stack_->undo ());
      EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);
      // The first two undos give the event back, the last one removes it
      const auto expected_count = undo_index < 2 ? 1u : 0u;
      ASSERT_EQ (map.tempo_events ().size (), expected_count);
      if (undo_index < 2)
        {
          const auto expected_bpm = undo_index == 0 ? 160.0 : 150.0;
          EXPECT_DOUBLE_EQ (
            map.tempo_events ()[0].bpm.in (units::bpm), expected_bpm);
        }
    }
  EXPECT_TRUE (wait_for_blocks (2));
}

/** A command of the test that declares the pause and the rebuild. */
class PausingAndRebuildingCommand final : public commands::Command
{
public:
  PausingAndRebuildingCommand ()
      : Command (
          QStringLiteral ("Pausing and rebuilding"),
          EngineRequirement::PauseProcessingAndRebuildGraph)
  {
  }

  void undo () override { }
  void redo () override { }
};

// A command that declares the pause and the rebuild runs in a pause: the
// transport holds a roll request and rolls again, and its undo does the
// same
TEST_F (ProjectGraphChangeTest, ACommandThatPausesAndRebuildsResumesTheRoll)
{
  EXPECT_TRUE (wait_for_blocks (2));

  ASSERT_TRUE (
    undo_stack_->push (std::make_unique<PausingAndRebuildingCommand> ()));
  EXPECT_EQ (
    transport_->playState (), dsp::ITransport::PlayState::RollRequested);
  EXPECT_TRUE (QTest::qWaitFor ([this] () {
    return transport_->isRolling ();
  }));

  EXPECT_TRUE (undo_stack_->undo ());
  EXPECT_EQ (
    transport_->playState (), dsp::ITransport::PlayState::RollRequested);
  EXPECT_TRUE (QTest::qWaitFor ([this] () {
    return transport_->isRolling ();
  }));
  EXPECT_TRUE (wait_for_blocks (2));
}

// The undo of a transaction that changed the tempo and added a track
// pauses nothing: the transport keeps rolling, and the drain releases
// the processor of the track that left the graph
TEST_F (
  ProjectGraphChangeTest,
  TransactionWithATempoAndARoutingEditUndoesWithoutAPause)
{
  const auto count_before = track_count ();

  const auto begun = dispatch (
    OperationId{
      "transaction", "begin"
  },
    { { "label", "Tempo and track" } });
  ASSERT_TRUE (begun.applied ()) << begun.message;
  const auto transaction_id = begun.result.at ("id").get<std::string> ();

  // The tempo change pauses nothing, and adding a track publishes a
  // graph
  const auto tempo = dispatch (
    OperationId{
      "tempo", "set_base_bpm"
  },
    { { "bpm", 150.0 } });
  ASSERT_TRUE (tempo.applied ()) << tempo.message;
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);
  auto * track = add_audio_track ();
  ASSERT_NE (track, nullptr);
  EXPECT_TRUE (processor_is_prepared (*track));
  const auto committed = dispatch (
    OperationId{
      "transaction", "commit"
  },
    { { "id", transaction_id } });
  ASSERT_TRUE (committed.applied ()) << committed.message;
  EXPECT_EQ (track_count (), count_before + 1);
  EXPECT_TRUE (wait_for_blocks (2));

  // The undo publishes the graph without the track; the drain releases
  // the processor once a cycle installed that graph
  EXPECT_TRUE (undo_stack_->undo ());
  EXPECT_EQ (track_count (), count_before);
  EXPECT_DOUBLE_EQ (project_->getTempoMap ()->baseBpm (), 120.0);
  EXPECT_EQ (transport_->playState (), dsp::ITransport::PlayState::Rolling);
  EXPECT_TRUE (QTest::qWaitFor ([&] () {
    return !processor_is_prepared (*track);
  }));
  EXPECT_TRUE (wait_for_blocks (2));
}

// The requester of the undo stack runs an action that needs no
// cooperation, and drops one with a requirement the engine does not know
TEST_F (ProjectGraphChangeTest, RequesterRunsAnActionWithoutARequirement)
{
  auto       requester = undo::make_engine_cooperation_requester (*engine_);
  const auto run =
    [&requester] (commands::Command::EngineRequirement requirement) {
      bool ran = false;
      requester ([&ran] () { ran = true; }, requirement);
      return ran;
    };

  EXPECT_TRUE (run (commands::Command::EngineRequirement::None));
  EXPECT_FALSE (run (static_cast<commands::Command::EngineRequirement> (7)));
}

} // namespace
} // namespace zrythm
