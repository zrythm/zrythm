// SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <limits>
#include <ranges>
#include <vector>

#include "dsp/realtime_stretch_engine.h"

namespace zrythm::dsp
{

/**
 * @brief A deterministic real-time stretch engine for tests.
 *
 * Each input frame adds the time ratio to an exact output count and is
 * copied into the output as many times as the rounded count moves forward.
 *
 * A lead withholds all output until the engine has produced @p lead output
 * frames, which models the output lag of a real stretcher.
 *
 * An available limit caps the output that @ref available reports and
 * @ref retrieve returns.
 */
class FakeRealtimeStretchEngine final : public IRealtimeStretchEngine
{
public:
  FakeRealtimeStretchEngine (
    std::size_t channels,
    std::size_t max_frames_per_process,
    std::size_t lead = 0)
      : channels_ (channels), max_frames_per_process_ (max_frames_per_process),
        lead_ (lead),
        capacity_ (
          std::max<std::size_t> (16 * max_frames_per_process, 4096) + lead),
        ring_ (capacity_ * channels)
  {
    assert (channels > 0 && max_frames_per_process > 0);
  }

  [[nodiscard]] std::size_t channels () const noexcept override
  {
    return channels_;
  }

  [[nodiscard]] std::size_t max_frames_per_process () const noexcept override
  {
    return max_frames_per_process_;
  }

  /** Returns how many times @ref reset was called. */
  [[nodiscard]] std::size_t reset_count () const noexcept
  {
    return reset_count_;
  }

  /** Returns the number of input frames fed since the last reset. */
  [[nodiscard]] std::size_t frames_fed () const noexcept { return frames_fed_; }

  /** Returns the largest block fed in one call since the last reset. */
  [[nodiscard]] std::size_t largest_process () const noexcept
  {
    return largest_process_;
  }

  /** Returns the time ratio in effect. */
  [[nodiscard]] double time_ratio () const noexcept { return ratio_; }

  /** Caps the number of output frames that @ref available reports and
   * @ref retrieve returns. */
  void set_available_limit (std::size_t limit) noexcept
  {
    available_limit_ = limit;
  }

private:
  void set_time_ratio_impl (double ratio) noexcept override { ratio_ = ratio; }

  void
  process_impl (const float * const * input, std::size_t frames) noexcept override
  {
    assert (frames <= max_frames_per_process_);
    largest_process_ = (std::max) (largest_process_, frames);
    frames_fed_ += frames;
    for (const auto frame : std::views::iota (std::size_t{ 0 }, frames))
      {
        exact_output_ += ratio_;
        const auto owed =
          static_cast<std::size_t> (std::llround (exact_output_));
        while (produced_ < owed)
          push_frame (input, frame);
      }
  }

  [[nodiscard]] std::size_t available_impl () const noexcept override
  {
    return produced_ < lead_ ? 0 : (std::min) (size_, available_limit_);
  }

  std::size_t
  retrieve_impl (float * const * output, std::size_t frames) noexcept override
  {
    const auto count = (std::min) (frames, available ());
    for (const auto frame : std::views::iota (std::size_t{ 0 }, count))
      {
        const auto slot = (read_ + frame) % capacity_;
        for (const auto channel : std::views::iota (std::size_t{ 0 }, channels_))
          output[channel][frame] = ring_[slot * channels_ + channel];
      }
    read_ = (read_ + count) % capacity_;
    size_ -= count;
    return count;
  }

  void reset_impl () noexcept override
  {
    ++reset_count_;
    exact_output_ = 0.0;
    produced_ = 0;
    read_ = 0;
    write_ = 0;
    size_ = 0;
    frames_fed_ = 0;
    largest_process_ = 0;
  }

  void push_frame (const float * const * input, std::size_t frame) noexcept
  {
    if (size_ == capacity_)
      {
        assert (false);
        ++produced_;
        return;
      }
    for (const auto channel : std::views::iota (std::size_t{ 0 }, channels_))
      ring_[write_ * channels_ + channel] = input[channel][frame];
    write_ = (write_ + 1) % capacity_;
    ++size_;
    ++produced_;
  }

  std::size_t channels_;
  std::size_t max_frames_per_process_;
  std::size_t lead_;
  std::size_t available_limit_{ (std::numeric_limits<std::size_t>::max) () };
  std::size_t capacity_;
  std::vector<float> ring_;
  std::size_t        write_{ 0 };
  std::size_t        read_{ 0 };
  std::size_t        size_{ 0 };
  double             ratio_{ 1.0 };
  double             exact_output_{ 0.0 };
  std::size_t        produced_{ 0 };
  std::size_t        reset_count_{ 0 };
  std::size_t        frames_fed_{ 0 };
  std::size_t        largest_process_{ 0 };
};

} // namespace zrythm::dsp
