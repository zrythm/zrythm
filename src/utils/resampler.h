// SPDX-FileCopyrightText: © 2023-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "zrythm-config.h"

#include <memory>
#include <string_view>

#include "utils/audio.h"
#include "utils/types.h"

/**
 * @addtogroup utils
 *
 * @{
 */

/**
 * Audio resampler.
 *
 * Takes and returns planar 32-bit float audio buffers.
 */
class Resampler
{
public:
  enum class Quality
  {
    Quick,
    Low,
    Medium,
    High,
    VeryHigh,
  };

  /**
   * Creates a resampler for @p num_channels channels.
   *
   * @throw ZrythmException if a sample rate is not above zero, if
   * @p num_channels is less than 1, or if the resampler could not be
   * created.
   */
  Resampler (
    double  input_rate,
    double  output_rate,
    int     num_channels,
    Quality quality);

  ~Resampler ();

  Resampler (const Resampler &) = delete;
  Resampler &operator= (const Resampler &) = delete;

  /**
   * Resamples @p in_frames.
   *
   * All input frames are consumed. @p out_frames is resized to the number
   * of frames produced and its previous content is discarded. @p out_frames
   * must be a different buffer than @p in_frames.
   *
   * @throw ZrythmException if @p out_frames is @p in_frames, if the
   * channel count of @p in_frames differs from the resampler's, if the
   * resampler was already flushed, or on a resampling error.
   */
  void process (
    const zrythm::utils::audio::AudioBuffer &in_frames,
    zrythm::utils::audio::AudioBuffer       &out_frames);

  /**
   * Signals the end of the input and returns the frames the resampler
   * still holds.
   *
   * @p out_frames follows the same contract as in process().
   *
   * @throw ZrythmException if the resampler was already flushed, or on a
   * resampling error.
   */
  void flush (zrythm::utils::audio::AudioBuffer &out_frames);

  /** Returns the name soxr reports for the resampling engine in use. */
  [[nodiscard]] std::string_view get_engine_name () const;

private:
  class Impl;
  std::unique_ptr<Impl> pimpl_;
};

/**
 * @}
 */
