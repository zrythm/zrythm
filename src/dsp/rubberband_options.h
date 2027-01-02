// SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstdint>
#include <stdexcept>

#include "dsp/timestretch_engine.h"

#include <rubberband/RubberBandStretcher.h>

namespace zrythm::dsp::detail
{

using RubberBandOptions = RubberBand::RubberBandStretcher::Options;

/** The engine that Rubber Band flags select. */
enum class RubberBandEngine : std::uint8_t
{
  /** The engine of the stretch algorithm: R3 (Finer) for Polyphonic, and
   * R2 (Faster) with the detector and transient options of the material
   * for Beats and Monophonic. */
  ByAlgorithm,
  /** The R3 (Finer) engine for every algorithm. */
  Finer,
};

/**
 * @brief Returns the Rubber Band flags of @p options and @p process_flags.
 *
 * @p process_flags holds the process mode and any flags that do not
 * follow from @p options. @p engine selects the engine. The analysis window
 * follows @ref StretchOptions::window.
 *
 * @throws std::invalid_argument if @p options asks to repitch, which Rubber
 * Band cannot do.
 */
[[nodiscard]] inline RubberBandOptions
make_rubberband_options (
  const StretchOptions &options,
  RubberBandOptions     process_flags,
  RubberBandEngine      engine)
{
  using RBS = RubberBand::RubberBandStretcher;

  if (options.algorithm == StretchOptions::Algorithm::Repitch)
    throw std::invalid_argument (
      "Rubber Band preserves pitch and cannot repitch");

  auto flags = process_flags;
  if (engine == RubberBandEngine::Finer)
    {
      flags = static_cast<RBS::Options> (flags | RBS::OptionEngineFiner);
    }
  else
    {
      switch (options.algorithm)
        {
        case StretchOptions::Algorithm::Beats:
          // R2 engine with percussive detection and crisp transients.
          flags = static_cast<RBS::Options> (
            flags | RBS::OptionEngineFaster | RBS::OptionDetectorPercussive
            | RBS::OptionTransientsCrisp);
          break;
        case StretchOptions::Algorithm::Monophonic:
          // R2 engine with soft detection and smooth transients.
          flags = static_cast<RBS::Options> (
            flags | RBS::OptionEngineFaster | RBS::OptionDetectorSoft
            | RBS::OptionTransientsSmooth);
          break;
        case StretchOptions::Algorithm::Polyphonic:
          // R3 (Finer) engine: highest quality; ignores the detector and
          // transient options.
          flags = static_cast<RBS::Options> (flags | RBS::OptionEngineFiner);
          break;
        case StretchOptions::Algorithm::Repitch:
          break;
        }
    }

  switch (options.window)
    {
    case StretchOptions::Window::Standard:
      break;
    case StretchOptions::Window::Short:
      flags = static_cast<RBS::Options> (flags | RBS::OptionWindowShort);
      break;
    }

  if (options.preserve_formants)
    flags = static_cast<RBS::Options> (flags | RBS::OptionFormantPreserved);

  return flags;
}

} // namespace zrythm::dsp::detail
