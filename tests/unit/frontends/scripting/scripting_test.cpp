// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "dsp/transport.h"
#include "frontends/scripting/registry_bridge.h"
#include "frontends/scripting/script_service.h"
#include "frontends/scripting/script_watchdog.h"
#include "structure/project/port_connections_manager.h"
#include "structure/tracks/channel_send_routing.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/track_routing.h"
#include "structure/tracks/tracklist.h"
#include "undo/journal.h"
#include "undo/undo_stack.h"
#include "utils/composite_object_registry.h"
#include "utils/io_utils.h"
#include "utils/object_registry.h"
#include "utils/utf8_string.h"

#include <QJSEngine>
#include <QStringList>
#include <QTest>
#include <QTimer>

#include "helpers/scoped_qcoreapplication.h"

#include "operations/builtin_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include "operations/operation_report_json.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::frontends::scripting
{

/** @p script with each "@id@" replaced by @p uuid. */
std::string
fill_track_id (std::string script, const std::string &uuid)
{
  constexpr std::string_view marker = "@id@";
  for (
    auto pos = script.find (marker); pos != std::string::npos;
    pos = script.find (marker))
    {
      script.replace (pos, marker.size (), uuid);
    }
  return script;
}

class ScriptingTest
    : public ::testing::Test,
      public test_helpers::ScopedQCoreApplication
{
protected:
  void SetUp () override
  {
    singleton_tracks_ = std::make_unique<structure::tracks::SingletonTracks> ();
    track_collection_ =
      std::make_unique<structure::tracks::TrackCollection> (registry_);
    track_routing_ =
      std::make_unique<structure::tracks::TrackRouting> (registry_);
    channel_send_routing_ = std::make_unique<
      structure::tracks::ChannelSendRouting> (*track_collection_);

    structure::tracks::FinalTrackDependencies factory_deps = {
      tempo_map_wrapper_,
      registry_,
      soloed_tracks_exist_getter_,
      {},
    };
    track_factory_ = std::make_unique<structure::tracks::TrackFactory> (
      [factory_deps] () -> structure::tracks::FinalTrackDependencies {
        return factory_deps;
      });

    undo_stack_ = std::make_unique<undo::UndoStack> (
      [] (utils::InplaceCallback callback, bool) { callback (); });
    undo_stack_->set_journal_callback ([this] (const undo::JournalEntry &entry) {
      journal_entries_.push_back (entry);
    });

    for (
      const auto type :
      { structure::tracks::Track::Type::Master,
        structure::tracks::Track::Type::Chord,
        structure::tracks::Track::Type::Marker })
      {
        auto ref = track_factory_->create_empty_track (type);
        switch (type)
          {
          case structure::tracks::Track::Type::Master:
            singleton_tracks_->setMasterTrack (
              ref.get_object_as<structure::tracks::MasterTrack> ());
            break;
          case structure::tracks::Track::Type::Chord:
            singleton_tracks_->setChordTrack (
              ref.get_object_as<structure::tracks::ChordTrack> ());
            break;
          case structure::tracks::Track::Type::Marker:
            singleton_tracks_->setMarkerTrack (
              ref.get_object_as<structure::tracks::MarkerTrack> ());
            break;
          default:
            break;
          }
        track_collection_->add_track (ref);
      }

    transport_config_ = {
      .return_to_cue_on_pause_ = [] { return false; },
      .metronome_countin_bars_ = [] { return 0; },
      .recording_preroll_bars_ = [] { return 0; },
    };
    transport_ =
      std::make_unique<dsp::Transport> (tempo_map_wrapper_, transport_config_);

    port_connections_manager_ =
      std::make_unique<structure::project::PortConnectionsManager> ();
    environment_ = std::make_unique<operations::OperationEnvironment> (
      composite_registry_, registry_, *undo_stack_, *track_collection_,
      *track_factory_, *track_routing_, *channel_send_routing_,
      *singleton_tracks_, *port_connections_manager_, transport_.get (),
      operations::SessionHooks{
        .status_message_sink = [this] (const utils::Utf8String &message) {
          messages_.push_back (message);
        } });

    operations::register_builtin_operations (operation_registry_);
    dispatcher_ = std::make_unique<operations::OperationDispatcher> (
      operation_registry_, *environment_);
    service_ = std::make_unique<ScriptService> ();
  }

  structure::tracks::Track * add_audio_track ()
  {
    auto ref =
      track_factory_->create_empty_track<structure::tracks::AudioTrack> ();
    auto * track = ref.get ();
    track_collection_->add_track (ref);
    return track;
  }

  /** Runs @p script against the session of the fixture. */
  ScriptRunResult run (std::string_view script)
  {
    return service_->run (*dispatcher_, script, "test.js");
  }

  /** Runs @p script with "@id@" replaced by @p uuid. */
  ScriptRunResult run_for (std::string_view script, const std::string &uuid)
  {
    return run (fill_track_id (std::string (script), uuid));
  }

  /** The JSON that the script sent with zrythm.app.notify. */
  nlohmann::json notified_json () const
  {
    EXPECT_EQ (messages_.size (), 1);
    return nlohmann::json::parse (std::string (messages_.front ().view ()));
  }

  std::string uuid_of (const structure::tracks::Track &track) const
  {
    return std::string (
      utils::Utf8String::from_qstring (
        type_safe::get (track.get_uuid ()).toString (QUuid::WithoutBraces))
        .view ());
  }

  /** The kinds of the journal entries, oldest first. */
  std::vector<undo::JournalEntryKind> journal_kinds () const
  {
    return journal_entries_
           | std::views::transform ([] (const undo::JournalEntry &entry) {
               return entry.kind;
             })
           | std::ranges::to<std::vector> ();
  }

  dsp::TempoMap         tempo_map_{ units::sample_rate (44100.0) };
  dsp::TempoMapWrapper  tempo_map_wrapper_{ tempo_map_ };
  utils::ObjectRegistry registry_;
  utils::ObjectRegistry app_registry_;
  utils::CompositeObjectRegistry composite_registry_{ registry_, app_registry_ };
  structure::tracks::SoloedTracksExistGetter soloed_tracks_exist_getter_ = { [] {
    return false;
  } };

  std::unique_ptr<structure::tracks::SingletonTracks>    singleton_tracks_;
  std::unique_ptr<structure::tracks::TrackCollection>    track_collection_;
  std::unique_ptr<structure::tracks::TrackRouting>       track_routing_;
  std::unique_ptr<structure::tracks::ChannelSendRouting> channel_send_routing_;
  std::unique_ptr<structure::tracks::TrackFactory>       track_factory_;
  std::unique_ptr<structure::project::PortConnectionsManager>
                                                    port_connections_manager_;
  std::unique_ptr<undo::UndoStack>                  undo_stack_;
  dsp::Transport::ConfigProvider                    transport_config_;
  std::unique_ptr<dsp::Transport>                   transport_;
  std::unique_ptr<operations::OperationEnvironment> environment_;
  operations::OperationRegistry                     operation_registry_;
  std::unique_ptr<operations::OperationDispatcher>  dispatcher_;

  /** The journal entries of the fixture's undo stack, oldest first. */
  std::vector<undo::JournalEntry> journal_entries_;

  /** The messages the scripts sent with zrythm.app.notify. */
  std::vector<utils::Utf8String> messages_;

  /** Declared last: its watchdog thread ends before the state it ran against. */
  std::unique_ptr<ScriptService> service_;
};

// ============================================================================
// Edits
// ============================================================================

TEST_F (ScriptingTest, ScriptEditEntersTheUndoHistoryAndTheJournal)
{
  auto *     track = add_audio_track ();
  const auto original_name = track->name ();
  const auto uuid = uuid_of (*track);

  // renames the track through an operation, checks what it sees, undoes
  const auto result = run_for (
    R"js(
    (function () {
      function name_of (uuid) {
        return zrythm.track.list ().result.items.find (
          item => item.uuid === uuid).name;
      }
      const before = name_of ("@id@");
      const revision = zrythm.track.list ().revision_after;
      const edited = zrythm.track.set_name (
        { track: "@id@", new_name: "Intro" }, revision);
      if (edited.status !== "applied")
        throw new Error ("the edit was refused: " + edited.message);
      const after_edit = name_of ("@id@");
      const undone = zrythm.history.undo (edited.revision_after);
      if (undone.status !== "applied")
        throw new Error ("the undo was refused: " + undone.message);
      zrythm.app.notify ({
        message: [ before, after_edit, name_of ("@id@"), undone.result.undone ]
                  .join ("|")
      });
    }) ()
  )js",
    uuid);

  ASSERT_EQ (result.outcome, ScriptOutcome::Completed) << result.message;
  ASSERT_EQ (messages_.size (), 1);
  EXPECT_EQ (
    std::string (messages_.front ().view ()),
    std::string (utils::Utf8String::from_qstring (original_name).view ())
      + "|Intro|"
      + std::string (utils::Utf8String::from_qstring (original_name).view ())
      + "|Rename Track");

  // the edit was one history step, and the undo moved back over it
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->index (), 0);
  EXPECT_EQ (track->name (), original_name);
  // the journal holds the push and the undo
  ASSERT_EQ (journal_entries_.size (), 2);
  EXPECT_EQ (
    journal_kinds (),
    (std::vector<undo::JournalEntryKind>{
      undo::JournalEntryKind::Push, undo::JournalEntryKind::Undo }));
  EXPECT_EQ (journal_entries_.at (0).command_texts.front (), "Rename Track");
  EXPECT_EQ (journal_entries_.at (1).command_texts.front (), "Rename Track");
  EXPECT_GT (journal_entries_.at (1).revision, journal_entries_.at (0).revision);
}

TEST_F (ScriptingTest, ScriptEditNeedsTheCurrentRevision)
{
  auto *     track = add_audio_track ();
  const auto original_name = track->name ();

  const auto result = run_for (
    R"js(
    (function () {
      const missing = zrythm.track.set_name (
        { track: "@id@", new_name: "No revision" });
      const current = zrythm.track.list ().revision_after;
      const stale = zrythm.track.set_name (
        { track: "@id@", new_name: "Stale" }, current + 1);
      const redo = zrythm.history.redo ();
      zrythm.app.notify ({ message: JSON.stringify ([ missing, stale, redo ]) });
    }) ()
  )js",
    uuid_of (*track));

  ASSERT_EQ (result.outcome, ScriptOutcome::Completed) << result.message;
  const auto reports = notified_json ();
  ASSERT_EQ (reports.size (), 3);
  for (const auto &report : reports)
    {
      EXPECT_EQ (report.at ("status"), "refused") << report.dump ();
    }
  EXPECT_EQ (reports.at (0).at ("refusal_kind"), "missing_revision");
  EXPECT_EQ (reports.at (1).at ("refusal_kind"), "stale_revision");
  // a history step without a revision is refused before anything moves
  EXPECT_EQ (reports.at (2).at ("refusal_kind"), "missing_revision");

  // nothing moved: each refusal names the current revision
  EXPECT_EQ (reports.at (0).at ("revision_after"), 0);
  EXPECT_EQ (reports.at (1).at ("revision_after"), 0);
  EXPECT_TRUE (journal_entries_.empty ());
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_EQ (track->name (), original_name);
}

// ============================================================================
// Interruption
// ============================================================================

TEST_F (ScriptingTest, NonTerminatingScriptIsInterruptedAndTheEventLoopRunsAfter)
{
  service_->set_timeout (std::chrono::milliseconds{ 200 });
  const auto start = std::chrono::steady_clock::now ();

  const auto result = run ("while (true) {}");

  const auto elapsed = std::chrono::steady_clock::now () - start;
  ASSERT_EQ (result.outcome, ScriptOutcome::Interrupted);
  EXPECT_NE (result.message.find ("200"), std::string::npos);
  // the interrupt ends the loop well before any outer limit would
  EXPECT_LT (elapsed, std::chrono::seconds{ 10 }) << "the script kept running";

  // the thread processes events again
  bool ran = false;
  QTimer::singleShot (0, [&ran] { ran = true; });
  EXPECT_TRUE (QTest::qWaitFor ([&ran] { return ran; }));

  // a later script runs as before
  EXPECT_EQ (run ("1 + 1").outcome, ScriptOutcome::Completed);
}

TEST_F (ScriptingTest, WatchdogInterruptsEachRunThatReachesItsDeadline)
{
  // A deadline no run of this test reaches, and a short one
  constexpr auto kOutOfReach = std::chrono::hours{ 1 };
  constexpr auto kShort = std::chrono::milliseconds{ 100 };
  QJSEngine      engine;
  ScriptWatchdog watchdog;

  // a run that ends before the deadline is not interrupted
  watchdog.set_timeout (kOutOfReach);
  const auto quick = watchdog.evaluate (
    engine, QStringLiteral ("21 * 2"), QStringLiteral ("t.js"));
  EXPECT_EQ (quick.result.toInt (), 42);
  EXPECT_FALSE (quick.interrupted);

  // a run that reaches the deadline is interrupted, and the engine
  // accepts scripts again afterwards
  watchdog.set_timeout (kShort);
  const auto endless = watchdog.evaluate (
    engine, QStringLiteral ("while (true) {}"), QStringLiteral ("t.js"));
  EXPECT_TRUE (endless.interrupted);

  // the run armed at once is watched too
  const auto next = watchdog.evaluate (
    engine, QStringLiteral ("while (true) {}"), QStringLiteral ("t.js"));
  EXPECT_TRUE (next.interrupted);

  // a run armed right after a short one keeps its own deadline: it is
  // interrupted no earlier than its timeout after it started
  watchdog.set_timeout (kOutOfReach);
  const auto short_run = watchdog.evaluate (
    engine, QStringLiteral ("1 + 1"), QStringLiteral ("t.js"));
  EXPECT_FALSE (short_run.interrupted);
  watchdog.set_timeout (kShort);
  const auto start = std::chrono::steady_clock::now ();
  const auto later = watchdog.evaluate (
    engine, QStringLiteral ("while (true) {}"), QStringLiteral ("t.js"));
  EXPECT_TRUE (later.interrupted);
  const auto elapsed = std::chrono::steady_clock::now () - start;
  EXPECT_GE (
    std::chrono::duration_cast<std::chrono::milliseconds> (elapsed).count (),
    kShort.count ());
}

// ============================================================================
// The script surface
// ============================================================================

/**
 * The names of the properties of the global object of @p engine, sorted.
 *
 * The engine defines no globalThis binding, so the script receives the
 * global object as an argument.
 */
static QStringList
global_names (QJSEngine &engine)
{
  return engine
    .evaluate (QStringLiteral (
      "(function (global) { return Object.getOwnPropertyNames (global).sort ().join ('\\n') })"))
    .call ({ engine.globalObject () })
    .toString ()
    .split (u'\n');
}

TEST_F (ScriptingTest, ScriptSeesOnlyTheZrythmObject)
{
  QJSEngine bare;
  QJSEngine bridged;
  install_registry_bridge (bridged, operation_registry_, *dispatcher_);

  // the bridge adds one name to the global object and leaves the rest
  auto names = global_names (bridged);
  for (const auto &name : global_names (bare))
    {
      names.removeOne (name);
    }
  EXPECT_EQ (names, QStringList{ QStringLiteral ("zrythm") });

  // no path leads to a model object, and a report is plain data
  const auto probes =
    bridged
      .evaluate (QStringLiteral (R"js(
    (function (global) {
      const report = zrythm.track.list ();
      const absent = [
        "project", "session", "track", "undoStack", "tracklist", "bridge"
      ].every (name => typeof global[name] === "undefined");
      return [
        absent,
        Object.getPrototypeOf (report) === Object.prototype,
        Object.getPrototypeOf (zrythm) === Object.prototype,
        Object.getPrototypeOf (report.result.items) === Array.prototype,
        report.result.items.every (
          item => Object.getPrototypeOf (item) === Object.prototype)
      ];
    })
  )js"))
      .call ({ bridged.globalObject () });
  for (const auto index : { 0, 1, 2, 3, 4 })
    {
      EXPECT_TRUE (probes.property (index).toBool ()) << index;
    }
}

TEST_F (ScriptingTest, BridgeMatchesTheRegistry)
{
  QJSEngine engine;
  install_registry_bridge (engine, operation_registry_, *dispatcher_);

  // every operation is a function at its group and function
  std::set<std::string> written_ids;
  for (const auto &operation : operation_registry_.operations ())
    {
      const auto path =
        utils::Utf8String::from_utf8_encoded_string (operation.id ().to_string ())
          .to_qstring ();
      const auto type =
        engine.evaluate (QStringLiteral ("typeof zrythm.%1").arg (path));
      EXPECT_EQ (type.toString (), QStringLiteral ("function"))
        << operation.id ().to_string ();
      written_ids.insert (operation.id ().to_string ());
    }

  // every function under zrythm belongs to an operation
  const auto groups =
    engine.evaluate (QStringLiteral ("Object.keys (zrythm)")).toVariant ();
  for (const auto &group : groups.toStringList ())
    {
      if (group == QStringLiteral ("call"))
        continue;
      const auto functions =
        engine.evaluate (QStringLiteral ("Object.keys (zrythm.%1)").arg (group))
          .toVariant ();
      for (const auto &function : functions.toStringList ())
        {
          EXPECT_TRUE (written_ids.contains (
            utils::Utf8String::from_qstring (group + u'.' + function).str ()))
            << utils::Utf8String::from_qstring (group + u'.' + function).view ();
        }
    }
  EXPECT_EQ (
    engine.evaluate (QStringLiteral ("typeof zrythm.call")).toString (),
    QStringLiteral ("function"));
}

TEST_F (ScriptingTest, ReportsAreThePlainOperationReports)
{
  QJSEngine engine;
  install_registry_bridge (engine, operation_registry_, *dispatcher_);

  // the report a script receives equals the report the dispatcher builds
  const auto script_report = engine.evaluate (QStringLiteral (
    R"js(JSON.stringify (zrythm.transport.set_play_state ({ state: "Rolling" })))js"));
  const auto report = dispatcher_->dispatch (
    operations::OperationId{
      "transport", "set_play_state"
  },
    nlohmann::json{ { "state", "Rolling" } });
  EXPECT_EQ (
    nlohmann::json::parse (
      utils::Utf8String::from_qstring (script_report.toString ()).str ()),
    operations::report_to_json (report));
}

TEST_F (ScriptingTest, MisusedArgumentsThrowAndAnUnknownOperationFails)
{
  const auto result = run_for (
    R"js(
    (function () {
      const caught = [];
      function attempt (call) {
        try {
          call ();
        } catch (error) {
          caught.push (error.name + ": " + error.message);
        }
      }
      const cyclic = {};
      cyclic.self = cyclic;
      attempt (() => zrythm.track.set_name ("not an object", 0));
      attempt (() => zrythm.track.set_name (() => 1, 0));
      attempt (() => zrythm.track.set_name (cyclic, 0));
      attempt (() => zrythm.track.set_name ({ track: "@id@" }, "5"));
      attempt (() => zrythm.track.set_name ({ track: "@id@" }, 1.5));
      attempt (() => zrythm.track.set_name ({ track: "@id@" }, -1));
      attempt (() => zrythm.call ("tracklist", {}, 0));
      const unknown = zrythm.call ("track.does_not_exist", {}, 0);
      const nested = zrythm.call ("a.b.c", {}, 0);
      zrythm.app.notify ({ message: JSON.stringify ([ caught, unknown, nested ]) });
    }) ()
  )js",
    uuid_of (*add_audio_track ()));

  ASSERT_EQ (result.outcome, ScriptOutcome::Completed) << result.message;
  const auto answer = notified_json ();
  const auto caught = answer.at (0).get<std::vector<std::string>> ();
  ASSERT_EQ (caught.size (), 7);
  // every misuse throws a type error
  for (const auto &error : caught)
    {
      EXPECT_EQ (error.rfind ("TypeError: ", 0), 0) << error;
    }
  // the reasons reach the script: what the value lacks, what
  // JSON.stringify said, and how an id is written
  EXPECT_NE (caught.at (1).find ("cannot be sent"), std::string::npos);
  EXPECT_NE (caught.at (2).find ("circular"), std::string::npos);
  EXPECT_EQ (caught.at (2).find ("TypeError: TypeError"), std::string::npos);
  EXPECT_NE (caught.at (6).find ("group.function"), std::string::npos);
  // an id of the right form that names no operation gives an error report
  EXPECT_EQ (answer.at (1).at ("status"), "error");
  EXPECT_NE (
    answer.at (1).at ("message").get<std::string> ().find ("unknown operation"),
    std::string::npos);
  EXPECT_EQ (
    answer.at (2).at ("message").get<std::string> (),
    "unknown operation 'a.b.c'");
  // no misuse reached the undo stack
  EXPECT_TRUE (journal_entries_.empty ());
}

// ============================================================================
// Outcomes
// ============================================================================

TEST_F (ScriptingTest, ScriptErrorsReportTheLineAndTheMessage)
{
  const auto thrown = run ("\n\nthrow new Error (\"boom\")");
  ASSERT_EQ (thrown.outcome, ScriptOutcome::Failed);
  EXPECT_NE (thrown.message.find ("boom"), std::string::npos);
  EXPECT_EQ (thrown.line, 3);

  const auto syntax = run ("const x = ;");
  ASSERT_EQ (syntax.outcome, ScriptOutcome::Failed);
  EXPECT_EQ (syntax.line, 1);

  // a value the script throws without an Error is reported as well
  const auto value = run ("throw 42");
  ASSERT_EQ (value.outcome, ScriptOutcome::Failed);
  EXPECT_NE (value.message.find ("42"), std::string::npos);

  // a syntax error the parser reports without a position has no line
  const auto unlocated = run ("function(a) { return a; }");
  ASSERT_EQ (unlocated.outcome, ScriptOutcome::Failed);
  EXPECT_EQ (unlocated.line, 0);

  // a script whose last value is an Error object ran to its end
  EXPECT_EQ (
    run ("new Error (\"not thrown\")").outcome, ScriptOutcome::Completed);
  EXPECT_EQ (
    run ("try { throw new Error (\"caught\"); } catch (e) { e }").outcome,
    ScriptOutcome::Completed);
}

TEST_F (ScriptingTest, ScriptFileIsReadOrReported)
{
  const auto tmp_dir = utils::io::make_tmp_dir ();
  const auto dir = utils::Utf8String::from_qstring (tmp_dir->path ()).to_path ();

  const auto script_file = dir / "rename.js";
  auto *     track = add_audio_track ();
  const auto script = fill_track_id (
    R"js(
    const revision = zrythm.track.list ().revision_after;
    zrythm.track.set_name ({ track: "@id@", new_name: "From a file" }, revision);
  )js",
    uuid_of (*track));
  const auto script_text = utils::Utf8String::from_utf8_encoded_string (script);
  utils::io::set_file_contents (
    script_file, script_text.c_str (), script_text.view ().size ());

  const auto result = service_->run_file (*dispatcher_, script_file);
  ASSERT_EQ (result.outcome, ScriptOutcome::Completed) << result.message;
  EXPECT_EQ (track->name (), QString ("From a file"));
  EXPECT_NE (
    result.describe (script_file).find ("ran to its end"), std::string::npos);

  // a file that does not exist
  const auto missing_file = dir / "missing.js";
  const auto missing = service_->run_file (*dispatcher_, missing_file);
  ASSERT_EQ (missing.outcome, ScriptOutcome::NotRead);
  EXPECT_FALSE (missing.message.empty ());
  EXPECT_NE (
    missing.describe (missing_file).find ("missing.js"), std::string::npos);

  // a file that is not UTF-8 text
  const auto        binary_file = dir / "binary.js";
  const std::string bytes ("\xff\xfe\x00\x01", 4);
  utils::io::set_file_contents (binary_file, bytes.data (), bytes.size ());
  const auto binary = service_->run_file (*dispatcher_, binary_file);
  ASSERT_EQ (binary.outcome, ScriptOutcome::NotRead);
  EXPECT_NE (binary.message.find ("UTF-8"), std::string::npos);
}

TEST_F (ScriptingTest, RunResultsDescribeEachOutcome)
{
  const std::filesystem::path file =
    std::filesystem::path ("scripts") / "demo.js";

  const ScriptRunResult completed;
  EXPECT_NE (completed.describe (file).find ("demo.js"), std::string::npos);
  EXPECT_NE (
    completed.describe (file).find ("ran to its end"), std::string::npos);

  const ScriptRunResult failed{ ScriptOutcome::Failed, "boom", 7 };
  const auto            failure = failed.describe (file);
  EXPECT_NE (failure.find ("line 7"), std::string::npos);
  EXPECT_NE (failure.find ("boom"), std::string::npos);

  const ScriptRunResult interrupted{ ScriptOutcome::Interrupted, "too long" };
  EXPECT_NE (interrupted.describe (file).find ("stopped"), std::string::npos);

  const ScriptRunResult not_read{ ScriptOutcome::NotRead, "missing" };
  EXPECT_NE (
    not_read.describe (file).find ("could not be read"), std::string::npos);
}

} // namespace zrythm::frontends::scripting
