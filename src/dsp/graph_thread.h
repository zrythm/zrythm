// SPDX-FileCopyrightText: © 2019-2021, 2024, 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "zrythm-config.h"

#include <atomic>
#include <cstdint>

#include "utils/hazard_slot.h"
#include "utils/rt_thread_id.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

namespace zrythm::dsp::graph
{

class GraphScheduler;

/**
 * @brief One version of the graph as the threads process it.
 *
 * A generation owns its graph, its trigger queue and the number of
 * terminal nodes left to process in the current cycle.
 */
struct GraphGeneration;

/**
 * @brief Processing graph thread.
 */
class GraphThread final : public juce::Thread
{
public:
  /**
   * Creates and starts a realtime thread.
   *
   * @param id The index of the thread.
   * @param is_main Whether main thread.
   * @param scheduler The scheduler that owns the thread.
   * @throw ZrythmException if the thread could not be started.
   */
  explicit GraphThread (
    int                                 id,
    bool                                is_main,
    GraphScheduler                     &scheduler,
    std::optional<juce::AudioWorkgroup> workgroup = std::nullopt);
  ~GraphThread () override;

public:
  /**
   * Called to indicate a terminal node has completed processing.
   *
   * The thread of the last terminal node that reaches here will
   * inform the main-thread, wait, and kick off the next
   * process cycle.
   */
  [[gnu::hot]] void on_reached_terminal_node () noexcept [[clang::nonblocking]];

  /**
   * @brief The hazard pointer with which this thread takes the installed
   * generation from the scheduler.
   *
   * The thread holds no generation while it waits.
   */
  utils::HazardPointer<GraphGeneration> &
  generation_hazard_pointer () noexcept [[clang::nonblocking]]
  {
    return generation_hazard_pointer_;
  }

  /**
   * @brief Set once the thread was started, so @ref wait_until_finished()
   * knows that there is a thread to wait for.
   *
   * Written by the thread that starts this thread, before any wait for
   * it.
   */
  bool thread_started_{ false };

  /**
   * @brief Waits until this thread ended.
   *
   * When this function returns, everything this thread wrote is visible
   * to the caller. Returns at once for a thread that was never started.
   */
  void wait_until_finished () [[clang::blocking]];

  /**
   * Thread index in zrythm.
   *
   * The main thread will be -1 and the rest in sequence starting from 0.
   */
  int id_{ -1 };

  bool is_main_{ false };

  /**
   * @brief Realtime thread ID.
   */
  std::atomic<RTThreadId::IdType> rt_thread_id_{ 0 };

  /** Pointer back to the owner scheduler. */
  GraphScheduler &scheduler_;

  /**
   * @brief Non-owning pointer (optional) to a workgroup to join.
   *
   * @see juce::AudioDeviceManager::getDeviceAudioWorkgroup().
   */
  std::optional<juce::AudioWorkgroup> audio_workgroup_;

private:
  void run () override;

  /**
   * @brief The actual worker thread.
   */
  void run_worker () noexcept [[clang::nonblocking]];

  /**
   * @brief Waits for the next cycle and starts it.
   *
   * Repeats while the graph has no trigger node: such a cycle is complete
   * when it starts.
   *
   * @return False when this thread was asked to exit.
   */
  bool wait_for_next_cycle () noexcept [[clang::nonblocking]];

  /** @brief Set by this thread at the end of @ref run(). */
  std::atomic<bool> thread_finished_{ false };

  /**
   * @brief The generation this thread holds, or none while the thread
   * waits.
   */
  utils::HazardPointer<GraphGeneration> generation_hazard_pointer_;
};

} // namespace zrythm::dsp::graph
