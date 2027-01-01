// SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstddef>
#include <memory>
#include <stdexcept>

#include "dsp/realtime_stretch_engine.h"
#include "dsp/rubberband_realtime_stretch_engine.h"
#include "dsp/timestretch_engine.h"
#include "utils/units.h"

namespace zrythm::dsp
{

std::unique_ptr<IRealtimeStretchEngine>
create_realtime_stretch_engine (
  const StretchOptions &options,
  units::sample_rate_t  sample_rate,
  std::size_t           channels,
  std::size_t           max_frames_per_process)
{
  if (
    sample_rate <= units::sample_rate (0) || channels == 0
    || max_frames_per_process == 0)
    throw std::invalid_argument (
      "the sample rate, channel count and maximum process size must be "
      "positive");

  switch (options.algorithm)
    {
    case StretchOptions::Algorithm::Beats:
    case StretchOptions::Algorithm::Monophonic:
    case StretchOptions::Algorithm::Polyphonic:
      return std::make_unique<RubberBandRealtimeStretchEngine> (
        options, sample_rate, channels, max_frames_per_process);
    case StretchOptions::Algorithm::Repitch:
      break;
    }
  throw std::runtime_error (
    "no time-stretch engine supports the requested algorithm");
}

} // namespace zrythm::dsp
