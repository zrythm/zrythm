// SPDX-FileCopyrightText: © 2023-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>
#include <ranges>
#include <string_view>
#include <vector>

#include "utils/audio.h"
#include "utils/exceptions.h"
#include "utils/logger.h"
#include "utils/resampler.h"

#include <fmt/format.h>
#include <soxr.h>

using zrythm::utils::ZrythmException;

namespace
{

/**
 * Serializes the soxr calls that touch state shared between resampler
 * instances.
 *
 * soxr_create() writes a global trace level. The cr32 and cr64 engines
 * read and resize a global FFT table during resampling; the cr32s and
 * cr64s engines keep all of their state per instance.
 */
std::mutex &
soxr_shared_state_mutex ()
{
  static std::mutex mutex;
  return mutex;
}

/** Returns whether @p engine keeps all of its state per instance. */
bool
engine_has_instance_local_state (std::string_view engine)
{
  return engine == "cr32s" || engine == "cr64s";
}

unsigned long
quality_recipe (Resampler::Quality quality)
{
  switch (quality)
    {
    case Resampler::Quality::Quick:
      return SOXR_QQ;
    case Resampler::Quality::Low:
      return SOXR_LQ;
    case Resampler::Quality::Medium:
      return SOXR_MQ;
    case Resampler::Quality::High:
      return SOXR_HQ;
    case Resampler::Quality::VeryHigh:
      return SOXR_VHQ;
    }
  z_return_val_if_reached (SOXR_VHQ);
}

} // namespace

class Resampler::Impl
{
  using AudioBuffer = zrythm::utils::audio::AudioBuffer;

public:
  Impl (
    const double  input_rate,
    const double  output_rate,
    const int     num_channels,
    const Quality quality)
      : channels_ (num_channels)
  {
    if (input_rate <= 0.0 || output_rate <= 0.0)
      {
        throw ZrythmException (
          fmt::format (
            "Cannot resample from {} Hz to {} Hz", input_rate, output_rate));
      }
    if (num_channels < 1)
      {
        throw ZrythmException (
          fmt::format ("Cannot resample {} channels", num_channels));
      }

    const auto io_spec = soxr_io_spec (SOXR_FLOAT32_S, SOXR_FLOAT32_S);
    const auto quality_spec = soxr_quality_spec (quality_recipe (quality), 0);

    soxr_error_t error = nullptr;
    {
      const std::scoped_lock lock (soxr_shared_state_mutex ());
      priv_ = soxr_create (
        input_rate, output_rate, static_cast<unsigned int> (num_channels),
        &error, &io_spec, &quality_spec, nullptr);
    }
    if (error != nullptr)
      {
        throw ZrythmException (
          fmt::format ("Failed to create soxr instance: {}", error));
      }

    input_rate_ = input_rate;
    output_rate_ = output_rate;
    engine_ = soxr_engine (priv_);
    needs_lock_ = !engine_has_instance_local_state (engine_);
    in_ptrs_.resize (static_cast<size_t> (num_channels));
    out_ptrs_.resize (static_cast<size_t> (num_channels));

    z_debug (
      "created a resampler for {} channels at {:.2f} Hz to {:.2f} Hz using "
      "the {} engine",
      num_channels, input_rate, output_rate, engine_);
  }

  ~Impl () { soxr_delete (priv_); }

  void process (const AudioBuffer &in, AudioBuffer &out)
  {
    if (&in == &out)
      {
        throw ZrythmException (
          "The input and the output of the resampler must be different "
          "buffers");
      }
    if (in.getNumChannels () != channels_)
      {
        throw ZrythmException (
          fmt::format (
            "Expected {} channels to resample, got {}", channels_,
            in.getNumChannels ()));
      }
    if (flushed_)
      {
        throw ZrythmException (
          "Cannot resample more frames after the resampler was flushed");
      }

    run (&in, out);
  }

  void flush (AudioBuffer &out)
  {
    if (flushed_)
      {
        throw ZrythmException ("Cannot flush the resampler twice");
      }
    flushed_ = true;

    run (nullptr, out);
  }

private:
  /**
   * Runs soxr until the input is consumed and the output is drained.
   *
   * Holds the shared state lock for the duration when the engine needs
   * it.
   *
   * @param in Input frames, or nullptr to signal the end of the input.
   * @param out Replaced by the frames produced.
   *
   * @throw ZrythmException on a soxr error, or if the output exceeds the
   * maximum buffer size.
   */
  void run (const AudioBuffer * in, AudioBuffer &out)
  {
    std::unique_lock lock (soxr_shared_state_mutex (), std::defer_lock);
    if (needs_lock_)
      {
        lock.lock ();
      }

    const auto in_frames =
      in != nullptr ? static_cast<size_t> (in->getNumSamples ()) : 0;
    const auto channel_count = static_cast<size_t> (channels_);
    const auto channels = std::views::iota (size_t{ 0 }, channel_count);

    size_t capacity = estimate_output_frames (in_frames);
    out.setSize (channels_, to_num_samples (capacity), false, false, true);
    for (const auto channel : channels)
      {
        if (in != nullptr)
          {
            in_ptrs_[channel] = in->getReadPointer (static_cast<int> (channel));
          }
        out_ptrs_[channel] = out.getWritePointer (static_cast<int> (channel));
      }

    size_t consumed = 0;
    size_t produced = 0;
    for (;;)
      {
        size_t             idone = 0;
        size_t             odone = 0;
        const soxr_error_t error = soxr_process (
          priv_,
          in != nullptr ? static_cast<soxr_in_t> (in_ptrs_.data ()) : nullptr,
          in_frames - consumed, &idone,
          static_cast<soxr_out_t> (out_ptrs_.data ()), capacity - produced,
          &odone);
        if (error != nullptr)
          {
            throw ZrythmException (
              fmt::format ("soxr_process() error: {}", error));
          }

        consumed += idone;
        produced += odone;
        for (const auto channel : channels)
          {
            if (in != nullptr)
              {
                in_ptrs_[channel] += idone;
              }
            out_ptrs_[channel] += odone;
          }

        // soxr leaves output space unused only when it has no more frames
        // to give.
        if (produced < capacity && consumed >= in_frames)
          {
            break;
          }

        // The output buffer is full: make room and keep draining.
        capacity *= 2;
        out.setSize (channels_, to_num_samples (capacity), true, false, true);
        for (const auto channel : channels)
          {
            out_ptrs_[channel] =
              out.getWritePointer (static_cast<int> (channel)) + produced;
          }
      }

    out.setSize (channels_, to_num_samples (produced), true, false, true);
    std::ranges::fill (in_ptrs_, nullptr);
  }

  /**
   * Returns a frame count that holds the output for @p in_frames input
   * frames, or 1 when that is empty.
   *
   * @throw ZrythmException if the output exceeds the maximum buffer
   * size.
   */
  [[nodiscard]] size_t estimate_output_frames (size_t in_frames) const
  {
    // Frames the resampler still owes for the input it already holds.
    const double pending = std::max (0.0, soxr_delay (priv_));
    const double frames =
      std::ceil (
        (static_cast<double> (in_frames) * output_rate_ / input_rate_) + pending)
      + 1.0;
    check_buffer_size (frames);
    return std::max (size_t{ 1 }, static_cast<size_t> (frames));
  }

  /**
   * @throw ZrythmException if @p frames exceed the buffer size limit.
   */
  static void check_buffer_size (double frames)
  {
    if (frames > static_cast<double> (std::numeric_limits<int>::max ()))
      {
        throw ZrythmException (
          fmt::format (
            "Resampled output of {} frames exceeds the maximum buffer size",
            frames));
      }
  }

  [[nodiscard]] static int to_num_samples (size_t frames)
  {
    check_buffer_size (static_cast<double> (frames));
    return static_cast<int> (frames);
  }

public:
  /** Private data. */
  soxr_t priv_ = nullptr;

  int    channels_ = 0;
  double input_rate_ = 0;
  double output_rate_ = 0;

  /** Name reported by soxr for the engine in use. */
  std::string_view engine_;

  /** Whether soxr calls on this instance touch state shared with others. */
  bool needs_lock_ = false;

  /** Whether the end of the input was signaled. */
  bool flushed_ = false;

  /** Per-channel input position while frames are consumed. */
  std::vector<const float *> in_ptrs_;

  /** Per-channel output position, advanced as frames are produced. */
  std::vector<float *> out_ptrs_;
};

Resampler::Resampler (
  const double  input_rate,
  const double  output_rate,
  const int     num_channels,
  const Quality quality)
    : pimpl_ (
        std::make_unique<Impl> (input_rate, output_rate, num_channels, quality))
{
}

// Destructor needs to be defined here where Impl is a complete type
Resampler::~Resampler () = default;

void
Resampler::process (
  const zrythm::utils::audio::AudioBuffer &in_frames,
  zrythm::utils::audio::AudioBuffer       &out_frames)
{
  pimpl_->process (in_frames, out_frames);
}

void
Resampler::flush (zrythm::utils::audio::AudioBuffer &out_frames)
{
  pimpl_->flush (out_frames);
}

std::string_view
Resampler::get_engine_name () const
{
  return pimpl_->engine_;
}
