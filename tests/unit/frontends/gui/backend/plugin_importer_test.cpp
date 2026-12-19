// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <chrono>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "frontends/gui/backend/plugin_importer.h"
#include "plugins/modulators/engines/macro_engine.h"
#include "plugins/modulators/modulator.h"
#include "plugins/plugin_catalog.h"
#include "plugins/plugin_descriptor.h"
#include "plugins/plugin_group.h"
#include "plugins/plugin_protocol.h"
#include "structure/project/project.h"
#include "structure/tracks/track.h"
#include "structure/tracks/tracklist.h"
#include "undo/undo_stack.h"
#include "utils/main_thread_dispatcher.h"
#include "utils/utf8_string.h"

#include <QSignalSpy>

#include "helpers/project_fixture.h"
#include "helpers/test_plugin_factory.h"
#include "helpers/test_project_operations.h"

#include "operations/job.h"
#include "unit/frontends/gui/backend/operation_reporter_test.h"
#include <gtest/gtest.h>
#include <juce_audio_processors/juce_audio_processors.h>

namespace zrythm::frontends::gui
{

/**
 * A plugin importer over a project with an operation dispatcher. The
 * plugin factory keeps the creation of a plugin that a JUCE format
 * hosts pending until a test ends it. A test adds the plugins it needs
 * to the catalog.
 */
class PluginImporterTest : public test_helpers::ProjectTestFixture
{
protected:
  void SetUp () override
  {
    test_helpers::ProjectTestFixture::SetUp ();
    project_ = create_minimal_project ();
    project_->add_default_tracks ();
    undo_stack_ = std::make_unique<undo::UndoStack> ([] (auto action, bool) {
      action ();
    });
    plugin_factory_ = std::make_unique<test_helpers::TestPluginFactory> (
      project_->get_registry (), *plugin_catalog_, main_dispatcher_,
      make_null_window_factory ());
    operations_ = std::make_unique<test_helpers::TestProjectOperations> (
      *project_, *undo_stack_, *plugin_catalog_, *plugin_factory_);
    reporter_harness_ =
      std::make_unique<OperationReporterHarness> (*undo_stack_);
    importer_ = std::make_unique<PluginImporter> (
      operations_->dispatcher (),
      [this] (plugins::PluginUuidReference plugin_ref) {
        imported_.push_back (plugin_ref.get ()->get_name ().str ());
      },
      *reporter_harness_->reporter ());
  }

  void TearDown () override
  {
    importer_.reset ();
    reporter_harness_.reset ();
    operations_.reset ();
    plugin_factory_.reset ();
    undo_stack_.reset ();
    project_.reset ();
    test_helpers::ProjectTestFixture::TearDown ();
  }

  /**
   * Adds a bundled plugin named @p name of the category @p category to
   * the catalog, with @p num_midi_outs MIDI outputs and @p num_cv_outs
   * CV outputs, and returns its descriptor.
   */
  const plugins::PluginDescriptor &add_plugin (
    std::string             name,
    plugins::PluginCategory category,
    int                     num_midi_outs = 0,
    int                     num_cv_outs = 0)
  {
    auto descriptor = std::make_unique<plugins::PluginDescriptor> ();
    descriptor->name_ = utils::Utf8String::from_utf8_encoded_string (name);
    descriptor->protocol_ = plugins::Protocol::ProtocolType::Internal;
    descriptor->unique_id_ = utils::Utf8String::from_utf8_encoded_string (name);
    descriptor->num_audio_ins_ =
      category == plugins::PluginCategory::Instrument ? 0 : 2;
    descriptor->num_audio_outs_ = 2;
    descriptor->num_midi_ins_ = 1;
    descriptor->num_midi_outs_ = num_midi_outs;
    descriptor->num_cv_outs_ = num_cv_outs;
    descriptor->category_ = category;
    const auto &added = *descriptor;
    plugin_catalog_->add_descriptor (std::move (descriptor));
    return added;
  }

  /**
   * Adds the macro modulator bundled with Zrythm to the catalog and
   * returns its descriptor.
   */
  const plugins::PluginDescriptor &add_macro_modulator ()
  {
    auto descriptor = plugins::modulators::Modulator::make_descriptor (
      plugins::modulators::MacroEngine::kDescriptorId);
    const auto &added = *descriptor;
    plugin_catalog_->add_descriptor (std::move (descriptor));
    return added;
  }

  /** The number of tracks of the project. */
  std::size_t track_count () const
  {
    return project_->tracklist ()->collection ()->track_count ();
  }

  /** Adds an audio bus to the project and returns it. */
  structure::tracks::Track &add_audio_bus ()
  {
    auto track_ref = project_->track_factory_->create_empty_track (
      structure::tracks::Track::Type::AudioBus);
    auto * track = track_ref.get ();
    project_->tracklist ()->collection ()->add_track (track_ref);
    return *track;
  }

  /** The names of the plugins of @p group, in group order. */
  static std::vector<std::string>
  plugin_names_in (const plugins::PluginGroup &group)
  {
    return group.get_plugins (false)
           | std::views::transform ([] (const auto &plugin_ref) {
               return plugin_ref.get ()->get_name ().str ();
             })
           | std::ranges::to<std::vector> ();
  }

  std::unique_ptr<structure::project::Project> project_;
  std::unique_ptr<undo::UndoStack>             undo_stack_;

  QObject                            dispatcher_context_;
  utils::MainThreadClosureDispatcher main_dispatcher_{
    dispatcher_context_, std::chrono::milliseconds{ 10 }
  };
  std::unique_ptr<test_helpers::TestPluginFactory> plugin_factory_;

  std::unique_ptr<test_helpers::TestProjectOperations> operations_;
  std::unique_ptr<OperationReporterHarness>            reporter_harness_;
  std::unique_ptr<PluginImporter>                      importer_;
  /** The names of the plugins the importer handed to its handler. */
  std::vector<std::string> imported_;
};

// A plugin imported to a new track is in the group of a new track of
// its type, and the handler of the importer gets each plugin
TEST_F (
  PluginImporterTest,
  ImportPluginToNewTrackAddsThePluginToANewTrackOfItsType)
{
  const auto &effect =
    add_plugin ("Test Effect", plugins::PluginCategory::Reverb);
  const auto &instrument =
    add_plugin ("Test Instrument", plugins::PluginCategory::Instrument);
  const auto &midi =
    add_plugin ("Test MIDI", plugins::PluginCategory::Midi, 1, 0);
  const auto count = track_count ();

  importer_->importPluginToNewTrack (&effect);
  importer_->importPluginToNewTrack (&instrument);
  importer_->importPluginToNewTrack (&midi);

  ASSERT_EQ (track_count (), count + 3);
  EXPECT_EQ (
    imported_,
    (std::vector<std::string>{ "Test Effect", "Test Instrument", "Test MIDI" }));
  const auto &tracks = project_->tracklist ()->collection ()->tracks ();
  EXPECT_EQ (
    tracks[count].get ()->type (), structure::tracks::Track::Type::AudioBus);
  EXPECT_EQ (tracks[count].get ()->channel ()->inserts ()->rowCount (), 1);
  EXPECT_EQ (
    tracks[count + 1].get ()->type (),
    structure::tracks::Track::Type::Instrument);
  EXPECT_EQ (
    tracks[count + 1].get ()->channel ()->instruments ()->rowCount (), 1);
  EXPECT_EQ (
    tracks[count + 2].get ()->type (), structure::tracks::Track::Type::MidiBus);
  EXPECT_EQ (tracks[count + 2].get ()->channel ()->midiFx ()->rowCount (), 1);
}

// One undo step removes a plugin imported to a new track together with
// its track, and one redo brings both back
TEST_F (PluginImporterTest, UndoRemovesAnImportedPluginWithItsTrack)
{
  const auto &effect =
    add_plugin ("Test Effect", plugins::PluginCategory::Reverb);
  const auto count = track_count ();
  const auto undo_count = undo_stack_->count ();

  importer_->importPluginToNewTrack (&effect);

  ASSERT_EQ (track_count (), count + 1);
  EXPECT_EQ (undo_stack_->count (), undo_count + 1);
  undo_stack_->undo ();
  EXPECT_EQ (track_count (), count);
  undo_stack_->redo ();
  EXPECT_EQ (track_count (), count + 1);
}

// A plugin imported to a group is added to the track that owns the
// group, at the position given, and no track is created
TEST_F (
  PluginImporterTest,
  ImportPluginToGroupAddsThePluginToTheTrackThatOwnsTheGroup)
{
  const auto &first = add_plugin ("First", plugins::PluginCategory::Reverb);
  const auto &second = add_plugin ("Second", plugins::PluginCategory::Reverb);
  auto       &bus = add_audio_bus ();
  const auto  count = track_count ();

  importer_->importPluginToGroup (&first, bus.channel ()->inserts ());
  importer_->importPluginToGroup (&second, bus.channel ()->inserts (), 0);

  EXPECT_EQ (track_count (), count);
  EXPECT_EQ (
    plugin_names_in (*bus.channel ()->inserts ()),
    (std::vector<std::string>{ "Second", "First" }));
  EXPECT_EQ (imported_, (std::vector<std::string>{ "First", "Second" }));
}

// A modulator imported to the rack of the modulators that belong to no
// track is added there, and no track is created
TEST_F (PluginImporterTest, ImportPluginToTheGlobalModulatorRackAddsItThere)
{
  const auto &modulator = add_macro_modulator ();
  const auto  count = track_count ();

  importer_->importPluginToGroup (&modulator, project_->modulators ());

  EXPECT_EQ (track_count (), count);
  EXPECT_EQ (project_->modulators ()->rowCount (), 1);
  EXPECT_EQ (
    imported_,
    (std::vector<std::string>{
      utils::Utf8String::from_qstring (modulator.name ()).str () }));
}

// A modulator imported to a track is added to the rack of the track
TEST_F (PluginImporterTest, ImportModulatorToATrackAddsItToTheRackOfTheTrack)
{
  const auto &modulator = add_macro_modulator ();
  auto       &bus = add_audio_bus ();

  importer_->importPluginToTrack (&modulator, &bus);

  EXPECT_EQ (bus.modulators ()->rowCount (), 1);
  EXPECT_EQ (project_->modulators ()->rowCount (), 0);
  EXPECT_EQ (imported_.size (), 1u);
}

// A modulator imported to a track without a modulator rack is
// refused: the importer reports the failure and adds nothing
TEST_F (PluginImporterTest, ImportModulatorToATrackWithoutARackReportsTheFailure)
{
  const auto &modulator = add_macro_modulator ();
  auto *      marker_track =
    project_->tracklist ()->singletonTracks ()->markerTrack ();
  ASSERT_NE (marker_track, nullptr);

  importer_->importPluginToTrack (&modulator, marker_track);

  const auto posted = reporter_harness_->posted ();
  ASSERT_EQ (posted.size (), 1u);
  EXPECT_TRUE (posted.front ()->detail ().startsWith (modulator.name ()));
  EXPECT_TRUE (posted.front ()->detail ().contains ("cannot host"));
  EXPECT_TRUE (imported_.empty ());
  EXPECT_EQ (project_->modulators ()->rowCount (), 0);
}

// A plugin that is not installed is refused: the importer reports the
// failure with the reason and adds nothing
TEST_F (PluginImporterTest, ImportOfAPluginThatIsNotInstalledReportsTheFailure)
{
  auto descriptor = std::make_unique<plugins::PluginDescriptor> ();
  descriptor->name_ = u8"Nowhere";
  descriptor->protocol_ = plugins::Protocol::ProtocolType::Internal;
  descriptor->unique_id_ = u8"test.nowhere";
  const auto count = track_count ();

  importer_->importPluginToNewTrack (descriptor.get ());

  const auto posted = reporter_harness_->posted ();
  ASSERT_EQ (posted.size (), 1u);
  EXPECT_TRUE (posted.front ()->detail ().startsWith (QString ("Nowhere")));
  EXPECT_TRUE (posted.front ()->detail ().contains ("test.nowhere"));
  EXPECT_TRUE (imported_.empty ());
  EXPECT_EQ (track_count (), count);
}

// A plugin whose instantiation is pending is not reported while its job
// runs; when the instantiation failed, the importer reports the failure
// and nothing is added
TEST_F (
  PluginImporterTest,
  ImportOfAPluginThatFailsWhileItsJobRunsReportsTheFailureWhenTheJobEnded)
{
  const auto &slow = plugin_factory_->add_ladspa_plugin ("Slow");
  QSignalSpy  posted (
    reporter_harness_->center (), &NotificationCenter::notificationPosted);
  const auto count = track_count ();

  importer_->importPluginToNewTrack (&slow);

  EXPECT_EQ (posted.size (), 0);
  EXPECT_TRUE (imported_.empty ());
  EXPECT_EQ (plugin_factory_->pending_count (), 1u);
  plugin_factory_->fail_next ("the format could not load the plugin");
  ASSERT_TRUE (posted.wait (10000));

  ASSERT_EQ (reporter_harness_->posted ().size (), 1u);
  const auto detail = reporter_harness_->posted ().front ()->detail ();
  EXPECT_TRUE (detail.startsWith (QString ("Slow")));
  EXPECT_TRUE (detail.contains ("the format could not load the plugin"));
  EXPECT_TRUE (imported_.empty ());
  EXPECT_EQ (track_count (), count);
  EXPECT_EQ (undo_stack_->count (), 0);
}

// A plugin whose instantiation is pending is not handed to the handler
// while its job runs; when the instantiation succeeded, the plugin is
// in the group of its new track and the handler gets it
TEST_F (
  PluginImporterTest,
  ImportOfAPluginThatSucceedsWhileItsJobRunsAddsItWhenTheJobEnded)
{
  const auto &slow = plugin_factory_->add_ladspa_plugin ("Slow");
  QSignalSpy  ended (
    &operations_->environment ().jobs (), &operations::JobTracker::jobChanged);
  const auto count = track_count ();

  importer_->importPluginToNewTrack (&slow);

  EXPECT_TRUE (imported_.empty ());
  EXPECT_EQ (track_count (), count);
  ASSERT_EQ (plugin_factory_->pending_count (), 1u);

  plugin_factory_->finish_next ();
  // the importer is connected to the job tracker before this spy is
  ASSERT_TRUE (ended.wait (10000));

  EXPECT_EQ (imported_, (std::vector<std::string>{ "Slow" }));
  EXPECT_EQ (track_count (), count + 1);
  const auto &tracks = project_->tracklist ()->collection ()->tracks ();
  EXPECT_EQ (tracks[count].get ()->channel ()->inserts ()->rowCount (), 1);
  EXPECT_EQ (undo_stack_->count (), 1);
}

// A plugin that is not a modulator is refused on the rack of the
// modulators that belong to no track: the importer reports the refusal,
// and nothing is instantiated and no track is created
TEST_F (PluginImporterTest, ImportOfAnEffectToTheRackOfNoTrackReportsTheRefusal)
{
  const auto &effect =
    add_plugin ("Test Effect", plugins::PluginCategory::Reverb);
  const auto count = track_count ();

  importer_->importPluginToGroup (&effect, project_->modulators ());

  const auto posted = reporter_harness_->posted ();
  ASSERT_EQ (posted.size (), 1u);
  EXPECT_TRUE (posted.front ()->detail ().startsWith (QString ("Test Effect")));
  EXPECT_NE (posted.front ()->detail ().indexOf ("modulators only"), -1);
  EXPECT_TRUE (imported_.empty ());
  EXPECT_EQ (plugin_factory_->pending_count (), 0u);
  EXPECT_EQ (track_count (), count);
  EXPECT_EQ (undo_stack_->count (), 0);
}

// A null descriptor adds nothing, and so does a null group or a null
// track
TEST_F (PluginImporterTest, ImportWithoutADescriptorOrIntoNoGroupAddsNothing)
{
  const auto &effect =
    add_plugin ("Test Effect", plugins::PluginCategory::Reverb);
  const auto count = track_count ();

  importer_->importPluginToNewTrack (nullptr);
  importer_->importPluginToTrack (nullptr, nullptr);
  importer_->importPluginToGroup (&effect, nullptr);

  EXPECT_EQ (track_count (), count);
  EXPECT_TRUE (imported_.empty ());
}

} // namespace zrythm::frontends::gui
