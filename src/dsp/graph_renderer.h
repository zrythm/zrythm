// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "dsp/graph_node.h"
#include "dsp/graph_scheduler.h"
#include "utils/units.h"

#include <QPromise>

#include <juce_audio_basics/juce_audio_basics.h>

namespace zrythm::dsp
{
class GraphRenderer
{
public:
  using SampleRange = std::pair<units::sample_t, units::sample_t>;
  using RunOnMainThread = std::function<void (std::function<void ()>)>;

  struct RenderOptions
  {
    units::sample_rate_t sample_rate_;
    units::sample_t      block_length_;
    unsigned int         num_threads_ =
      std::max (5u, std::thread::hardware_concurrency ()) - 4;
  };

  /**
   * @brief Executes render() asynchronously and returns a QFuture to control
   * the task.
   *
   * @param options
   * @param nodes
   * @param range
   * @param run_on_main_thread Used to invoke logic that needs to run on the
   * main thread (like graph node prepare_for_processing, etc.).
   * @param take_reference Returns a reference on a processable of @p nodes.
   * The scheduler holds it while it processes the graph (see
   * graph::GraphScheduler::TakeReferenceFunc).
   * @param tempo_map Tempo map for timing calculations during rendering.
   * The render uses this copy, so the render keeps the map as it is
   * when the render starts.
   */
  static QFuture<juce::AudioSampleBuffer> render_async (
    RenderOptions                            options,
    graph::FinalizedGraph                  &&nodes,
    RunOnMainThread                          run_on_main_thread,
    graph::GraphScheduler::TakeReferenceFunc take_reference,
    SampleRange                              range,
    dsp::TempoMap                            tempo_map);

private:
  /**
   * @brief Renders the graph for the given range.
   *
   * @param nodes
   * @param range
   * @param tempo_map Tempo map for timing calculations during rendering.
   * Owned by the render.
   */
  static void render (
    QPromise<juce::AudioSampleBuffer>       &promise,
    RenderOptions                            options,
    graph::FinalizedGraph                  &&nodes,
    RunOnMainThread                          run_on_main_thread,
    graph::GraphScheduler::TakeReferenceFunc take_reference,
    SampleRange                              range,
    const dsp::TempoMap                     &tempo_map);
};
}
