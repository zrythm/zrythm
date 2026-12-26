// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstdint>

#include "dsp/graph_node.h"
#include "dsp/itransport.h"
#include "dsp/midi_event_buffer.h"
#include "structure/scenes/clip_playback_service.h"
#include "structure/scenes/scene.h"
#include "structure/tracks/clip_playback_data_provider.h"
#include "structure/tracks/track_all.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_processor.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/units.h"

#include <QSignalSpy>
#include <QTest>

#include "helpers/scoped_qcoreapplication.h"

#include "unit/dsp/graph_helpers.h"
#include <gtest/gtest.h>

namespace zrythm::structure::scenes
{

class ClipPlaybackServiceTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    registry_ = std::make_unique<utils::ObjectRegistry> ();
    tempo_map_ = std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
    tempo_map_wrapper_ = std::make_unique<dsp::TempoMapWrapper> (*tempo_map_);
    transport_ = std::make_unique<dsp::graph_test::MockTransport> ();

    // Create track collection
    track_collection_ = std::make_unique<tracks::TrackCollection> (*registry_);

    // Create test tracks
    create_test_tracks ();

    // Create a clip playback service
    playback_service_ =
      std::make_unique<ClipPlaybackService> (*registry_, *track_collection_);
  }

  void TearDown () override
  {
    playback_service_.reset ();
    track_collection_.reset ();
    clip_refs_.clear ();
    scenes_.clear ();
    tempo_map_wrapper_.reset ();
    tempo_map_.reset ();
    registry_.reset ();
  }

  void create_test_tracks ()
  {
    for (int i = 0; i < 3; ++i)
      {
        tracks::FinalTrackDependencies deps{
          *tempo_map_wrapper_, *registry_, {}, *registry_
        };

        auto track_ref = utils::create_object<tracks::MidiTrack> (
          *registry_, std::move (deps));
        track_collection_->add_track (track_ref);
      }
  }

  // Helper to create a MIDI clip
  arrangement::MidiClip * create_midi_clip ()
  {
    auto clip_ref = utils::create_object<arrangement::MidiClip> (
      *registry_, *tempo_map_wrapper_, *registry_);
    auto clip = clip_ref.get_object_as<arrangement::MidiClip> ();

    // Set basic properties
    clip->position ()->setTicks (0.0);
    clip->length ()->setTicks (100.0);

    // Keep a reference to the clip
    clip_refs_.push_back (std::move (clip_ref));

    return clip;
  }

  // Helper to create a scene with clips
  Scene * create_scene_with_clips ()
  {
    auto scene =
      utils::make_qobject_unique<Scene> (*registry_, *track_collection_);

    // Add clips to clip slots
    auto * clipSlotList = scene->clipSlots ();
    for (int i = 0; i < 3; ++i)
      {
        auto * track = track_collection_->get_track_ref_at_index (i).get ();
        auto * clipSlot = clipSlotList->clipSlotForTrack (track);
        if (clipSlot != nullptr)
          {
            auto * clip = create_midi_clip ();
            clipSlot->setClip (clip);
          }
      }

    scenes_.push_back (std::move (scene));
    return scenes_.back ().get ();
  }

  static constexpr units::sample_t kBlock{ units::samples (256) };
  // One bar of 4/4 at 120 BPM and 44.1 kHz.
  static constexpr units::sample_t kBar{ units::samples (88200) };

  /**
   * @brief Runs rolling blocks of @ref kBlock samples on @p provider, from
   * the timeline position @p from up to @p to_exclusive.
   */
  static void run_blocks (
    tracks::ClipPlaybackDataProvider &provider,
    const dsp::TempoMap              &tempo_map,
    units::sample_t                   from,
    units::sample_t                   to_exclusive)
  {
    for (auto position = from; position < to_exclusive; position += kBlock)
      {
        dsp::graph::ProcessBlockInfo info{};
        info.transport_position_ = au::rep_cast<uint64_t> (position);
        info.buffer_offset_ = units::samples (0);
        info.nframes_ = au::rep_cast<uint32_t> (kBlock);
        auto buffer = dsp::MidiEventBuffer::make_reserved ();
        provider.process_midi_events (
          info, tempo_map, dsp::ITransport::PlayState::Rolling, buffer);
      }
  }

  test_helpers::ScopedQCoreApplication                  qapp_;
  std::unique_ptr<ClipPlaybackService>                  playback_service_;
  std::unique_ptr<tracks::TrackCollection>              track_collection_;
  std::unique_ptr<utils::ObjectRegistry>                registry_;
  std::unique_ptr<dsp::TempoMap>                        tempo_map_;
  std::unique_ptr<dsp::TempoMapWrapper>                 tempo_map_wrapper_;
  std::unique_ptr<dsp::graph_test::MockTransport>       transport_;
  std::vector<arrangement::ArrangerObjectUuidReference> clip_refs_;
  std::vector<utils::QObjectUniquePtr<Scene>>           scenes_;
};

TEST_F (ClipPlaybackServiceTest, InitialState)
{
  // Should start with no playing clips
  EXPECT_EQ (playback_service_->getPlayingClips ().size (), 0);
}

TEST_F (ClipPlaybackServiceTest, LaunchClip)
{
  // Get a track and create a clip slot with a clip
  auto * track = track_collection_->get_track_ref_at_index (0).get ();
  auto   clipSlot = utils::make_qobject_unique<ClipSlot> (*registry_);
  auto * clip = create_midi_clip ();
  clipSlot->setClip (clip);

  // Set up signal spy
  QSignalSpy launchedSpy (
    playback_service_.get (), &ClipPlaybackService::clipLaunched);

  // Launch the clip
  playback_service_->launchClip (
    track, clipSlot.get (), structure::tracks::ClipQuantizeOption::Immediate);

  // Should emit the clipLaunched signal
  EXPECT_EQ (launchedSpy.count (), 1);
  EXPECT_EQ (launchedSpy.at (0).at (0).value<tracks::Track *> (), track);
  EXPECT_EQ (launchedSpy.at (0).at (1).value<ClipSlot *> (), clipSlot.get ());

  // Clip slot should be in PlayQueued state initially
  EXPECT_EQ (clipSlot->state (), ClipSlot::ClipState::PlayQueued);
}

TEST_F (ClipPlaybackServiceTest, LaunchClipWithNullParameters)
{
  // Test with null track
  auto clipSlot = utils::make_qobject_unique<ClipSlot> (*registry_);
  playback_service_->launchClip (
    nullptr, clipSlot.get (), structure::tracks::ClipQuantizeOption::Immediate);

  // Test with null clip slot
  auto * track = track_collection_->get_track_ref_at_index (0).get ();
  playback_service_->launchClip (
    track, nullptr, structure::tracks::ClipQuantizeOption::Immediate);

  // Should not crash
  SUCCEED ();
}

TEST_F (ClipPlaybackServiceTest, LaunchClipWithNoClip)
{
  // Get a track and create a clip slot without a clip
  auto * track = track_collection_->get_track_ref_at_index (0).get ();
  auto   clipSlot = utils::make_qobject_unique<ClipSlot> (*registry_);

  // Launch the clip
  playback_service_->launchClip (
    track, clipSlot.get (), structure::tracks::ClipQuantizeOption::Immediate);

  // Should not crash and clip should not be playing
  EXPECT_FALSE (playback_service_->isClipPlaying (clipSlot.get ()));
}

// A launch that the provider refuses leaves the state of the slot as it is.
TEST_F (ClipPlaybackServiceTest, RefusedLaunchKeepsTheStateOfTheSlot)
{
  auto * track = track_collection_->get_track_ref_at_index (0).get ();
  auto   clipSlot = utils::make_qobject_unique<ClipSlot> (*registry_);
  auto * clip = create_midi_clip ();
  clipSlot->setClip (clip);
  auto &provider = track->get_track_processor ()->clip_playback_data_provider ();

  playback_service_->launchClip (
    track, clipSlot.get (), structure::tracks::ClipQuantizeOption::Immediate);
  run_blocks (provider, *tempo_map_, units::samples (0), kBlock);
  ASSERT_TRUE (QTest::qWaitFor ([&] {
    return clipSlot->state () == ClipSlot::ClipState::Playing;
  }));

  // The loop of the clip is empty, which its positions do not allow, so the
  // next launch is refused.
  clip->setTrackBounds (false);
  clip->loopEndPosition ()->set_ticks_without_constraint (0.0);
  QSignalSpy launched_spy (
    playback_service_.get (), &ClipPlaybackService::clipLaunched);
  playback_service_->launchClip (
    track, clipSlot.get (), structure::tracks::ClipQuantizeOption::Immediate);

  EXPECT_EQ (launched_spy.size (), 0);
  // The first launch plays on.
  EXPECT_EQ (clipSlot->state (), ClipSlot::ClipState::Playing);
  EXPECT_EQ (playback_service_->getPlayingClips ().size (), 1);
}

TEST_F (ClipPlaybackServiceTest, StopClip)
{
  // Get a track and create a clip slot with a clip
  auto * track = track_collection_->get_track_ref_at_index (0).get ();
  auto   clipSlot = utils::make_qobject_unique<ClipSlot> (*registry_);
  auto * clip = create_midi_clip ();
  clipSlot->setClip (clip);

  // Set up signal spies
  QSignalSpy launchedSpy (
    playback_service_.get (), &ClipPlaybackService::clipLaunched);
  QSignalSpy stoppedSpy (
    playback_service_.get (), &ClipPlaybackService::clipStopped);
  QSignalSpy stateSpy (clipSlot.get (), &ClipSlot::stateChanged);

  // Launch the clip first
  playback_service_->launchClip (
    track, clipSlot.get (), structure::tracks::ClipQuantizeOption::Immediate);
  EXPECT_EQ (launchedSpy.count (), 1);

  // Stop the clip
  playback_service_->stopClip (
    track, clipSlot.get (), structure::tracks::ClipQuantizeOption::Immediate);

  // Should emit the clipStopped signal immediately (when queued)
  EXPECT_EQ (stoppedSpy.count (), 1);
  EXPECT_EQ (stoppedSpy.at (0).at (0).value<tracks::Track *> (), track);
  EXPECT_EQ (stoppedSpy.at (0).at (1).value<ClipSlot *> (), clipSlot.get ());

  // Clip slot should be in StopQueued state initially
  EXPECT_EQ (clipSlot->state (), ClipSlot::ClipState::StopQueued);

  // In a real scenario, the timer would check the audio thread state and
  // eventually change the clip state to Stopped. Since we can't simulate the
  // audio thread in tests, we can't test the actual state change, but we can
  // verify the timer was started and the initial queue state is correct.
}

// A clip plays while another clip of its track waits for its launch. The
// slot of the playing clip shows Stopped once the provider stopped that
// clip, at the stop boundary.
TEST_F (
  ClipPlaybackServiceTest,
  StopWaitsForThePlayingClipWhileAnotherLaunchIsQueued)
{
  auto * track = track_collection_->get_track_ref_at_index (0).get ();
  auto   playing_slot = utils::make_qobject_unique<ClipSlot> (*registry_);
  auto   queued_slot = utils::make_qobject_unique<ClipSlot> (*registry_);
  playing_slot->setClip (create_midi_clip ());
  queued_slot->setClip (create_midi_clip ());
  auto &provider = track->get_track_processor ()->clip_playback_data_provider ();

  // The first clip starts at once.
  playback_service_->launchClip (
    track, playing_slot.get (),
    structure::tracks::ClipQuantizeOption::Immediate);
  run_blocks (provider, *tempo_map_, units::samples (0), kBlock);
  const auto playing_launch_id = provider.active_launch_id ();
  ASSERT_NE (playing_launch_id, 0u);
  ASSERT_TRUE (QTest::qWaitFor ([&] {
    return playing_slot->state () == ClipSlot::ClipState::Playing;
  }));

  // The second clip waits for the next bar. The first clip stops there.
  playback_service_->launchClip (
    track, queued_slot.get (), structure::tracks::ClipQuantizeOption::NextBar);
  playback_service_->stopClip (
    track, playing_slot.get (), structure::tracks::ClipQuantizeOption::NextBar);
  EXPECT_EQ (playing_slot->state (), ClipSlot::ClipState::StopQueued);

  // The service checks the provider on its timer. A slot of another track
  // reaches Stopped at the first check of that timer, so its state shows
  // that the timers of the service ran.
  auto * other_track = track_collection_->get_track_ref_at_index (1).get ();
  auto   stopped_slot = utils::make_qobject_unique<ClipSlot> (*registry_);
  stopped_slot->setClip (create_midi_clip ());
  playback_service_->stopClip (
    other_track, stopped_slot.get (),
    structure::tracks::ClipQuantizeOption::Immediate);
  EXPECT_EQ (stopped_slot->state (), ClipSlot::ClipState::StopQueued);
  ASSERT_TRUE (QTest::qWaitFor ([&] {
    return stopped_slot->state () == ClipSlot::ClipState::Stopped;
  }));

  // The first clip plays up to the stop boundary, so its slot keeps the
  // stop queued.
  EXPECT_EQ (provider.active_launch_id (), playing_launch_id);
  EXPECT_EQ (playing_slot->state (), ClipSlot::ClipState::StopQueued);

  // The stop boundary at one bar lies in the block that starts at 88064.
  run_blocks (provider, *tempo_map_, kBlock, kBar + kBlock);
  EXPECT_EQ (provider.active_launch_id (), 0u);
  ASSERT_TRUE (QTest::qWaitFor ([&] {
    return playing_slot->state () == ClipSlot::ClipState::Stopped;
  }));
  EXPECT_TRUE (playback_service_->getPlayingClips ().empty ());
}

TEST_F (ClipPlaybackServiceTest, LaunchScene)
{
  // Create a scene with clips
  auto * scene = create_scene_with_clips ();

  // Set up signal spy
  QSignalSpy launchedSpy (
    playback_service_.get (), &ClipPlaybackService::sceneLaunched);

  // Launch the scene
  playback_service_->launchScene (
    scene, structure::tracks::ClipQuantizeOption::Immediate);

  // Should emit the sceneLaunched signal
  EXPECT_EQ (launchedSpy.count (), 1);
  EXPECT_EQ (launchedSpy.at (0).at (0).value<Scene *> (), scene);

  // All clips should be in PlayQueued state
  auto * clipSlotList = scene->clipSlots ();
  for (int i = 0; i < 3; ++i)
    {
      auto * track = track_collection_->get_track_ref_at_index (i).get ();
      auto * clipSlot = clipSlotList->clipSlotForTrack (track);
      if ((clipSlot != nullptr) && (clipSlot->clip () != nullptr))
        {
          EXPECT_EQ (clipSlot->state (), ClipSlot::ClipState::PlayQueued);
        }
    }
}

TEST_F (ClipPlaybackServiceTest, StopScene)
{
  // Create a scene with clips
  auto * scene = create_scene_with_clips ();

  // Launch the scene first
  playback_service_->launchScene (
    scene, structure::tracks::ClipQuantizeOption::Immediate);

  // Set up signal spy
  QSignalSpy stoppedSpy (
    playback_service_.get (), &ClipPlaybackService::sceneStopped);

  // Stop the scene
  playback_service_->stopScene (
    scene, structure::tracks::ClipQuantizeOption::Immediate);

  // Should emit the sceneStopped signal
  EXPECT_EQ (stoppedSpy.count (), 1);
  EXPECT_EQ (stoppedSpy.at (0).at (0).value<Scene *> (), scene);
}

TEST_F (ClipPlaybackServiceTest, StopAllClips)
{
  // Create a scene with clips and launch it
  auto * scene = create_scene_with_clips ();
  playback_service_->launchScene (
    scene, structure::tracks::ClipQuantizeOption::Immediate);

  // Stop all clips
  playback_service_->stopAllClips (
    structure::tracks::ClipQuantizeOption::Immediate);

  // All clips should be in StopQueued state
  auto * clipSlotList = scene->clipSlots ();
  for (int i = 0; i < 3; ++i)
    {
      auto * track = track_collection_->get_track_ref_at_index (i).get ();
      auto * clipSlot = clipSlotList->clipSlotForTrack (track);
      if ((clipSlot != nullptr) && (clipSlot->clip () != nullptr))
        {
          EXPECT_EQ (clipSlot->state (), ClipSlot::ClipState::StopQueued);
        }
    }
}

TEST_F (ClipPlaybackServiceTest, IsClipPlaying)
{
  // Create a clip slot
  auto clipSlot = utils::make_qobject_unique<ClipSlot> (*registry_);

  // Initially should not be playing
  EXPECT_FALSE (playback_service_->isClipPlaying (clipSlot.get ()));

  // Set state to Playing
  clipSlot->setState (ClipSlot::ClipState::Playing);
  EXPECT_TRUE (playback_service_->isClipPlaying (clipSlot.get ()));

  // Set state to PlayQueued
  clipSlot->setState (ClipSlot::ClipState::PlayQueued);
  EXPECT_TRUE (playback_service_->isClipPlaying (clipSlot.get ()));

  // Set state to Stopped
  clipSlot->setState (ClipSlot::ClipState::Stopped);
  EXPECT_FALSE (playback_service_->isClipPlaying (clipSlot.get ()));

  // Test with null clip slot
  EXPECT_FALSE (playback_service_->isClipPlaying (nullptr));
}

TEST_F (ClipPlaybackServiceTest, GetClipPlaybackPosition)
{
  // Create a clip slot
  auto clipSlot = utils::make_qobject_unique<ClipSlot> (*registry_);

  // Initially should return -1.0
  EXPECT_EQ (playback_service_->getClipPlaybackPosition (clipSlot.get ()), -1.0);

  // Test with null clip slot
  EXPECT_EQ (playback_service_->getClipPlaybackPosition (nullptr), -1.0);
}

TEST_F (ClipPlaybackServiceTest, GetPlayingClips)
{
  // Create a scene with clips
  auto * scene = create_scene_with_clips ();

  // Initially should have no playing clips
  EXPECT_EQ (playback_service_->getPlayingClips ().size (), 0);

  // Launch the scene
  playback_service_->launchScene (
    scene, structure::tracks::ClipQuantizeOption::Immediate);

  // Should have playing clips (in PlayQueued state)
  auto playingClips = playback_service_->getPlayingClips ();
  EXPECT_GT (playingClips.size (), 0);
}

TEST_F (ClipPlaybackServiceTest, SetTrackToClipLauncherMode)
{
  // Get a track
  auto * track = track_collection_->get_track_ref_at_index (0).get ();

  // Set track to clip launcher mode
  playback_service_->setTrackToClipLauncherMode (track);

  // Should not crash
  SUCCEED ();
}

TEST_F (ClipPlaybackServiceTest, SetTrackToTimelineMode)
{
  // Get a track
  auto * track = track_collection_->get_track_ref_at_index (0).get ();

  // Set track to timeline mode
  playback_service_->setTrackToTimelineMode (track);

  // Should not crash
  SUCCEED ();
}

TEST_F (ClipPlaybackServiceTest, CancelPendingClipOperations)
{
  // Get a track and create a clip slot with a clip
  auto * track = track_collection_->get_track_ref_at_index (0).get ();
  auto   clipSlot = utils::make_qobject_unique<ClipSlot> (*registry_);
  auto * clip = create_midi_clip ();
  clipSlot->setClip (clip);

  // Launch the clip
  playback_service_->launchClip (
    track, clipSlot.get (), structure::tracks::ClipQuantizeOption::Immediate);

  // Clip should be in PlayQueued state
  EXPECT_EQ (clipSlot->state (), ClipSlot::ClipState::PlayQueued);

  // Cancel pending operations
  playback_service_->cancelPendingClipOperations (track);

  // Clip should be back to Stopped state
  EXPECT_EQ (clipSlot->state (), ClipSlot::ClipState::Stopped);
}

} // namespace zrythm::structure::scenes
