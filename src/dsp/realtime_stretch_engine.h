// SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <memory>
#include <span>

#include "dsp/timestretch_engine.h"
#include "utils/units.h"

namespace zrythm::dsp
{

/**
 * @brief A time-stretch engine that consumes and produces a stream.
 *
 * Input is fed in blocks of frames with a time ratio that may change on any
 * block. Output frames become available as the engine produces them and are
 * retrieved separately. All operations are safe on the audio thread: they
 * allocate no memory, lock no mutex and wait for no other thread.
 *
 * The engine produces @p ratio output frames for every input frame, where
 * @p ratio is the ratio of output frames to input frames. Its start padding
 * and its output delay stay internal: output frame k, counted from the first
 * frame returned after the engine is created or reset, corresponds to input
 * frame k / ratio, counted from the first frame fed after that, within one
 * hop of the engine. The number of output frames for @p n input frames
 * tracks @p ratio times @p n minus a lag that stays within the engine's
 * lookahead, so the count does not drift.
 *
 * The ratio lies in [@ref kMinTimeRatio, @ref kMaxTimeRatio]. The pitch is
 * not changed.
 */
class IRealtimeStretchEngine
{
public:
  /** Smallest time ratio the engine follows. */
  static constexpr double kMinTimeRatio = 0.25;

  /** Largest time ratio the engine follows. */
  static constexpr double kMaxTimeRatio = 4.0;

  virtual ~IRealtimeStretchEngine () = default;

  /** Returns the number of channels of every input and output block. */
  [[nodiscard]] virtual std::size_t channels () const noexcept = 0;

  /** Returns the largest number of frames that @ref process accepts. */
  [[nodiscard]] virtual std::size_t
  max_frames_per_process () const noexcept = 0;

  /**
   * @brief Sets the ratio of output frames to input frames.
   *
   * The ratio applies to the input fed from the call on and may change on
   * every call.
   *
   * @pre @p ratio lies in [@ref kMinTimeRatio, @ref kMaxTimeRatio].
   */
  void set_time_ratio (double ratio) noexcept [[clang::nonblocking]]
  {
    assert (ratio >= kMinTimeRatio && ratio <= kMaxTimeRatio);
    set_time_ratio_impl (ratio);
  }

  /**
   * @brief Feeds @p frames input frames.
   *
   * Input frames are taken from @p input, one buffer per channel. Output is
   * read through @ref available and @ref retrieve.
   *
   * @pre @p input.size() == channels()
   * @pre every pointer in @p input points to at least @p frames floats
   * @pre @p frames is greater than zero and at most max_frames_per_process()
   */
  void
  process (std::span<const float * const> input, std::size_t frames) noexcept
    [[clang::nonblocking]]
  {
    assert (input.size () == channels ());
    assert (frames > 0 && frames <= max_frames_per_process ());
    assert (std::ranges::all_of (input, [] (const float * buffer) {
      return buffer != nullptr;
    }));
    process_impl (input.data (), frames);
  }

  /**
   * @brief Returns the number of output frames that @ref retrieve can
   * return.
   *
   * The value may be zero for several blocks at the start of a stream.
   */
  [[nodiscard]] std::size_t available () const noexcept [[clang::nonblocking]]
  {
    return available_impl ();
  }

  /**
   * @brief Retrieves up to @p frames output frames into @p output.
   *
   * Output frames are written to @p output, one buffer per channel.
   *
   * @return The number of frames retrieved.
   *
   * @pre @p output.size() == channels()
   * @pre every pointer in @p output points to at least @p frames floats
   * @pre @p frames is greater than zero
   */
  std::size_t
  retrieve (std::span<float * const> output, std::size_t frames) noexcept
    [[clang::nonblocking]]
  {
    assert (output.size () == channels ());
    assert (frames > 0);
    assert (std::ranges::all_of (output, [] (const float * buffer) {
      return buffer != nullptr;
    }));
    return retrieve_impl (output.data (), frames);
  }

  /**
   * @brief Discards all buffered input and output.
   *
   * The time ratio is kept. Output frame k counted from the call corresponds
   * to input frame k / ratio, counted from the first frame fed after the
   * call.
   */
  void reset () noexcept [[clang::nonblocking]] { reset_impl (); }

private:
  virtual void
  set_time_ratio_impl (double ratio) noexcept [[clang::nonblocking]] = 0;
  virtual void
  process_impl (const float * const * input, std::size_t frames) noexcept
    [[clang::nonblocking]] = 0;
  [[nodiscard]] virtual std::size_t
  available_impl () const noexcept [[clang::nonblocking]] = 0;
  virtual std::size_t
  retrieve_impl (float * const * output, std::size_t frames) noexcept
    [[clang::nonblocking]] = 0;
  virtual void reset_impl () noexcept [[clang::nonblocking]] = 0;
};

/**
 * @brief Creates a real-time stretch engine for @p options.
 *
 * @param options The stretch options.
 * @param sample_rate The sample rate the engine runs at.
 * @param channels The number of channels of every block.
 * @param max_frames_per_process The largest block @ref
 * IRealtimeStretchEngine::process accepts.
 *
 * @throws std::invalid_argument if @p sample_rate, @p channels or
 * @p max_frames_per_process is not positive, or if @p
 * max_frames_per_process exceeds the process size limit of the engine.
 * @throws std::runtime_error if no engine supports @p options' algorithm.
 */
[[nodiscard]] std::unique_ptr<IRealtimeStretchEngine>
create_realtime_stretch_engine (
  const StretchOptions &options,
  units::sample_rate_t  sample_rate,
  std::size_t           channels,
  std::size_t           max_frames_per_process);

} // namespace zrythm::dsp
