// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "frontends/gui/backend/track_controller.h"
#include "structure/project/port_connections_manager.h"
#include "structure/tracks/audio_group_track.h"
#include "structure/tracks/channel_send_routing.h"
#include "structure/tracks/singleton_tracks.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/track_routing.h"
#include "undo/undo_stack.h"
#include "utils/composite_object_registry.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/utf8_string.h"

#include "helpers/arranger_object_parts.h"
#include "helpers/mock_undo_stack.h"
#include "helpers/scoped_qcoreapplication.h"
#include "helpers/sidechain_test_plugin.h"

#include "operations/builtin_operations.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include "operations/track_operations.h"
#include "unit/dsp/graph_helpers.h"
#include "unit/frontends/gui/backend/operation_reporter_test.h"
#include "unit/structure/tracks/mock_track.h"
#include <gtest/gtest.h>

namespace zrythm::frontends::gui
{
class TrackControllerTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    track = mock_track_factory.createMockTrack (
      structure::tracks::Track::Type::Audio);
    track->setName ("Original Track Name");
    track->setColor (QColor ("red"));
    undo_stack = test_helpers::create_mock_undo_stack ();
    track_controller = std::make_unique<TrackController> ();
    track_controller->setTrack (track.get ());
  }

  structure::tracks::MockTrackFactory           mock_track_factory;
  std::unique_ptr<structure::tracks::MockTrack> track;
  std::unique_ptr<undo::UndoStack>              undo_stack;
  std::unique_ptr<TrackController>              track_controller;
};

// ============================================================================
// Basic TrackController Tests (using MockTrack)
// ============================================================================

// Test initial state
TEST_F (TrackControllerTest, InitialState)
{
  EXPECT_EQ (track->name (), QString ("Original Track Name"));
  EXPECT_EQ (undo_stack->count (), 0);
  EXPECT_EQ (undo_stack->index (), 0);
}

// ============================================================================
// Methods dispatching through the operations registry (real track services)
// ============================================================================

class TrackControllerDispatchTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    app_ = std::make_unique<test_helpers::ScopedQCoreApplication> ();
    structure::tracks::FinalTrackDependencies factory_deps{
      tempo_map_wrapper_, object_registry_, soloed_tracks_exist_getter_, {}
    };
    track_factory_ = std::make_unique<structure::tracks::TrackFactory> (
      [factory_deps] { return factory_deps; });
    track_collection_ =
      std::make_unique<structure::tracks::TrackCollection> (object_registry_);
    track_routing_ =
      std::make_unique<structure::tracks::TrackRouting> (object_registry_);
    channel_send_routing_ = std::make_unique<
      structure::tracks::ChannelSendRouting> (*track_collection_);

    undo_stack_ = std::make_unique<undo::UndoStack> ([] (auto callback, bool) {
      callback ();
    });

    port_connections_manager_ =
      std::make_unique<structure::project::PortConnectionsManager> ();

    auto track_ref =
      track_factory_->create_empty_track<structure::tracks::AudioTrack> ();
    track_ = track_ref.get ();
    track_->setName ("Original Track Name");
    track_collection_->add_track (track_ref);

    operations::register_builtin_operations (registry_);
    arranger_parts_ = std::make_unique<test_helpers::ArrangerObjectParts> (
      tempo_map_wrapper_, object_registry_, *track_collection_);
    environment_ = std::make_unique<operations::OperationEnvironment> (
      composite_registry_, object_registry_, *undo_stack_, *track_collection_,
      *track_factory_, *track_routing_, *channel_send_routing_,
      singleton_tracks_, *port_connections_manager_,
      arranger_parts_->arranger_object_factory (),
      arranger_parts_->tempo_object_manager (), tempo_map_wrapper_,
      arranger_parts_->scenes ());
    dispatcher_ = std::make_unique<operations::OperationDispatcher> (
      registry_, *environment_);
    reporter_harness_ =
      std::make_unique<OperationReporterHarness> (*undo_stack_);

    track_controller_ = std::make_unique<TrackController> ();
    track_controller_->setTrack (track_);
    track_controller_->setOperationDispatcher (dispatcher_.get ());
    track_controller_->setOperationReporter (reporter_harness_->reporter ());
  }

  void TearDown () override
  {
    track_controller_.reset ();
    reporter_harness_.reset ();
    dispatcher_.reset ();
    environment_.reset ();
    app_.reset ();
  }

  std::unique_ptr<test_helpers::ScopedQCoreApplication> app_;
  dsp::TempoMap                  tempo_map_{ units::sample_rate (44100.0) };
  dsp::TempoMapWrapper           tempo_map_wrapper_{ tempo_map_ };
  utils::ObjectRegistry          object_registry_;
  utils::ObjectRegistry          app_registry_;
  utils::CompositeObjectRegistry composite_registry_{
    object_registry_, app_registry_
  };
  structure::tracks::SoloedTracksExistGetter soloed_tracks_exist_getter_{ [] {
    return false;
  } };
  structure::tracks::SingletonTracks singleton_tracks_;

  std::unique_ptr<structure::tracks::TrackFactory>       track_factory_;
  std::unique_ptr<structure::tracks::TrackCollection>    track_collection_;
  std::unique_ptr<structure::tracks::TrackRouting>       track_routing_;
  std::unique_ptr<structure::tracks::ChannelSendRouting> channel_send_routing_;
  std::unique_ptr<structure::project::PortConnectionsManager>
                                                     port_connections_manager_;
  std::unique_ptr<undo::UndoStack>                   undo_stack_;
  operations::OperationRegistry                      registry_;
  std::unique_ptr<test_helpers::ArrangerObjectParts> arranger_parts_;
  std::unique_ptr<operations::OperationEnvironment>  environment_;
  std::unique_ptr<operations::OperationDispatcher>   dispatcher_;
  std::unique_ptr<OperationReporterHarness>          reporter_harness_;
  std::unique_ptr<TrackController>                   track_controller_;
  structure::tracks::Track *                         track_{};
};

// Test rename through the registry, with undo and redo
TEST_F (TrackControllerDispatchTest, RenameAppliesUndoesAndRedoes)
{
  track_controller_->rename ("New Track Name");

  EXPECT_EQ (track_->name (), QString ("New Track Name"));
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_TRUE (undo_stack_->canUndo ());

  undo_stack_->undo ();
  EXPECT_EQ (track_->name (), QString ("Original Track Name"));

  undo_stack_->redo ();
  EXPECT_EQ (track_->name (), QString ("New Track Name"));
}

// Test the command text the rename leaves in the history
TEST_F (TrackControllerDispatchTest, RenameCommandText)
{
  track_controller_->rename ("Test Name");

  EXPECT_EQ (undo_stack_->text (0), QString ("Rename Track"));
}

// An empty name is refused: the name stays unchanged and the history
// stays empty
TEST_F (TrackControllerDispatchTest, RenameRefusesEmptyName)
{
  track_controller_->rename ("");

  EXPECT_EQ (track_->name (), QString ("Original Track Name"));
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Rename without a dispatcher wired does nothing
TEST_F (TrackControllerDispatchTest, RenameWithoutDispatcherIsIgnored)
{
  track_controller_->setOperationDispatcher (nullptr);

  track_controller_->rename ("New Track Name");

  EXPECT_EQ (track_->name (), QString ("Original Track Name"));
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Rename without a reporter wired does nothing
TEST_F (TrackControllerDispatchTest, RenameWithoutReporterIsIgnored)
{
  track_controller_->setOperationReporter (nullptr);

  track_controller_->rename ("New Track Name");

  EXPECT_EQ (track_->name (), QString ("Original Track Name"));
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Set color through the registry, with undo and redo
TEST_F (TrackControllerDispatchTest, SetColorAppliesUndoesAndRedoes)
{
  track_->setColor (QColor ("#FF0000"));
  track_controller_->setColor (QColor ("#00FF00"));

  EXPECT_EQ (track_->color (), QColor ("#00FF00"));
  EXPECT_EQ (undo_stack_->count (), 1);

  undo_stack_->undo ();
  EXPECT_EQ (track_->color (), QColor ("#FF0000"));

  undo_stack_->redo ();
  EXPECT_EQ (track_->color (), QColor ("#00FF00"));
}

// Test the command text a color change leaves in the history
TEST_F (TrackControllerDispatchTest, SetColorCommandText)
{
  track_controller_->setColor (QColor ("#123456"));

  EXPECT_EQ (undo_stack_->text (0), QString ("Change Track Color"));
}

// Resetting the color clears the stored color and undo restores it
TEST_F (TrackControllerDispatchTest, UnsetColorClearsStoredColorAndUndoes)
{
  track_->setColor (QColor ("#FF0000"));
  track_controller_->unsetColor ();

  EXPECT_FALSE (track_->useColor ());
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QString ("Reset Track Color"));

  undo_stack_->undo ();
  EXPECT_TRUE (track_->useColor ());
  EXPECT_EQ (track_->color (), QColor ("#FF0000"));
}

// A track without a stored color has nothing to reset
TEST_F (TrackControllerDispatchTest, UnsetColorWithoutStoredColorPushesNothing)
{
  ASSERT_FALSE (track_->useColor ());

  track_controller_->unsetColor ();

  EXPECT_EQ (undo_stack_->count (), 0);
}

// Setting the color a track already stores is not a change
TEST_F (TrackControllerDispatchTest, SetColorToStoredColorPushesNothing)
{
  track_->setColor (QColor ("#00FF00"));
  track_controller_->setColor (QColor ("#00FF00"));

  EXPECT_EQ (undo_stack_->count (), 0);
}

// Color changes without a dispatcher wired do nothing
TEST_F (TrackControllerDispatchTest, ColorChangesWithoutDispatcherAreIgnored)
{
  track_controller_->setOperationDispatcher (nullptr);

  track_controller_->setColor (QColor ("#00FF00"));
  track_controller_->unsetColor ();

  EXPECT_FALSE (track_->useColor ());
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Set comment through the registry, with undo and redo
TEST_F (TrackControllerDispatchTest, SetCommentAppliesUndoesAndRedoes)
{
  track_->setComment ("Initial comment");
  track_controller_->setComment ("New comment");

  EXPECT_EQ (track_->comment (), QString ("New comment"));
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QString ("Change Track Comment"));

  undo_stack_->undo ();
  EXPECT_EQ (track_->comment (), QString ("Initial comment"));

  undo_stack_->redo ();
  EXPECT_EQ (track_->comment (), QString ("New comment"));
}

// Setting the comment a track already stores is not a change
TEST_F (TrackControllerDispatchTest, SetCommentToStoredCommentPushesNothing)
{
  track_->setComment ("Same comment");
  track_controller_->setComment ("Same comment");

  EXPECT_EQ (undo_stack_->count (), 0);
}

// An empty comment clears the comment and undo restores it
TEST_F (TrackControllerDispatchTest, EmptyCommentClearsAndUndoes)
{
  track_->setComment ("Initial comment");
  track_controller_->setComment ("");
  EXPECT_TRUE (track_->comment ().isEmpty ());
  EXPECT_EQ (undo_stack_->count (), 1);

  undo_stack_->undo ();
  EXPECT_EQ (track_->comment (), QString ("Initial comment"));
}

// A comment over the size limit is refused
TEST_F (TrackControllerDispatchTest, OverlongCommentIsRefused)
{
  track_controller_->setComment (
    QString (operations::kMaxTrackCommentBytes + 1, 'a'));

  EXPECT_TRUE (track_->comment ().isEmpty ());
  EXPECT_EQ (undo_stack_->count (), 0);
}

// The comment limit counts UTF-8 bytes, not characters: 2048 two-byte
// characters fit, 2049 do not
TEST_F (TrackControllerDispatchTest, CommentLimitCountsBytesNotCharacters)
{
  const QString at_limit (2048, QChar (0x00E9));
  track_controller_->setComment (at_limit);
  EXPECT_EQ (track_->comment (), at_limit);
  EXPECT_EQ (undo_stack_->count (), 1);

  const QString over_limit (2049, QChar (0x00E9));
  track_controller_->setComment (over_limit);
  EXPECT_EQ (track_->comment (), at_limit);
  EXPECT_EQ (undo_stack_->count (), 1);
}

// Set timebase through the registry, with undo and redo. An audio
// track stores an Absolute override from construction.
TEST_F (TrackControllerDispatchTest, SetTimebaseAppliesUndoesAndRedoes)
{
  ASSERT_EQ (
    track_->timebaseProvider ()->effectiveTimebase (), dsp::Timebase::Absolute);
  ASSERT_EQ (
    track_->timebaseProvider ()->overrideValue (),
    std::optional{ dsp::Timebase::Absolute });

  track_controller_->setTimebase (dsp::Timebase::Musical);
  EXPECT_EQ (
    track_->timebaseProvider ()->effectiveTimebase (), dsp::Timebase::Musical);
  EXPECT_EQ (
    track_->timebaseProvider ()->overrideValue (),
    std::optional{ dsp::Timebase::Musical });
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QString ("Change Timebase"));

  undo_stack_->undo ();
  EXPECT_EQ (
    track_->timebaseProvider ()->effectiveTimebase (), dsp::Timebase::Absolute);
  EXPECT_EQ (
    track_->timebaseProvider ()->overrideValue (),
    std::optional{ dsp::Timebase::Absolute });

  undo_stack_->redo ();
  EXPECT_EQ (
    track_->timebaseProvider ()->effectiveTimebase (), dsp::Timebase::Musical);
}

// Setting the override a track already stores is not a change
TEST_F (TrackControllerDispatchTest, SetTimebaseToStoredOverridePushesNothing)
{
  track_controller_->setTimebase (dsp::Timebase::Musical);
  ASSERT_EQ (undo_stack_->count (), 1);

  track_controller_->setTimebase (dsp::Timebase::Musical);

  EXPECT_EQ (undo_stack_->count (), 1);
}

// Comment and timebase changes without a dispatcher wired do nothing
TEST_F (
  TrackControllerDispatchTest,
  CommentAndTimebaseWithoutDispatcherAreIgnored)
{
  track_controller_->setOperationDispatcher (nullptr);

  track_controller_->setComment ("New comment");
  track_controller_->setTimebase (dsp::Timebase::Musical);

  EXPECT_TRUE (track_->comment ().isEmpty ());
  EXPECT_EQ (
    track_->timebaseProvider ()->effectiveTimebase (), dsp::Timebase::Absolute);
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Route the track through the registry, with undo and redo
TEST_F (TrackControllerDispatchTest, SetOutputTrackAppliesUndoesAndRedoes)
{
  auto dest_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  auto * dest = dest_ref.get_object_as<structure::tracks::AudioGroupTrack> ();

  track_controller_->setOutputTrack (dest);
  EXPECT_FALSE (track_routing_->getOutputTrack (track_).isNull ());
  EXPECT_EQ (undo_stack_->count (), 1);

  undo_stack_->undo ();
  EXPECT_TRUE (track_routing_->getOutputTrack (track_).isNull ());

  undo_stack_->redo ();
  EXPECT_FALSE (track_routing_->getOutputTrack (track_).isNull ());
}

// Unrouting clears the route and undo restores it
TEST_F (TrackControllerDispatchTest, SetOutputTrackToNullClearsAndUndoes)
{
  auto dest_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  auto * dest = dest_ref.get_object_as<structure::tracks::AudioGroupTrack> ();
  track_controller_->setOutputTrack (dest);
  ASSERT_FALSE (track_routing_->getOutputTrack (track_).isNull ());

  track_controller_->setOutputTrack (nullptr);
  EXPECT_TRUE (track_routing_->getOutputTrack (track_).isNull ());
  EXPECT_EQ (undo_stack_->count (), 2);

  undo_stack_->undo ();
  EXPECT_FALSE (track_routing_->getOutputTrack (track_).isNull ());
}

// Unrouting a track without a route is not a change
TEST_F (TrackControllerDispatchTest, UnrouteWithoutRoutePushesNothing)
{
  track_controller_->setOutputTrack (nullptr);

  EXPECT_EQ (undo_stack_->count (), 0);
}

// Routing to the track's current target is not a change
TEST_F (TrackControllerDispatchTest, RouteToCurrentTargetPushesNothing)
{
  auto dest_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  auto * dest = dest_ref.get_object_as<structure::tracks::AudioGroupTrack> ();
  track_controller_->setOutputTrack (dest);
  ASSERT_EQ (undo_stack_->count (), 1);

  track_controller_->setOutputTrack (dest);

  EXPECT_EQ (undo_stack_->count (), 1);
}

// A routing that would close a cycle is refused without a command
TEST_F (TrackControllerDispatchTest, SetOutputTrackRefusesCycle)
{
  auto group1_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  auto * group1 =
    group1_ref.get_object_as<structure::tracks::AudioGroupTrack> ();
  auto group2_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  auto * group2 =
    group2_ref.get_object_as<structure::tracks::AudioGroupTrack> ();

  // Chain: track_ -> group1 -> group2
  track_controller_->setOutputTrack (group1);
  ASSERT_EQ (undo_stack_->count (), 1);

  track_controller_->setTrack (group1);
  track_controller_->setOutputTrack (group2);
  ASSERT_EQ (undo_stack_->count (), 2);

  // Routing group2 back to group1 would close the cycle
  track_controller_->setTrack (group2);
  track_controller_->setOutputTrack (group1);

  EXPECT_TRUE (track_routing_->getOutputTrack (group2).isNull ());
  EXPECT_EQ (undo_stack_->count (), 2);
}

// A routing between incompatible signal types is refused without a command
TEST_F (TrackControllerDispatchTest, SetOutputTrackRefusesSignalTypeMismatch)
{
  auto dest_ref =
    track_factory_->create_empty_track<structure::tracks::MidiGroupTrack> ();
  auto * dest = dest_ref.get_object_as<structure::tracks::MidiGroupTrack> ();

  track_controller_->setOutputTrack (dest);

  EXPECT_TRUE (track_routing_->getOutputTrack (track_).isNull ());
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Routing to a track that is not a routing target is refused
TEST_F (TrackControllerDispatchTest, SetOutputTrackRefusesNonTargetTrack)
{
  auto dest_ref =
    track_factory_->create_empty_track<structure::tracks::AudioTrack> ();
  auto * dest = dest_ref.get_object_as<structure::tracks::AudioTrack> ();

  track_controller_->setOutputTrack (dest);

  EXPECT_TRUE (track_routing_->getOutputTrack (track_).isNull ());
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Routing to the same track is refused
TEST_F (TrackControllerDispatchTest, SetOutputTrackRefusesSelf)
{
  track_controller_->setOutputTrack (track_);

  EXPECT_TRUE (track_routing_->getOutputTrack (track_).isNull ());
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Routing changes without a dispatcher wired do nothing
TEST_F (TrackControllerDispatchTest, RoutingWithoutDispatcherIsIgnored)
{
  auto dest_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  auto * dest = dest_ref.get_object_as<structure::tracks::AudioGroupTrack> ();
  track_controller_->setOperationDispatcher (nullptr);

  track_controller_->setOutputTrack (dest);

  EXPECT_TRUE (track_routing_->getOutputTrack (track_).isNull ());
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Add a send through the registry, with undo and redo
TEST_F (TrackControllerDispatchTest, AddSendAppendsAndUndoes)
{
  track_controller_->addSend (false);

  EXPECT_EQ (track_->channel ()->sends ()->get_sends ().size (), 1);
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QString ("Add Channel Send"));

  undo_stack_->undo ();
  EXPECT_EQ (track_->channel ()->sends ()->get_sends ().size (), 0);

  undo_stack_->redo ();
  EXPECT_EQ (track_->channel ()->sends ()->get_sends ().size (), 1);
}

// Remove a send through the registry, with undo and redo
TEST_F (TrackControllerDispatchTest, RemoveSendRemovesAndUndoes)
{
  track_controller_->addSend (false);
  auto * send = track_->channel ()->sends ()->get_sends ().back ().get ();
  ASSERT_EQ (undo_stack_->count (), 1);

  track_controller_->removeSend (send);
  EXPECT_EQ (track_->channel ()->sends ()->get_sends ().size (), 0);
  EXPECT_EQ (undo_stack_->count (), 2);
  EXPECT_EQ (undo_stack_->text (1), QString ("Remove Channel Send"));

  undo_stack_->undo ();
  EXPECT_EQ (track_->channel ()->sends ()->get_sends ().size (), 1);
}

// Flipping a send's tap point is undoable; setting it to the tap
// point the send already has is not a change
TEST_F (TrackControllerDispatchTest, SetSendPrefaderFlipsAndUndoes)
{
  track_controller_->addSend (false);
  auto * send = track_->channel ()->sends ()->get_sends ().back ().get ();
  ASSERT_FALSE (send->isPrefader ());

  track_controller_->setSendPrefader (send, true);
  EXPECT_TRUE (send->isPrefader ());
  EXPECT_EQ (undo_stack_->count (), 2);

  undo_stack_->undo ();
  EXPECT_FALSE (send->isPrefader ());

  track_controller_->setSendPrefader (send, false);
  EXPECT_EQ (undo_stack_->count (), 2);
}

// Send changes without a dispatcher wired do nothing
TEST_F (TrackControllerDispatchTest, SendChangesWithoutDispatcherAreIgnored)
{
  track_controller_->setOperationDispatcher (nullptr);

  track_controller_->addSend (false);

  EXPECT_EQ (track_->channel ()->sends ()->get_sends ().size (), 0);
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Point a send at a track through the registry, with undo and redo
TEST_F (TrackControllerDispatchTest, SetSendTargetTrackRoutesAndUndoes)
{
  auto group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  auto * group = group_ref.get ();
  track_collection_->add_track (group_ref);
  track_controller_->addSend (false);
  auto * send = track_->channel ()->sends ()->get_sends ().back ().get ();
  ASSERT_EQ (undo_stack_->count (), 1);

  track_controller_->setSendTargetTrack (send, group);

  EXPECT_EQ (undo_stack_->count (), 2);
  ASSERT_TRUE (send->destination_port ().has_value ());
  EXPECT_EQ (
    send->destination_port ()->id (),
    group->get_track_processor ()->get_stereo_in_port ().get_uuid ());

  undo_stack_->undo ();
  EXPECT_FALSE (send->has_destination ());

  undo_stack_->redo ();
  EXPECT_TRUE (send->has_destination ());
}

// A null destination clears the send's target, with undo
TEST_F (TrackControllerDispatchTest, ClearSendTargetClearsAndUndoes)
{
  auto group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  track_collection_->add_track (group_ref);
  track_controller_->addSend (false);
  auto * send = track_->channel ()->sends ()->get_sends ().back ().get ();
  track_controller_->setSendTargetTrack (send, group_ref.get ());
  ASSERT_TRUE (send->has_destination ());

  track_controller_->setSendTargetTrack (send, nullptr);

  EXPECT_FALSE (send->has_destination ());
  EXPECT_EQ (undo_stack_->count (), 3);

  undo_stack_->undo ();
  EXPECT_TRUE (send->has_destination ());
}

// A send that belongs to another track is refused and left unchanged
TEST_F (TrackControllerDispatchTest, SendTargetChangesForForeignSendAreRefused)
{
  auto group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  track_collection_->add_track (group_ref);
  auto other_ref =
    track_factory_->create_empty_track<structure::tracks::AudioTrack> ();
  auto * other = other_ref.get ();
  track_collection_->add_track (other_ref);
  other->channel ()->sends ()->append_send (false);
  auto * foreign_send =
    other->channel ()->sends ()->get_sends ().front ().get ();

  track_controller_->setSendTargetTrack (foreign_send, group_ref.get ());

  EXPECT_FALSE (foreign_send->has_destination ());
  EXPECT_EQ (undo_stack_->count (), 0);
}

// Send routing without a dispatcher wired does nothing
TEST_F (TrackControllerDispatchTest, SendTargetChangesWithoutDispatcherAreIgnored)
{
  auto group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  track_collection_->add_track (group_ref);
  track_controller_->addSend (false);
  auto * send = track_->channel ()->sends ()->get_sends ().back ().get ();
  track_controller_->setOperationDispatcher (nullptr);

  track_controller_->setSendTargetTrack (send, group_ref.get ());
  track_controller_->setSendTargetTrack (send, nullptr);

  EXPECT_FALSE (send->has_destination ());
  EXPECT_EQ (undo_stack_->count (), 1);
}

// Point a send at a plugin sidechain input through the registry, with undo
TEST_F (TrackControllerDispatchTest, SetSendTargetPortRoutesSidechainAndUndoes)
{
  auto group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  auto * group = group_ref.get ();
  track_collection_->add_track (group_ref);
  auto plugin_ref = utils::create_object<plugins::SidechainTestPlugin> (
    object_registry_, object_registry_);
  group->channel ()->inserts ()->append_plugin (plugin_ref);
  auto * sidechain_in =
    plugin_ref->get_all_input_ports ().at (1).get_object_as<dsp::AudioPort> ();
  track_controller_->addSend (false);
  auto * send = track_->channel ()->sends ()->get_sends ().back ().get ();

  track_controller_->setSendTargetPort (send, sidechain_in);

  EXPECT_EQ (undo_stack_->count (), 2);
  ASSERT_TRUE (send->destination_port ().has_value ());
  EXPECT_EQ (send->destination_port ()->id (), sidechain_in->get_uuid ());

  undo_stack_->undo ();
  EXPECT_FALSE (send->has_destination ());
}

} // namespace zrythm::frontends::gui
