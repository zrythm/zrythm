// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

/**
 * @file
 * Integration tests for saving a project whose engine runs.
 *
 * A real project runs its engine on the dummy audio interface, whose
 * thread passes one block per block duration. The test saves the
 * project from the main thread while the cycles run, as the application
 * does.
 */

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <ranges>
#include <semaphore>
#include <span>
#include <string_view>
#include <vector>

#include "dsp/engine.h"
#include "dsp/hardware_audio_interface.h"
#include "dsp/iaudio_callback.h"
#include "dsp/itransport.h"
#include "dsp/transport.h"
#include "services/project_file.h"
#include "structure/project/project.h"
#include "structure/project/project_ui_state.h"
#include "undo/engine_cooperation.h"
#include "undo/undo_stack.h"
#include "utils/qt.h"
#include "utils/units.h"
#include "utils/version.h"

#include <QObject>
#include <QTest>

#include "helpers/project_fixture.h"
#include "helpers/qt_helpers.h"

#include <gtest/gtest.h>

namespace zrythm::services
{

namespace
{

using PlayState = dsp::ITransport::PlayState;

/**
 * @brief Wakes a thread that waits for blocks of an audio interface.
 *
 * Each block that the interface passes releases a semaphore. The
 * object registers itself on construction and removes itself on
 * destruction. Its callbacks run on the thread of the interface.
 */
class BlockSignal final : public dsp::IAudioCallback
{
public:
  explicit BlockSignal (dsp::IHardwareAudioInterface &interface)
      : interface_ (interface)
  {
    interface_.add_audio_callback (this);
  }
  ~BlockSignal () override { interface_.remove_audio_callback (this); }

  BlockSignal (const BlockSignal &) = delete;
  BlockSignal &operator= (const BlockSignal &) = delete;
  BlockSignal (BlockSignal &&) = delete;
  BlockSignal &operator= (BlockSignal &&) = delete;

  void process_audio (
    std::span<const float * const> input_channels,
    std::span<float * const>       output_channels,
    units::sample_u32_t            num_samples) noexcept override
  {
    blocks_passed_.release ();
  }
  void about_to_start () override { }
  void stopped () override { }
  void error (std::string_view error_message) override { }

  /**
   * @brief Waits until @p count blocks passed after this call began.
   *
   * The calling thread blocks on a semaphore: it runs no event loop
   * meanwhile. The blocks that passed before the call do not count.
   *
   * @return False when kWaitTimeout passed first.
   */
  bool wait_for_blocks (std::size_t count)
  {
    // Drops the blocks that passed before this call
    while (blocks_passed_.try_acquire ())
      {
      }
    const auto deadline = std::chrono::steady_clock::now () + kWaitTimeout;
    // Stops at the first block that does not pass before the deadline
    return std::ranges::all_of (std::views::iota (0uz, count), [&] (std::size_t) {
      const auto remaining = deadline - std::chrono::steady_clock::now ();
      return remaining > std::chrono::steady_clock::duration::zero ()
             && blocks_passed_.try_acquire_for (remaining);
    });
  }

private:
  /** The interface passes one block every few milliseconds. */
  static constexpr std::chrono::seconds kWaitTimeout{ 5 };

  dsp::IHardwareAudioInterface &interface_;
  std::counting_semaphore<>     blocks_passed_{ 0 };
};

/** A rolling project with its UI state and undo stack. */
class ProjectSaveTest : public test_helpers::ProjectTestFixture
{
protected:
  static constexpr utils::Version
    TEST_APP_VERSION{ .major = 2, .minor = 0, .patch = std::nullopt };

  void SetUp () override
  {
    project_ = create_minimal_project ();
    ASSERT_NE (project_, nullptr);
    project_->add_default_tracks ();
    ui_state_ = utils::make_qobject_unique<structure::project::ProjectUiState> (
      *project_, *app_settings_);
    undo_stack_ = utils::make_qobject_unique<undo::UndoStack> (
      undo::make_engine_cooperation_requester (*project_->engine ()));

    transport_ = project_->getTransport ();
    block_length_ = project_->engine ()->block_length ();
    project_->engine ()->activate ();
    // Registered after the callback of the engine, so that a block
    // counts once the cycle of the engine returned
    block_signal_ = std::make_unique<BlockSignal> (*hw_interface_);
    project_->engine ()->set_running (true);
    // Without a loop the playhead moves ahead with every cycle
    transport_->setLoopEnabled (false);
    transport_->request_roll ();
    // The audio thread settles the roll request. The property timer of
    // the transport reports it on the main thread
    ASSERT_TRUE (QTest::qWaitFor ([this] { return transport_->isRolling (); }));
    // The roll is past the latency preroll of the graph
    ASSERT_TRUE (wait_for_playhead_advance (2 * block_length_));
  }

  units::sample_t playhead_position () const
  {
    return transport_->playhead_position_in_audio_thread ();
  }

  /** Waits until the playhead moved by @p samples. The event loop runs
   * meanwhile. */
  bool wait_for_playhead_advance (units::sample_u32_t samples)
  {
    const auto before = playhead_position ();
    return QTest::qWaitFor ([this, before, samples] {
      return playhead_position () - before >= samples;
    });
  }

  /** Expects that the transport rolls on the main thread and on the
   * audio thread, and that @p reported_states holds no other state. */
  void expect_rolling (std::span<const PlayState> reported_states) const
  {
    EXPECT_EQ (transport_->playState (), PlayState::Rolling);
    EXPECT_EQ (transport_->effective_rt_play_state (), PlayState::Rolling);
    EXPECT_TRUE (
      std::ranges::all_of (
        reported_states,
        [] (PlayState state) { return state == PlayState::Rolling; }))
      << "The save changed the play state of the transport";
  }

  /** project_ is declared first: it is destroyed last, after the
   * objects that refer to it. block_signal_ is declared last: it is
   * destroyed first and leaves the interface before the project ends
   * the engine. */
  std::unique_ptr<structure::project::Project>                project_;
  utils::QObjectUniquePtr<structure::project::ProjectUiState> ui_state_;
  utils::QObjectUniquePtr<undo::UndoStack>                    undo_stack_;
  dsp::Transport *                                            transport_{};
  units::sample_u32_t                                         block_length_;
  std::unique_ptr<BlockSignal>                                block_signal_;
};

// A save while the cycles run pauses nothing: save() returns with the
// transport still rolling, the audio thread completes cycles while the
// work of the save waits for the main thread, and the same roll goes on
// after the save
TEST_F (ProjectSaveTest, SaveWhileCyclesRunPausesNothing)
{
  // The slot also runs while the project is destroyed, after this scope
  // ends
  const auto reported_states = std::make_shared<std::vector<PlayState>> ();
  QObject::connect (
    transport_, &dsp::Transport::playStateChanged, transport_,
    [reported_states] (PlayState state) { reported_states->push_back (state); });

  const auto position_before = playhead_position ();
  auto       future = ProjectSaver::save (
    *project_, *ui_state_, *undo_stack_, TEST_APP_VERSION, project_dir_, false);

  // save() returned with the transport still rolling
  expect_rolling (*reported_states);

  // The work of the save on the main thread waits behind this code, and
  // no event loop runs here. The audio thread completes the cycles of
  // four blocks meanwhile, so the playhead moves by at least two blocks
  ASSERT_TRUE (block_signal_->wait_for_blocks (4));
  EXPECT_GE (playhead_position () - position_before, 2 * block_length_);

  // The rest of the save runs on the event loop of the main thread
  ASSERT_TRUE (test_helpers::waitForFutureWithEvents (future));
  ASSERT_FALSE (future.result ().isEmpty ());

  expect_rolling (*reported_states);

  // The same roll goes on: cycles pass and the playhead moves with them
  const auto position_after = playhead_position ();
  ASSERT_TRUE (block_signal_->wait_for_blocks (4));
  EXPECT_GE (playhead_position () - position_after, 2 * block_length_);
}

} // namespace
} // namespace zrythm::services
