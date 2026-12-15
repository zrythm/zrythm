// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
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

#include <QCoreApplication>
#include <QJSEngine>
#include <QObject>
#include <QPromise>
#include <QStringList>
#include <QTest>
#include <QTimer>

#include "helpers/arranger_object_parts.h"
#include "helpers/job_helpers.h"
#include "helpers/scoped_qcoreapplication.h"

#include "operations/builtin_operations.h"
#include "operations/job.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include "operations/operation_report_json.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::frontends::scripting
{

/** @p script with each @p marker replaced by @p value. */
std::string
replace_marker (
  std::string      script,
  std::string_view marker,
  std::string_view value)
{
  for (
    auto pos = script.find (marker); pos != std::string::npos;
    pos = script.find (marker))
    {
      script.replace (pos, marker.size (), value);
    }
  return script;
}

/** @p script with each "@id@" replaced by @p uuid. */
std::string
fill_track_id (std::string script, const std::string &uuid)
{
  return replace_marker (std::move (script), "@id@", uuid);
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
    arranger_parts_ = std::make_unique<test_helpers::ArrangerObjectParts> (
      tempo_map_wrapper_, registry_, *track_collection_);
    environment_ = std::make_unique<operations::OperationEnvironment> (
      composite_registry_, registry_, *undo_stack_, *track_collection_,
      *track_factory_, *track_routing_, *channel_send_routing_,
      *singleton_tracks_, *port_connections_manager_,
      arranger_parts_->arranger_object_factory (),
      arranger_parts_->tempo_object_manager (), tempo_map_wrapper_,
      arranger_parts_->scenes (), transport_.get (),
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

  /**
   * Starts @p script against the session of the fixture and returns at
   * once. The run goes on while the event loop runs.
   */
  void start (std::string_view script)
  {
    result_.reset ();
    service_->run (
      *dispatcher_, script, "test.js",
      [this] (ScriptRunResult result) { result_ = result; });
  }

  /** Waits until the run that started ended and returns how it ended. */
  ScriptRunResult wait_for_end ()
  {
    const auto ended =
      QTest::qWaitFor ([this] { return result_.has_value (); }, 30000);
    EXPECT_TRUE (ended) << "the run did not report its end";
    return result_.value_or (
      ScriptRunResult{
        ScriptOutcome::Interrupted, "the run reported no result", 0 });
  }

  /** Runs @p script against the session of the fixture. */
  ScriptRunResult run (std::string_view script)
  {
    start (script);
    return wait_for_end ();
  }

  /** Runs @p script with "@id@" replaced by @p uuid. */
  ScriptRunResult run_for (std::string_view script, const std::string &uuid)
  {
    return run (fill_track_id (std::string (script), uuid));
  }

  /** Runs the script file @p file against the session of the fixture. */
  ScriptRunResult run_file (const std::filesystem::path &file)
  {
    result_.reset ();
    service_->run_file (*dispatcher_, file, [this] (ScriptRunResult result) {
      result_ = result;
    });
    return wait_for_end ();
  }

  /** The JSON that the script sent with zrythm.app.notify. */
  nlohmann::json notified_json () const
  {
    EXPECT_EQ (messages_.size (), 1);
    return nlohmann::json::parse (std::string (messages_.front ().view ()));
  }

  static std::string uuid_of (const structure::tracks::Track &track)
  {
    return std::string (
      utils::Utf8String::from_qstring (
        type_safe::get (track.get_uuid ()).toString (QUuid::WithoutBraces))
        .view ());
  }

  /** The report an operation that started a job returns. */
  static operations::OperationReport started_report ()
  {
    operations::OperationReport report;
    report.status = operations::OperationStatus::Applied;
    report.result = {
      { "path", "/projects/saved" }
    };
    return report;
  }

  /**
   * Starts a job of the fixture whose end the test decides with
   * end_with_success (), end_with_failure () or end_with_cancel (), and
   * returns the id of the job.
   */
  std::string start_job ()
  {
    auto promise = std::make_shared<QPromise<QString>> ();
    promise->start ();
    job_promises_.push_back (std::move (promise));
    const auto job = environment_->jobs ().start (
      operations::OperationId{ "project", "save" }, started_report (),
      job_promises_.back ()->future ());
    return job.id;
  }

  /** Ends the work of the job @p index started with the way work that
   * succeeded ends. */
  void end_with_success (std::size_t index = 0)
  {
    job_promises_.at (index)->addResult (QStringLiteral ("/projects/saved"));
    job_promises_.at (index)->finish ();
  }

  /** Ends the work of the job @p index the way work that failed with
   * @p error ends. */
  void end_with_failure (const char * error, std::size_t index = 0)
  {
    job_promises_.at (index)->setException (
      std::make_exception_ptr (std::runtime_error (error)));
    job_promises_.at (index)->finish ();
  }

  /** Ends the work of the job @p index the way work that was canceled
   * ends. */
  void end_with_cancel (std::size_t index = 0)
  {
    job_promises_.at (index)->future ().cancel ();
    job_promises_.at (index)->finish ();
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
  std::unique_ptr<undo::UndoStack>                   undo_stack_;
  dsp::Transport::ConfigProvider                     transport_config_;
  std::unique_ptr<dsp::Transport>                    transport_;
  std::unique_ptr<test_helpers::ArrangerObjectParts> arranger_parts_;
  std::unique_ptr<operations::OperationEnvironment>  environment_;
  operations::OperationRegistry                      operation_registry_;
  std::unique_ptr<operations::OperationDispatcher>   dispatcher_;

  /** The journal entries of the fixture's undo stack, oldest first. */
  std::vector<undo::JournalEntry> journal_entries_;

  /** The messages the scripts sent with zrythm.app.notify. */
  std::vector<utils::Utf8String> messages_;

  /** The result of the run that ended last, once it ended. */
  std::optional<ScriptRunResult> result_;

  /** The promises of the jobs that started; each holds its job open
   * until the test ends it. */
  std::vector<std::shared_ptr<QPromise<QString>>> job_promises_;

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
  EXPECT_FALSE (service_->running ());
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

  /** Evaluates @p source under the watchdog, which may interrupt the
   * engine after @p limit. */
  const auto evaluate =
    [&] (std::chrono::milliseconds limit, const QString &source) {
      return watchdog.run (engine, limit, [&] {
        return engine.evaluate (source, QStringLiteral ("t.js"));
      });
    };

  // a run that ends before the deadline is not interrupted
  const auto quick = evaluate (kOutOfReach, QStringLiteral ("21 * 2"));
  EXPECT_EQ (quick.result.toInt (), 42);
  EXPECT_FALSE (quick.interrupted);

  // a run that reaches the deadline is interrupted, and the engine
  // accepts scripts again afterwards
  const auto endless = evaluate (kShort, QStringLiteral ("while (true) {}"));
  EXPECT_TRUE (endless.interrupted);

  // the run armed at once is watched too
  const auto next = evaluate (kShort, QStringLiteral ("while (true) {}"));
  EXPECT_TRUE (next.interrupted);

  // a run armed right after a short one keeps its own deadline: it is
  // interrupted no earlier than its timeout after it started
  const auto short_run = evaluate (kOutOfReach, QStringLiteral ("1 + 1"));
  EXPECT_FALSE (short_run.interrupted);
  const auto start = std::chrono::steady_clock::now ();
  const auto later = evaluate (kShort, QStringLiteral ("while (true) {}"));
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
  const auto script_report = engine.evaluate (
    QStringLiteral (R"js(JSON.stringify (zrythm.transport.pause ()))js"));
  const auto report = dispatcher_->dispatch (
    operations::OperationId{ "transport", "pause" }, nlohmann::json::object ());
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

TEST_F (ScriptingTest, UnknownArgumentsRefuseWithoutMutatingTheProject)
{
  auto * track = add_audio_track ();
  track->setName ("Original");

  const auto result = run_for (
    R"js(
    (function () {
      const revision = zrythm.track.list ().revision_after;
      const edit = zrythm.track.set_name (
        { track: "@id@", new_name: "Renamed", typo: 1 }, revision);
      const query = zrythm.track.list ({ extra: 1 });
      const control = zrythm.call ("transport.play", { bogus: true });
      const edit_with_revision = zrythm.track.set_name (
        { track: "@id@", new_name: "Renamed", expected_revision: 999 },
        revision);
      const query_with_revision = zrythm.track.list (
        { expected_revision: "junk" });
      zrythm.app.notify ({
        message: JSON.stringify (
          [ edit, query, control, edit_with_revision, query_with_revision ])
      });
    }) ()
  )js",
    uuid_of (*track));

  ASSERT_EQ (result.outcome, ScriptOutcome::Completed) << result.message;
  const auto reports = notified_json ();
  ASSERT_EQ (reports.size (), 5);

  const std::array<std::string_view, 5> expected_keys{
    "typo", "extra", "bogus", "expected_revision", "expected_revision",
  };
  for (const auto i : std::views::iota (std::size_t{ 0 }, expected_keys.size ()))
    {
      const auto &report = reports.at (i);
      const auto  key = expected_keys.at (i);
      EXPECT_EQ (report.at ("status"), "refused") << key;
      EXPECT_EQ (report.at ("refusal_kind"), "invalid_parameter") << key;
      EXPECT_NE (
        report.at ("message").get<std::string> ().find (key), std::string::npos)
        << report.at ("message");
    }
  EXPECT_EQ (track->name (), QString ("Original"));
  EXPECT_TRUE (journal_entries_.empty ());
}

// ============================================================================
// Waiting for a job
// ============================================================================

// yield on the report of a job waits for the end of the job; the yield
// evaluates to the report of the call that started the job
TEST_F (ScriptingTest, YieldOnAJobWaitsForItsEndAndGivesTheReportOfTheJob)
{
  const auto job_id = start_job ();
  start (replace_marker (
    R"js(
    zrythm.app.notify ({ message: "before the yield" });
    const report = yield zrythm.job.get ({ id: "@job@" });
    zrythm.app.notify ({
      message: JSON.stringify (
        [ report.status, report.job.state, report.result.path ]) });
  )js",
    "@job@", job_id));

  // The run waits: the event loop did not run since the job started
  EXPECT_TRUE (service_->running ());
  ASSERT_EQ (messages_.size (), 1);

  end_with_success ();
  const auto result = wait_for_end ();
  EXPECT_EQ (result.outcome, ScriptOutcome::Completed) << result.message;
  EXPECT_FALSE (service_->running ());
  ASSERT_EQ (messages_.size (), 2);
  EXPECT_EQ (
    std::string (messages_.at (1).view ()),
    R"(["applied","succeeded","/projects/saved"])");
}

// A yield of any other value gives that value at once, also a report
// without a job and a report of a job the session does not know. The
// run ends inside the call that started it, and its callback waits for
// the event loop
TEST_F (ScriptingTest, YieldOfAnyOtherValueGivesTheValueAtOnce)
{
  start (R"js(
    const listed = yield zrythm.track.list ();
    const number = yield 1;
    const list = yield [1, 2];
    const object = yield { done: false, value: 1 };
    const unknown = yield {
      status: "applied", job: { id: "no such job", state: "running" } };
    const nothing = yield undefined;
    zrythm.app.notify ({
      message: JSON.stringify (
        [ listed.status, number, list, object.done, unknown.job.id, nothing ]) });
  )js");

  // The run ended inside the call; the service is busy until its
  // callback ran from the event loop
  EXPECT_TRUE (service_->running ());
  EXPECT_FALSE (result_.has_value ());
  const auto result = wait_for_end ();
  ASSERT_EQ (result.outcome, ScriptOutcome::Completed) << result.message;
  ASSERT_EQ (messages_.size (), 1);
  EXPECT_EQ (
    std::string (messages_.front ().view ()),
    R"(["applied",1,[1,2],false,"no such job",null])");
}

// A job that failed or was canceled gives an error report with no
// result, and the run goes on from one wait to the next
TEST_F (ScriptingTest, YieldOnAFailedOrCanceledJobGivesAnErrorReport)
{
  const auto failed_id = start_job ();
  const auto canceled_id = start_job ();
  start (replace_marker (
    replace_marker (
      R"js(
    const failed = yield zrythm.job.get ({ id: "@first@" });
    zrythm.app.notify ({ message: "the first wait ended" });
    const canceled = yield zrythm.job.get ({ id: "@second@" });
    zrythm.app.notify ({
      message: JSON.stringify ([
        failed.status, failed.message, failed.result, failed.job.state,
        canceled.status, canceled.message, canceled.result,
        canceled.job.state ]) });
  )js",
      "@first@", failed_id),
    "@second@", canceled_id));

  end_with_failure ("the disk is full");
  // The run goes on and waits for the second job
  ASSERT_TRUE (QTest::qWaitFor ([this] { return messages_.size () == 1; }));
  EXPECT_TRUE (service_->running ());
  end_with_cancel (1);
  const auto result = wait_for_end ();
  ASSERT_EQ (result.outcome, ScriptOutcome::Completed) << result.message;
  ASSERT_EQ (messages_.size (), 2);
  EXPECT_EQ (
    std::string (messages_.at (1).view ()),
    R"(["error","the disk is full",null,"failed","error","the job was canceled",null,"canceled"])");
}

// yield on the report of a job that ended gives the report at once
TEST_F (ScriptingTest, YieldOnAJobThatEndedGivesItsReportAtOnce)
{
  const auto job_id = start_job ();
  end_with_success ();
  ASSERT_TRUE (test_helpers::wait_for_job_end (environment_->jobs (), job_id));

  const auto result = run (replace_marker (
    R"js(
    const report = yield zrythm.job.get ({ id: "@job@" });
    zrythm.app.notify ({ message: report.job.state });
  )js",
    "@job@", job_id));

  ASSERT_EQ (result.outcome, ScriptOutcome::Completed) << result.message;
  ASSERT_EQ (messages_.size (), 1);
  EXPECT_EQ (std::string (messages_.front ().view ()), "succeeded");
}

// A generator function of the script can do the waits, with yield*
TEST_F (ScriptingTest, AGeneratorOfTheScriptCanDoTheWaits)
{
  const auto job_id = start_job ();
  start (replace_marker (
    R"js(
    function* save () {
      const report = yield zrythm.job.get ({ id: "@job@" });
      return report.job.state;
    }
    const state = yield* save ();
    zrythm.app.notify ({ message: state });
  )js",
    "@job@", job_id));
  EXPECT_TRUE (service_->running ());

  end_with_success ();
  const auto result = wait_for_end ();
  ASSERT_EQ (result.outcome, ScriptOutcome::Completed) << result.message;
  ASSERT_EQ (messages_.size (), 1);
  EXPECT_EQ (std::string (messages_.front ().view ()), "succeeded");
}

// A wait longer than the wait timeout stops the run, and the service
// runs scripts again
TEST_F (ScriptingTest, AWaitLongerThanTheWaitTimeoutStopsTheRun)
{
  service_->set_wait_timeout (std::chrono::milliseconds{ 200 });
  const auto job_id = start_job ();
  start (replace_marker (
    R"js(
    const report = yield zrythm.job.get ({ id: "@job@" });
    zrythm.app.notify ({ message: "after the wait" });
  )js",
    "@job@", job_id));

  const auto result = wait_for_end ();
  ASSERT_EQ (result.outcome, ScriptOutcome::Interrupted) << result.message;
  EXPECT_NE (result.message.find ("200"), std::string::npos);
  EXPECT_NE (result.message.find ("waited"), std::string::npos);
  EXPECT_TRUE (messages_.empty ());
  EXPECT_FALSE (service_->running ());

  // The end of the job reaches no run
  end_with_success ();
  EXPECT_EQ (run ("1 + 1").outcome, ScriptOutcome::Completed);
  EXPECT_TRUE (messages_.empty ());
}

// The timeout covers the steps of a run only: a wait longer than the
// timeout does not stop the run
TEST_F (ScriptingTest, AWaitLongerThanTheTimeoutDoesNotStopTheRun)
{
  constexpr auto step_timeout = std::chrono::milliseconds{ 3000 };
  constexpr auto wait_time = std::chrono::milliseconds{ 4000 };
  service_->set_timeout (step_timeout);
  service_->set_wait_timeout (std::chrono::seconds{ 10 });
  const auto job_id = start_job ();
  start (replace_marker (
    R"js(
    const report = yield zrythm.job.get ({ id: "@job@" });
    zrythm.app.notify ({ message: report.job.state });
  )js",
    "@job@", job_id));

  // The job ends after the timeout of the run passed
  QObject context;
  QTimer  job_timer;
  job_timer.setSingleShot (true);
  job_timer.setTimerType (Qt::PreciseTimer);
  QObject::connect (&job_timer, &QTimer::timeout, &context, [this] {
    end_with_success ();
  });
  job_timer.start (wait_time);
  const auto result = wait_for_end ();

  ASSERT_EQ (result.outcome, ScriptOutcome::Completed) << result.message;
  ASSERT_EQ (messages_.size (), 1);
  EXPECT_EQ (std::string (messages_.front ().view ()), "succeeded");
}

// The service is busy from the call that starts a run until its
// callback ran: the report of a run waits for the event loop, also the
// report of a file that cannot be read
TEST_F (ScriptingTest, TheServiceIsBusyUntilTheCallbackRan)
{
  start ("1");
  // The run ended inside the call
  EXPECT_TRUE (service_->running ());
  EXPECT_FALSE (result_.has_value ());
  wait_for_end ();
  EXPECT_FALSE (service_->running ());

  result_.reset ();
  service_->run_file (
    *dispatcher_, "/no/such/script.js",
    [this] (ScriptRunResult result) { result_ = result; });
  EXPECT_TRUE (service_->running ());
  EXPECT_FALSE (result_.has_value ());
  const auto unread = wait_for_end ();
  EXPECT_EQ (unread.outcome, ScriptOutcome::NotRead);
  EXPECT_FALSE (service_->running ());
}

// The callback of a run may start the next run: the service is free
// before the callback runs
TEST_F (ScriptingTest, TheCallbackOfARunMayStartTheNextRun)
{
  std::vector<ScriptOutcome>            outcomes;
  std::function<void (ScriptRunResult)> on_ended;
  on_ended = [this, &outcomes, &on_ended] (ScriptRunResult result) {
    outcomes.push_back (result.outcome);
    // The second run starts inside the callback of the first one
    if (outcomes.size () == 1)
      {
        service_->run (*dispatcher_, "1", "second.js", on_ended);
      }
  };
  service_->run (*dispatcher_, "1", "first.js", on_ended);

  ASSERT_TRUE (QTest::qWaitFor ([&] { return outcomes.size () == 2; }));
  EXPECT_EQ (outcomes.front (), ScriptOutcome::Completed);
  EXPECT_EQ (outcomes.back (), ScriptOutcome::Completed);
  EXPECT_FALSE (service_->running ());
}

// The callback of a run does not run after the service was destroyed,
// during a wait and while the report of the run waits for the event
// loop
TEST_F (ScriptingTest, TheCallbackDoesNotRunAfterTheServiceWasDestroyed)
{
  const auto job_id = start_job ();
  start (replace_marker (
    R"js(
    const report = yield zrythm.job.get ({ id: "@job@" });
  )js",
    "@job@", job_id));
  service_.reset ();
  end_with_success ();
  QCoreApplication::sendPostedEvents ();
  EXPECT_FALSE (result_.has_value ());

  service_ = std::make_unique<ScriptService> ();
  start ("1");
  // The run ended inside the call; its report waits for the event loop
  EXPECT_TRUE (service_->running ());
  service_.reset ();
  QCoreApplication::sendPostedEvents ();
  EXPECT_FALSE (result_.has_value ());
}

// The steps of a run share one timeout: a script that yields in a loop
// is stopped at the timeout
TEST_F (ScriptingTest, TheStepsOfARunShareOneTimeout)
{
  service_->set_timeout (std::chrono::milliseconds{ 200 });
  const auto started = std::chrono::steady_clock::now ();

  const auto result = run ("while (true) { yield 1; }");

  const auto elapsed = std::chrono::steady_clock::now () - started;
  EXPECT_GE (
    std::chrono::duration_cast<std::chrono::milliseconds> (elapsed).count (),
    200);
  ASSERT_EQ (result.outcome, ScriptOutcome::Interrupted) << result.message;
  EXPECT_NE (result.message.find ("200"), std::string::npos);
}

// The end of the session of a run during a wait stops the run
TEST_F (ScriptingTest, TheEndOfTheSessionDuringAWaitStopsTheRun)
{
  const auto job_id = start_job ();
  start (replace_marker (
    R"js(
    const report = yield zrythm.job.get ({ id: "@job@" });
    zrythm.app.notify ({ message: "after the wait" });
  )js",
    "@job@", job_id));

  dispatcher_.reset ();
  const auto result = wait_for_end ();
  ASSERT_EQ (result.outcome, ScriptOutcome::Interrupted) << result.message;
  EXPECT_NE (result.message.find ("session ended"), std::string::npos);
  EXPECT_TRUE (messages_.empty ());
  EXPECT_FALSE (service_->running ());
}

// An error after a wait reports the line of the script
TEST_F (ScriptingTest, AnErrorAfterAWaitReportsItsLine)
{
  const auto job_id = start_job ();
  start (replace_marker (
    R"js(
    const report = yield zrythm.job.get ({ id: "@job@" });
    throw new Error ("after the wait");
  )js",
    "@job@", job_id));
  end_with_success ();
  const auto result = wait_for_end ();
  ASSERT_EQ (result.outcome, ScriptOutcome::Failed) << result.message;
  EXPECT_NE (result.message.find ("after the wait"), std::string::npos);
  // the throw is on line 3: the source starts with an empty line
  EXPECT_EQ (result.line, 3);
}

// The script is the body of a generator function: a return at the top
// level ends the script
TEST_F (ScriptingTest, AReturnAtTheTopLevelEndsTheScript)
{
  const auto result = run (R"js(
    zrythm.app.notify ({ message: "before the return" });
    return;
    zrythm.app.notify ({ message: "after the return" });
  )js");
  ASSERT_EQ (result.outcome, ScriptOutcome::Completed) << result.message;
  ASSERT_EQ (messages_.size (), 1);
}

// The script is the body of a generator function: a yield inside a
// function of the script that is no generator is a syntax error
TEST_F (ScriptingTest, AYieldInsideAPlainFunctionIsASyntaxError)
{
  const auto result = run ("\nfunction later () { yield 1; }");
  ASSERT_EQ (result.outcome, ScriptOutcome::Failed) << result.message;
  EXPECT_EQ (result.line, 2);
}

// A strict directive at the top of the script holds for the script
TEST_F (ScriptingTest, AScriptMayRunInStrictMode)
{
  const auto result = run ("\"use strict\";\nundeclared = 1;");
  ASSERT_EQ (result.outcome, ScriptOutcome::Failed) << result.message;
  EXPECT_NE (result.message.find ("undeclared"), std::string::npos);
  EXPECT_EQ (result.line, 2);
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

  // a function without a name is a syntax error at its line
  const auto anonymous = run ("\nfunction(a) { return a; }");
  ASSERT_EQ (anonymous.outcome, ScriptOutcome::Failed);
  EXPECT_EQ (anonymous.line, 2);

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

  const auto result = run_file (script_file);
  ASSERT_EQ (result.outcome, ScriptOutcome::Completed) << result.message;
  EXPECT_EQ (track->name (), QString ("From a file"));
  EXPECT_NE (
    result.describe (script_file).find ("ran to its end"), std::string::npos);

  // a file that does not exist
  const auto missing_file = dir / "missing.js";
  const auto missing = run_file (missing_file);
  ASSERT_EQ (missing.outcome, ScriptOutcome::NotRead);
  EXPECT_FALSE (missing.message.empty ());
  EXPECT_NE (
    missing.describe (missing_file).find ("missing.js"), std::string::npos);

  // a file that is not UTF-8 text
  const auto        binary_file = dir / "binary.js";
  const std::string bytes ("\xff\xfe\x00\x01", 4);
  utils::io::set_file_contents (binary_file, bytes.data (), bytes.size ());
  const auto binary = run_file (binary_file);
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
