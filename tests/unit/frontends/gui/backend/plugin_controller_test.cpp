// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <chrono>
#include <initializer_list>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/plugin_controller.h"
#include "plugins/plugin.h"
#include "plugins/plugin_catalog.h"
#include "plugins/plugin_descriptor.h"
#include "plugins/plugin_group.h"
#include "plugins/plugin_protocol.h"
#include "services/clipboard.h"
#include "structure/project/project.h"
#include "structure/tracks/track.h"
#include "structure/tracks/tracklist.h"
#include "undo/undo_stack.h"
#include "utils/main_thread_dispatcher.h"
#include "utils/utf8_string.h"

#include <QSignalSpy>
#include <QStringList>
#include <QUuid>

#include "helpers/job_helpers.h"
#include "helpers/project_fixture.h"
#include "helpers/test_plugin_factory.h"
#include "helpers/test_project_operations.h"

#include "operations/job.h"
#include "operations/plugin_operations.h"
#include "unit/frontends/gui/backend/operation_reporter_test.h"
#include <gtest/gtest.h>

namespace zrythm::frontends::gui
{

using Track = structure::tracks::Track;

/**
 * A plugin controller over a project with an operation dispatcher and a
 * clipboard. The plugin factory keeps the creation of a plugin that a
 * JUCE format hosts pending until a test ends it. A test adds the
 * plugins it needs to the catalog, and to the project through
 * add_plugin_to().
 */
class PluginControllerTest : public test_helpers::ProjectTestFixture
{
protected:
  void SetUp () override
  {
    test_helpers::ProjectTestFixture::SetUp ();
    project_ = create_minimal_project ();
    project_->add_default_tracks ();
    undo_stack_ = std::make_unique<undo::UndoStack> ([] (auto action, auto) {
      action ();
    });
    plugin_factory_ = std::make_unique<test_helpers::TestPluginFactory> (
      project_->get_registry (), *plugin_catalog_, main_dispatcher_,
      make_null_window_factory ());
    operations_ = std::make_unique<test_helpers::TestProjectOperations> (
      *project_, *undo_stack_, *plugin_catalog_, *plugin_factory_, clipboard_);
    reporter_harness_ =
      std::make_unique<OperationReporterHarness> (*undo_stack_);
    controller_ = std::make_unique<PluginController> (
      operations_->dispatcher (), *reporter_harness_->reporter ());
  }

  void TearDown () override
  {
    controller_.reset ();
    reporter_harness_.reset ();
    operations_.reset ();
    plugin_factory_.reset ();
    undo_stack_.reset ();
    project_.reset ();
    test_helpers::ProjectTestFixture::TearDown ();
  }

  /**
   * Adds a bundled plugin named @p name to the catalog, with the
   * category @p category, and returns its descriptor. An instrument
   * has no audio input, and a modulator has a CV output.
   */
  const plugins::PluginDescriptor &
  add_plugin_descriptor (std::string name, plugins::PluginCategory category)
  {
    const bool is_instrument = category == plugins::PluginCategory::Instrument;
    const bool is_modulator = category == plugins::PluginCategory::Modulator;
    auto       descriptor = std::make_unique<plugins::PluginDescriptor> ();
    descriptor->name_ = utils::Utf8String::from_utf8_encoded_string (name);
    descriptor->protocol_ = plugins::Protocol::ProtocolType::Internal;
    descriptor->unique_id_ =
      utils::Utf8String::from_utf8_encoded_string (std::move (name));
    descriptor->num_audio_ins_ = is_instrument ? 0 : 2;
    descriptor->num_audio_outs_ = 2;
    descriptor->num_midi_ins_ = 1;
    descriptor->num_cv_outs_ = is_modulator ? 1 : 0;
    descriptor->category_ = category;
    const auto &added = *descriptor;
    plugin_catalog_->add_descriptor (std::move (descriptor));
    return added;
  }

  /** Adds a bundled audio effect named @p name to the catalog. */
  const plugins::PluginDescriptor &add_effect (std::string name)
  {
    return add_plugin_descriptor (
      std::move (name), plugins::PluginCategory::Reverb);
  }

  /** Adds a bundled instrument named @p name to the catalog. */
  const plugins::PluginDescriptor &add_instrument (std::string name)
  {
    return add_plugin_descriptor (
      std::move (name), plugins::PluginCategory::Instrument);
  }

  /** Adds a bundled modulator named @p name to the catalog. */
  const plugins::PluginDescriptor &add_modulator (std::string name)
  {
    return add_plugin_descriptor (
      std::move (name), plugins::PluginCategory::Modulator);
  }

  /**
   * Adds @p descriptor to the project through plugin.add, to @p track
   * or to no track, and returns the report of the call.
   */
  operations::OperationReport
  add_plugin (const plugins::PluginDescriptor &descriptor, Track * track)
  {
    const operations::PluginDescriptorRef requested{
      .identity = descriptor.identity (),
      .path_or_id = descriptor.source_identifier ()
    };
    return operations_->dispatcher ().invoke (
      operations::plugin_add_operation (), requested,
      track != nullptr ? std::optional<Track *> (track) : std::nullopt,
      std::optional<int>{});
  }

  /**
   * Adds the bundled plugin with the descriptor @p descriptor to @p
   * track and returns it. The plugin is in its group when the call
   * returns.
   */
  plugins::Plugin *
  add_plugin_to (const plugins::PluginDescriptor &descriptor, Track &track)
  {
    const auto report = add_plugin (descriptor, &track);
    EXPECT_TRUE (report.applied ()) << report.message;
    return report.applied () ? plugin_of (report) : nullptr;
  }

  /** The plugin that the applied report @p report of plugin.add names. */
  plugins::Plugin * plugin_of (const operations::OperationReport &report)
  {
    return qobject_cast<
      plugins::Plugin *> (project_->get_registry ().find_by_raw_uuid (
      QUuid::fromString (
        utils::Utf8String::from_utf8_encoded_string (
          report.result.at ("plugin").get<std::string> ())
          .to_qstring ())));
  }

  /** Adds an audio bus to the project and returns it. */
  Track &add_audio_bus () { return add_track (Track::Type::AudioBus); }

  /** Adds an instrument track to the project and returns it. */
  Track &add_instrument_track () { return add_track (Track::Type::Instrument); }

  /** The names of the plugins of @p group, in group order. */
  static std::vector<std::string> names_in (const plugins::PluginGroup &group)
  {
    return group.get_plugins (false)
           | std::views::transform ([] (const auto &plugin_ref) {
               return std::string (plugin_ref.get ()->get_name ().view ());
             })
           | std::ranges::to<std::vector> ();
  }

  /** The UUIDs of the plugins of @p group, in group order. */
  static std::vector<std::string> uuids_in (const plugins::PluginGroup &group)
  {
    return group.get_plugins (false)
           | std::views::transform ([] (const auto &plugin_ref) {
               return operations::uuid_to_string (
                 type_safe::get (plugin_ref.id ()));
             })
           | std::ranges::to<std::vector> ();
  }

  /** The names @p texts, in the form a comparison with names_in() takes. */
  static std::vector<std::string>
  names (std::initializer_list<const char *> texts)
  {
    return texts | std::ranges::to<std::vector<std::string>> ();
  }

  /** The reason of the first refusal the controller reported. */
  QString refusal_reason () const
  {
    return reporter_harness_->posted ().front ()->detail ();
  }

  std::unique_ptr<structure::project::Project> project_;
  std::unique_ptr<undo::UndoStack>             undo_stack_;

  QObject                            dispatcher_context_;
  utils::MainThreadClosureDispatcher main_dispatcher_{
    dispatcher_context_, std::chrono::milliseconds{ 10 }
  };
  std::unique_ptr<test_helpers::TestPluginFactory> plugin_factory_;

  // Declared before operations_, which reaches it
  services::Clipboard                                  clipboard_;
  std::unique_ptr<test_helpers::TestProjectOperations> operations_;
  std::unique_ptr<OperationReporterHarness>            reporter_harness_;
  std::unique_ptr<PluginController>                    controller_;

private:
  Track &add_track (Track::Type type)
  {
    auto   track_ref = project_->track_factory_->create_empty_track (type);
    auto * track = track_ref.get ();
    project_->tracklist ()->collection ()->add_track (track_ref);
    return *track;
  }
};

// ============================================================================
// Moving and removing
// ============================================================================

// movePlugins moves a plugin to the inserts of another track when the
// track is given, and one undo moves it back
TEST_F (PluginControllerTest, MovePluginsMovesAPluginToAnotherTrack)
{
  const auto &effect = add_effect ("Effect");
  auto       &source = add_audio_bus ();
  auto       &target = add_audio_bus ();
  auto *      plugin = add_plugin_to (effect, source);
  ASSERT_NE (plugin, nullptr);

  controller_->movePlugins ({ plugin }, target.channel ()->inserts (), &target);

  EXPECT_EQ (reporter_harness_->posted ().size (), 0u);
  EXPECT_EQ (source.channel ()->inserts ()->rowCount (), 0);
  EXPECT_EQ (names_in (*target.channel ()->inserts ()), names ({ "Effect" }));
  undo_stack_->undo ();
  EXPECT_EQ (names_in (*source.channel ()->inserts ()), names ({ "Effect" }));
  EXPECT_EQ (target.channel ()->inserts ()->rowCount (), 0);
}

// movePlugins finds the track that holds the target group when no
// track is given
TEST_F (PluginControllerTest, MovePluginsFindsTheTrackOfTheTargetGroup)
{
  const auto &effect = add_effect ("Effect");
  auto       &source = add_audio_bus ();
  auto       &target = add_audio_bus ();
  auto *      plugin = add_plugin_to (effect, source);
  ASSERT_NE (plugin, nullptr);

  controller_->movePlugins ({ plugin }, target.channel ()->inserts (), nullptr);

  EXPECT_EQ (source.channel ()->inserts ()->rowCount (), 0);
  EXPECT_EQ (names_in (*target.channel ()->inserts ()), names ({ "Effect" }));
}

// movePlugins puts the plugins at the position given
TEST_F (PluginControllerTest, MovePluginsPutsThePluginsAtThePositionGiven)
{
  const auto &effect = add_effect ("Effect");
  const auto &other = add_effect ("Other");
  auto       &source = add_audio_bus ();
  auto       &target = add_audio_bus ();
  auto *      plugin = add_plugin_to (effect, source);
  ASSERT_NE (plugin, nullptr);
  ASSERT_NE (add_plugin_to (other, target), nullptr);

  controller_->movePlugins (
    { plugin }, target.channel ()->inserts (), &target, 0);

  EXPECT_EQ (
    names_in (*target.channel ()->inserts ()), names ({ "Effect", "Other" }));
}

// movePlugins of a plugin that the target cannot take is refused, and
// the reason is reported
TEST_F (PluginControllerTest, MovePluginsRefusesAPluginOfAnotherKind)
{
  const auto &effect = add_effect ("Effect");
  auto       &source = add_audio_bus ();
  auto       &target = add_instrument_track ();
  auto *      plugin = add_plugin_to (effect, source);
  ASSERT_NE (plugin, nullptr);

  controller_->movePlugins (
    { plugin }, target.channel ()->instruments (), &target);

  ASSERT_EQ (reporter_harness_->posted ().size (), 1u);
  EXPECT_TRUE (refusal_reason ().contains ("cannot join"));
  EXPECT_EQ (names_in (*source.channel ()->inserts ()), names ({ "Effect" }));
}

// removePlugins removes the plugins, and one undo brings them back
TEST_F (PluginControllerTest, RemovePluginsRemovesThePlugins)
{
  const auto &effect = add_effect ("Effect");
  auto       &bus = add_audio_bus ();
  auto *      plugin = add_plugin_to (effect, bus);
  ASSERT_NE (plugin, nullptr);

  controller_->removePlugins ({ plugin });

  EXPECT_EQ (reporter_harness_->posted ().size (), 0u);
  EXPECT_EQ (bus.channel ()->inserts ()->rowCount (), 0);
  undo_stack_->undo ();
  EXPECT_EQ (names_in (*bus.channel ()->inserts ()), names ({ "Effect" }));
}

// removePlugins, copyPlugins and cutPlugins without a plugin are
// refused, and the clipboard keeps its contents
TEST_F (PluginControllerTest, AnEmptyListOfPluginsIsRefused)
{
  plugins::Plugin * null_plugin = nullptr;

  controller_->removePlugins ({});
  EXPECT_FALSE (controller_->copyPlugins ({}));
  EXPECT_FALSE (controller_->copyPlugins ({ null_plugin }));
  EXPECT_FALSE (controller_->cutPlugins ({ null_plugin }));

  EXPECT_EQ (reporter_harness_->posted ().size (), 4u);
  EXPECT_FALSE (clipboard_.has_plugins ());
  EXPECT_EQ (undo_stack_->count (), 0);
}

// ============================================================================
// Clipboard
// ============================================================================

// canPastePlugins follows the clipboard
TEST_F (PluginControllerTest, CanPastePluginsFollowsTheClipboard)
{
  EXPECT_FALSE (controller_->canPastePlugins ());
  QSignalSpy changed (
    controller_.get (), &PluginController::canPastePluginsChanged);
  const auto &effect = add_effect ("Effect");
  auto       &bus = add_audio_bus ();
  auto *      plugin = add_plugin_to (effect, bus);
  ASSERT_NE (plugin, nullptr);

  EXPECT_TRUE (controller_->copyPlugins ({ plugin }));

  EXPECT_TRUE (controller_->canPastePlugins ());
  EXPECT_EQ (changed.count (), 1);
}

// pastePlugins with an empty clipboard is refused, and nothing is
// attached
TEST_F (PluginControllerTest, PastePluginsWithAnEmptyClipboardIsRefused)
{
  auto      &bus = add_audio_bus ();
  QSignalSpy attached (controller_.get (), &PluginController::pluginsAttached);

  controller_->pastePlugins (bus.channel ()->inserts ());

  ASSERT_EQ (reporter_harness_->posted ().size (), 1u);
  EXPECT_TRUE (refusal_reason ().contains ("empty"));
  EXPECT_EQ (attached.count (), 0);
  EXPECT_EQ (bus.channel ()->inserts ()->rowCount (), 0);
  EXPECT_EQ (undo_stack_->count (), 0);
}

// pastePlugins puts a new plugin in the target group, keeps the
// original in its group, and names the new plugin in pluginsAttached
TEST_F (PluginControllerTest, PastePluginsPutsANewPluginInTheTargetGroup)
{
  const auto &effect = add_effect ("Effect");
  auto       &source = add_audio_bus ();
  auto       &target = add_audio_bus ();
  auto *      plugin = add_plugin_to (effect, source);
  ASSERT_NE (plugin, nullptr);
  QSignalSpy attached (controller_.get (), &PluginController::pluginsAttached);
  ASSERT_TRUE (controller_->copyPlugins ({ plugin }));

  controller_->pastePlugins (target.channel ()->inserts ());

  // a bundled plugin instantiates in the call, so pluginsAttached comes
  // in the call
  ASSERT_EQ (attached.count (), 1);
  const auto attached_args = attached.takeFirst ();
  EXPECT_EQ (
    attached_args.at (0).value<plugins::PluginGroup *> (),
    target.channel ()->inserts ());
  const auto attached_uuids = attached_args.at (1).toStringList ();
  ASSERT_EQ (attached_uuids.size (), 1);
  const auto pasted_uuid =
    utils::Utf8String::from_qstring (attached_uuids.front ()).str ();
  EXPECT_NE (pasted_uuid, operations::uuid_to_string (*plugin));
  EXPECT_EQ (
    uuids_in (*target.channel ()->inserts ()),
    (std::vector<std::string>{ pasted_uuid }));
  EXPECT_EQ (names_in (*target.channel ()->inserts ()), names ({ "Effect" }));
  EXPECT_EQ (names_in (*source.channel ()->inserts ()), names ({ "Effect" }));
}

// pastePlugins puts the plugins at the position given
TEST_F (PluginControllerTest, PastePluginsPutsThePluginsAtThePositionGiven)
{
  const auto &effect = add_effect ("Effect");
  const auto &other = add_effect ("Other");
  auto       &source = add_audio_bus ();
  auto       &target = add_audio_bus ();
  auto *      plugin = add_plugin_to (effect, source);
  ASSERT_NE (plugin, nullptr);
  ASSERT_NE (add_plugin_to (other, target), nullptr);
  ASSERT_TRUE (controller_->copyPlugins ({ plugin }));

  controller_->pastePlugins (target.channel ()->inserts (), 0);

  EXPECT_EQ (
    names_in (*target.channel ()->inserts ()), names ({ "Effect", "Other" }));
}

// pastePlugins of a plugin that the target cannot take is refused,
// with the reason, and nothing is pasted
TEST_F (PluginControllerTest, PastePluginsRefusesAPluginOfAnotherKind)
{
  const auto &instrument = add_instrument ("Instrument");
  auto       &target = add_audio_bus ();
  auto *      plugin = add_plugin_to (instrument, add_instrument_track ());
  ASSERT_NE (plugin, nullptr);
  ASSERT_TRUE (controller_->copyPlugins ({ plugin }));
  QSignalSpy attached (controller_.get (), &PluginController::pluginsAttached);
  const auto undo_count = undo_stack_->count ();

  controller_->pastePlugins (target.channel ()->inserts ());

  ASSERT_EQ (reporter_harness_->posted ().size (), 1u);
  EXPECT_TRUE (refusal_reason ().contains ("cannot join"));
  EXPECT_EQ (attached.count (), 0);
  EXPECT_EQ (target.channel ()->inserts ()->rowCount (), 0);
  EXPECT_EQ (undo_stack_->count (), undo_count);
}

// pastePlugins of a plugin that is not installed any more is refused,
// and the project keeps its plugins
TEST_F (PluginControllerTest, PastePluginsRefusesAPluginThatIsNotInstalled)
{
  const auto &effect = add_effect ("Effect");
  auto       &source = add_audio_bus ();
  auto       &target = add_audio_bus ();
  auto *      plugin = add_plugin_to (effect, source);
  ASSERT_NE (plugin, nullptr);
  ASSERT_TRUE (controller_->copyPlugins ({ plugin }));
  // With an empty catalog the imported copy has no installed plugin
  plugin_catalog_->clear ();
  const auto plugin_count =
    project_->get_registry ().count_matching<plugins::Plugin> ();

  controller_->pastePlugins (target.channel ()->inserts ());

  ASSERT_EQ (reporter_harness_->posted ().size (), 1u);
  EXPECT_TRUE (refusal_reason ().contains ("not installed"));
  EXPECT_EQ (target.channel ()->inserts ()->rowCount (), 0);
  EXPECT_EQ (
    project_->get_registry ().count_matching<plugins::Plugin> (), plugin_count);
}

// pastePlugins puts an instrument in an instrument group that holds
// none, and refuses a second one for a track
TEST_F (PluginControllerTest, PastePluginsIntoAnInstrumentGroup)
{
  const auto &instrument = add_instrument ("Instrument");
  auto *      plugin = add_plugin_to (instrument, add_instrument_track ());
  ASSERT_NE (plugin, nullptr);
  ASSERT_TRUE (controller_->copyPlugins ({ plugin }));
  auto &target = add_instrument_track ();

  controller_->pastePlugins (target.channel ()->instruments ());
  EXPECT_EQ (
    names_in (*target.channel ()->instruments ()), names ({ "Instrument" }));
  EXPECT_EQ (reporter_harness_->posted ().size (), 0u);

  controller_->pastePlugins (target.channel ()->instruments ());
  ASSERT_EQ (reporter_harness_->posted ().size (), 1u);
  EXPECT_TRUE (refusal_reason ().contains ("holds one plugin"));
  EXPECT_EQ (target.channel ()->instruments ()->rowCount (), 1);
}

// cutPlugins removes the plugins in one undo step and puts them on the
// clipboard; pastePlugins restores them elsewhere
TEST_F (
  PluginControllerTest,
  CutPluginsRemovesThePluginsAndPastePluginsRestoresThem)
{
  const auto &effect = add_effect ("Effect");
  auto       &source = add_audio_bus ();
  auto       &target = add_audio_bus ();
  auto *      plugin = add_plugin_to (effect, source);
  ASSERT_NE (plugin, nullptr);
  const auto undo_count = undo_stack_->count ();

  EXPECT_TRUE (controller_->cutPlugins ({ plugin }));

  EXPECT_EQ (source.channel ()->inserts ()->rowCount (), 0);
  EXPECT_TRUE (clipboard_.has_plugins ());
  EXPECT_EQ (undo_stack_->count (), undo_count + 1);
  undo_stack_->undo ();
  EXPECT_EQ (names_in (*source.channel ()->inserts ()), names ({ "Effect" }));

  controller_->pastePlugins (target.channel ()->inserts ());
  EXPECT_EQ (names_in (*target.channel ()->inserts ()), names ({ "Effect" }));
  EXPECT_TRUE (clipboard_.has_plugins ());
}

// duplicatePlugins puts the copies in the group of the plugins and
// leaves the clipboard as it is
TEST_F (PluginControllerTest, DuplicatePluginsKeepsTheClipboard)
{
  const auto &copied = add_effect ("Copied");
  const auto &duplicated = add_effect ("Duplicated");
  auto       &bus = add_audio_bus ();
  auto *      copied_plugin = add_plugin_to (copied, bus);
  auto *      duplicated_plugin = add_plugin_to (duplicated, bus);
  ASSERT_NE (copied_plugin, nullptr);
  ASSERT_NE (duplicated_plugin, nullptr);
  ASSERT_TRUE (controller_->copyPlugins ({ copied_plugin }));
  ASSERT_TRUE (clipboard_.payload ().has_value ());
  const auto copied_root = clipboard_.payload ()->roots ().front ();
  QSignalSpy attached (controller_.get (), &PluginController::pluginsAttached);

  controller_->duplicatePlugins (
    { duplicated_plugin }, bus.channel ()->inserts ());

  ASSERT_EQ (attached.count (), 1);
  EXPECT_EQ (attached.at (0).at (1).toStringList ().size (), 1);
  EXPECT_EQ (
    names_in (*bus.channel ()->inserts ()),
    names ({ "Copied", "Duplicated", "Duplicated" }));
  ASSERT_TRUE (clipboard_.payload ().has_value ());
  EXPECT_EQ (clipboard_.payload ()->roots ().size (), 1);
  EXPECT_EQ (clipboard_.payload ()->roots ().front (), copied_root);
}

// duplicatePlugins puts the copies after the last of the plugins
TEST_F (PluginControllerTest, DuplicatePluginsPutsTheCopiesAfterTheLastPlugin)
{
  const auto &first = add_effect ("First");
  const auto &second = add_effect ("Second");
  auto       &bus = add_audio_bus ();
  auto *      first_plugin = add_plugin_to (first, bus);
  ASSERT_NE (first_plugin, nullptr);
  ASSERT_NE (add_plugin_to (second, bus), nullptr);

  controller_->duplicatePlugins ({ first_plugin }, bus.channel ()->inserts ());

  EXPECT_EQ (
    names_in (*bus.channel ()->inserts ()),
    names ({ "First", "First", "Second" }));
}

// duplicatePlugins of plugins that are in two groups is refused, with
// the reason
TEST_F (PluginControllerTest, DuplicatePluginsOfTwoGroupsIsRefused)
{
  const auto &effect = add_effect ("Effect");
  const auto &modulator = add_modulator ("Modulator");
  auto       &bus = add_audio_bus ();
  auto *      effect_plugin = add_plugin_to (effect, bus);
  auto *      modulator_plugin = add_plugin_to (modulator, bus);
  ASSERT_NE (effect_plugin, nullptr);
  ASSERT_NE (modulator_plugin, nullptr);

  controller_->duplicatePlugins (
    { effect_plugin, modulator_plugin }, bus.channel ()->inserts ());

  ASSERT_EQ (reporter_harness_->posted ().size (), 1u);
  EXPECT_TRUE (refusal_reason ().contains ("one group"));
  EXPECT_EQ (bus.channel ()->inserts ()->rowCount (), 1);
  EXPECT_EQ (bus.modulators ()->rowCount (), 1);
}

// One undo removes the pasted plugins, and one redo brings them back
TEST_F (PluginControllerTest, UndoRemovesThePastedPlugins)
{
  const auto &effect = add_effect ("Effect");
  auto       &source = add_audio_bus ();
  auto       &target = add_audio_bus ();
  auto *      plugin = add_plugin_to (effect, source);
  ASSERT_NE (plugin, nullptr);
  ASSERT_TRUE (controller_->copyPlugins ({ plugin }));
  controller_->pastePlugins (target.channel ()->inserts ());
  ASSERT_EQ (target.channel ()->inserts ()->rowCount (), 1);

  undo_stack_->undo ();
  EXPECT_EQ (target.channel ()->inserts ()->rowCount (), 0);
  undo_stack_->redo ();
  EXPECT_EQ (target.channel ()->inserts ()->rowCount (), 1);
}

// ============================================================================
// Plugins that instantiate asynchronously
// ============================================================================

// A pasted plugin that fails to instantiate is refused, with the
// reason, and nothing joins the group. The plugin of the copy gets
// instantiated by the factory of the project, which cannot load the
// plugin because no plugin is installed at its location.
TEST_F (PluginControllerTest, APastedPluginThatFailsToInstantiateIsRefused)
{
  const auto &slow = plugin_factory_->add_ladspa_plugin ("Slow");
  auto       &source = add_audio_bus ();
  auto       &target = add_audio_bus ();
  const auto  added = add_plugin (slow, &source);
  ASSERT_TRUE (added.applied ()) << added.message;
  ASSERT_TRUE (added.job.has_value ());
  plugin_factory_->finish_next ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (
      operations_->environment ().jobs (), added.job->id));
  auto * plugin = plugin_of (added);
  ASSERT_NE (plugin, nullptr);
  ASSERT_TRUE (controller_->copyPlugins ({ plugin }));
  QSignalSpy posted (
    reporter_harness_->center (), &NotificationCenter::notificationPosted);
  QSignalSpy attached (controller_.get (), &PluginController::pluginsAttached);

  controller_->pastePlugins (target.channel ()->inserts ());
  if (posted.isEmpty ())
    {
      ASSERT_TRUE (posted.wait (5000));
    }

  EXPECT_TRUE (refusal_reason ().contains ("failed to instantiate"));
  EXPECT_EQ (attached.count (), 0);
  EXPECT_EQ (target.channel ()->inserts ()->rowCount (), 0);
}

} // namespace zrythm::frontends::gui
