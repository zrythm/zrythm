// SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cstddef>
#include <memory>
#include <ranges>
#include <stdexcept>
#include <vector>

#include "dsp/rubberband_options.h"
#include "dsp/rubberband_realtime_stretch_engine.h"
#include "dsp/timestretch_engine.h"
#include "utils/units.h"

#include <rubberband/RubberBandStretcher.h>

namespace zrythm::dsp
{

struct RubberBandRealtimeStretchEngine::Impl
{
  using Stretcher = RubberBand::RubberBandStretcher;

  Impl (
    const StretchOptions &options,
    units::sample_rate_t  sample_rate,
    std::size_t           channel_count,
    std::size_t           max_frames)
      : channels (channel_count), max_frames_per_process (max_frames)
  {
    if (
      sample_rate <= units::sample_rate (0) || channel_count == 0
      || max_frames == 0)
      throw std::invalid_argument (
        "the sample rate, channel count and maximum process size must be "
        "positive");

    auto realtime_options = options;
    realtime_options.window = StretchOptions::Window::Short;
    const auto flags = detail::make_rubberband_options (
      realtime_options,
      static_cast<Stretcher::Options> (
        Stretcher::OptionProcessRealTime | Stretcher::OptionThreadingNever),
      detail::RubberBandEngine::Finer);
    stretcher = std::make_unique<Stretcher> (
      static_cast<std::size_t> (sample_rate.in (units::sample_rate)), channels,
      flags, /*initialTimeRatio=*/1.0, /*initialPitchScale=*/1.0);
    if (max_frames_per_process > stretcher->getProcessSizeLimit ())
      throw std::invalid_argument (
        "the maximum process size exceeds the process size limit of Rubber "
        "Band");
    stretcher->setMaxProcessSize (max_frames_per_process);
    stretcher->setPitchScale (1.0);

    zero_pad.assign (max_frames_per_process, 0.f);
    pad_pointers.assign (channels, nullptr);
    drop_scratch.resize (channels * max_frames_per_process);
    drop_pointers.resize (channels);
    for (const auto channel : std::views::iota (std::size_t{ 0 }, channels))
      drop_pointers[channel] =
        drop_scratch.data () + channel * max_frames_per_process;

    reset ();
  }

  /** Clears the stretcher and feeds its start padding. */
  void reset () noexcept
  {
    stretcher->reset ();
    discard_remaining = stretcher->getStartDelay ();
    for (const auto channel : std::views::iota (std::size_t{ 0 }, channels))
      pad_pointers[channel] = zero_pad.data ();

    const auto pad = stretcher->getPreferredStartPad ();
    for (std::size_t fed = 0; fed < pad;)
      {
        const auto frames = (std::min) (pad - fed, max_frames_per_process);
        stretcher->process (pad_pointers.data (), frames, false);
        drop_start_delay ();
        fed += frames;
      }
  }

  /**
   * @brief Retrieves and discards the frames of the output that lie in the
   * start delay of the stretcher.
   *
   * The library produces these frames as output before the frames that
   * answer the input; discarding them as soon as they appear keeps the
   * output buffers of the library from filling up with them.
   */
  void drop_start_delay () noexcept
  {
    while (discard_remaining > 0)
      {
        const int raw_available = stretcher->available ();
        if (raw_available <= 0)
          return;
        const auto to_drop =
          (std::min) (discard_remaining,
                      (std::min) (static_cast<std::size_t> (raw_available),
                                  max_frames_per_process));
        const auto dropped =
          stretcher->retrieve (drop_pointers.data (), to_drop);
        if (dropped == 0)
          return;
        discard_remaining -= dropped;
      }
  }

  std::size_t                channels;
  std::size_t                max_frames_per_process;
  std::unique_ptr<Stretcher> stretcher;
  std::vector<float>         zero_pad;
  std::vector<const float *> pad_pointers;
  std::vector<float>         drop_scratch;
  std::vector<float *>       drop_pointers;
  std::size_t                discard_remaining{};
};

RubberBandRealtimeStretchEngine::RubberBandRealtimeStretchEngine (
  const StretchOptions &options,
  units::sample_rate_t  sample_rate,
  std::size_t           channels,
  std::size_t           max_frames_per_process)
    : impl_ (
        std::make_unique<
          Impl> (options, sample_rate, channels, max_frames_per_process))
{
}

RubberBandRealtimeStretchEngine::~RubberBandRealtimeStretchEngine () = default;

std::size_t
RubberBandRealtimeStretchEngine::channels () const noexcept
{
  return impl_->channels;
}

std::size_t
RubberBandRealtimeStretchEngine::max_frames_per_process () const noexcept
{
  return impl_->max_frames_per_process;
}

void
RubberBandRealtimeStretchEngine::set_time_ratio_impl (double ratio) noexcept
{
  if (ratio == impl_->stretcher->getTimeRatio ())
    return;
  impl_->stretcher->setTimeRatio (ratio);
}

void
RubberBandRealtimeStretchEngine::process_impl (
  const float * const * input,
  std::size_t           frames) noexcept
{
  impl_->stretcher->process (input, frames, false);
  impl_->drop_start_delay ();
}

std::size_t
RubberBandRealtimeStretchEngine::available_impl () const noexcept
{
  const int available = impl_->stretcher->available ();
  return available > 0 ? static_cast<std::size_t> (available) : 0;
}

std::size_t
RubberBandRealtimeStretchEngine::retrieve_impl (
  float * const * output,
  std::size_t     frames) noexcept
{
  return impl_->stretcher->retrieve (output, frames);
}

void
RubberBandRealtimeStretchEngine::reset_impl () noexcept
{
  impl_->reset ();
}

} // namespace zrythm::dsp
