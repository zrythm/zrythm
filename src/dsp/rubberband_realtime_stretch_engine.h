// SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstddef>
#include <memory>

#include "dsp/realtime_stretch_engine.h"
#include "dsp/timestretch_engine.h"
#include "utils/units.h"

namespace zrythm::dsp
{

/**
 * @brief Rubber Band time-stretch engine for a live stream.
 *
 * The stretcher runs the R3 (Finer) engine in real-time mode without worker
 * threads for every supported algorithm, and always with the short analysis
 * window, whatever @ref StretchOptions::window asks for. Its start padding
 * and output delay stay internal. Repitch is not supported.
 */
class RubberBandRealtimeStretchEngine final : public IRealtimeStretchEngine
{
public:
  /**
   * @param options The stretch options. The engine always uses the short
   * analysis window.
   * @param sample_rate The sample rate the engine runs at.
   * @param channels The number of channels of every block.
   * @param max_frames_per_process The largest block @ref process accepts.
   *
   * @throws std::invalid_argument if @p options asks to repitch, if
   * @p sample_rate, @p channels or @p max_frames_per_process is not
   * positive, or if @p max_frames_per_process exceeds the process size
   * limit of Rubber Band.
   */
  RubberBandRealtimeStretchEngine (
    const StretchOptions &options,
    units::sample_rate_t  sample_rate,
    std::size_t           channels,
    std::size_t           max_frames_per_process);
  ~RubberBandRealtimeStretchEngine () override;

  RubberBandRealtimeStretchEngine (
    const RubberBandRealtimeStretchEngine &) = delete;
  RubberBandRealtimeStretchEngine &
  operator= (const RubberBandRealtimeStretchEngine &) = delete;

  [[nodiscard]] std::size_t channels () const noexcept override;
  [[nodiscard]] std::size_t max_frames_per_process () const noexcept override;

private:
  struct Impl;
  void
  set_time_ratio_impl (double ratio) noexcept [[clang::nonblocking]] override;
  void process_impl (const float * const * input, std::size_t frames) noexcept
    [[clang::nonblocking]] override;
  [[nodiscard]] std::size_t
  available_impl () const noexcept [[clang::nonblocking]] override;
  std::size_t
       retrieve_impl (float * const * output, std::size_t frames) noexcept
         [[clang::nonblocking]] override;
  void reset_impl () noexcept [[clang::nonblocking]] override;

  std::unique_ptr<Impl> impl_;
};

} // namespace zrythm::dsp
