// SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "dsp/curve.h"
#include "dsp/realtime_stretch_engine.h"
#include "dsp/rendered_clip.h"
#include "dsp/rendered_clip_reader.h"
#include "dsp/tempo_map.h"
#include "dsp/tick_types.h"
#include "dsp/time_warp_map.h"
#include "structure/arrangement/clip_renderer.h"
#include "structure/tracks/stretch_player.h"
#include "utils/units.h"

#include <au/math.hh>
#include <au/quantity.hh>

namespace zrythm::structure::tracks
{

namespace
{

constexpr units::sample_t kNoSamples{ units::samples (0) };
constexpr units::sample_t kOneSample{ units::samples (1) };

/** Frames of the crossfade from the launch render to the engine output. */
constexpr units::precise_second_t kCrossfadeLength = units::seconds (0.01);

/** Extra input frames that one player may feed in a block, as a multiple of
 * the block length. */
constexpr int64_t kExtraFramesPerBlock = 3;

} // anonymous namespace

StretchPlayer::StretchPlayer (
  std::shared_ptr<const dsp::RenderedAudioClip>                   rendered,
  std::shared_ptr<const arrangement::ClipRenderer::StretchSource> source,
  std::unique_ptr<dsp::IRealtimeStretchEngine>                    engine,
  units::precise_sample_rate_t                                    sample_rate)
    : rendered_ (std::move (rendered)), source_ (std::move (source)),
      engine_ (std::move (engine)), sample_rate_ (sample_rate)
{
  assert (rendered_ != nullptr);
  assert (source_ != nullptr);
  assert (engine_ != nullptr);
  assert (engine_->channels () == 2);
  assert (engine_->max_frames_per_process () > 0);
  assert (source_->samples.getNumChannels () == 2);
  assert (source_->layout.loop);
  assert (
    units::samples (source_->samples.getNumSamples ())
    == source_->layout.first_pass_length () + source_->layout.loop_length ());

  const auto max_frames =
    units::samples (static_cast<int64_t> (engine_->max_frames_per_process ()));
  scratch_frames_ = max (max_frames * 2, units::samples (1024));
  const auto scratch_count =
    static_cast<std::size_t> (scratch_frames_.in<int64_t> (units::samples));
  scratch_storage_.assign (scratch_count * 2, 0.f);
  scratch_ptrs_[0] = scratch_storage_.data ();
  scratch_ptrs_[1] = scratch_storage_.data () + scratch_count;

  crossfade_frames_ = max (
    kOneSample,
    au::round_as<int64_t> (units::samples, kCrossfadeLength * sample_rate_));
}

void
StretchPlayer::reset () noexcept
{
  state_ = State::Idle;
  expected_timeline_.reset ();
  timeline_start_ = kNoSamples;
  fed_stream_ = kNoSamples;
  discarded_ = kNoSamples;
  shortfall_ = kNoSamples;
  cross_start_ = kNoSamples;
  cross_end_ = kNoSamples;
  ratio_ = 1.0;
}

void
StretchPlayer::render_range (
  units::sample_t                 from,
  units::sample_t                 to,
  units::sample_t                 anchor_sample,
  dsp::TimelineTick               anchor_tick,
  const dsp::TempoMap            &tempo_map,
  dsp::ReadBlock                  block,
  std::span<const dsp::AudioFade> fades,
  std::size_t                    &bridge_budget,
  dsp::StereoOutput               out) noexcept
{
  if (to <= from)
    return;

  if (!expected_timeline_.has_value () || *expected_timeline_ != from)
    reset ();
  begin_block (block);

  const auto n = to - from;
  const auto s_from = stream_position_at (from, anchor_tick, tempo_map);
  const auto s_to = stream_position_at (to, anchor_tick, tempo_map);
  const auto ds = max (kOneSample, s_to - s_from);
  ratio_ = std::clamp (
    au::as_raw_number (
      static_cast<units::precise_sample_t> (n)
      / static_cast<units::precise_sample_t> (ds)),
    dsp::IRealtimeStretchEngine::kMinTimeRatio,
    dsp::IRealtimeStretchEngine::kMaxTimeRatio);

  if (state_ == State::Idle)
    {
      if (renders_on_live_grid (from, anchor_sample, s_from))
        {
          add_render_output (
            from, to, anchor_sample, block, fades, std::nullopt, out);
          expected_timeline_ = to;
          return;
        }
      timeline_start_ = from;
      fed_stream_ = s_from;
      discarded_ = kNoSamples;
      shortfall_ = kNoSamples;
      engine_->set_time_ratio (ratio_);
      engine_->reset ();
      state_ = State::Bridging;
    }
  else
    {
      engine_->set_time_ratio (ratio_);
    }

  if (state_ == State::Bridging)
    {
      add_render_output (
        from, to, anchor_sample, block, fades, std::nullopt, out);
      feed_stream (ds);
      const auto elapsed = to - timeline_start_;
      discard_until (elapsed);
      while (discarded_ < elapsed)
        {
          const auto fed = feed_extra (elapsed - discarded_, bridge_budget);
          if (fed <= kNoSamples)
            break;
          discard_until (elapsed);
        }
      if (discarded_ >= elapsed)
        {
          state_ = State::Crossfading;
          cross_start_ = to;
          cross_end_ = to + crossfade_frames_;
        }
    }
  else if (state_ == State::Crossfading)
    {
      feed_stream (ds);
      top_up (shortfall_ + n, bridge_budget);
      const dsp::AudioFade cross_fade_in{
        .start = cross_start_,
        .end = cross_end_,
        .curve = dsp::CurveOptions{},
        .start_higher = false,
      };
      add_engine_output (from, to, block, fades, cross_fade_in, out);
      const auto render_end = min (to, cross_end_);
      if (render_end > from)
        {
          const dsp::AudioFade cross_fade_out{
            .start = cross_start_,
            .end = cross_end_,
            .curve = dsp::CurveOptions{},
            .start_higher = true,
          };
          add_render_output (
            from, render_end, anchor_sample, block, fades, cross_fade_out, out);
        }
      if (to >= cross_end_)
        state_ = State::Playing;
    }
  else
    {
      feed_stream (ds);
      top_up (shortfall_ + n, bridge_budget);
      add_engine_output (from, to, block, fades, std::nullopt, out);
    }

  expected_timeline_ = to;
}

void
StretchPlayer::begin_block (dsp::ReadBlock block) noexcept
{
  if (budget_block_.has_value () && *budget_block_ == block.start)
    return;
  budget_block_ = block.start;
  block_frames_ = block.end - block.start;
  extra_used_ = kNoSamples;
}

units::sample_t
StretchPlayer::stream_position_at (
  units::sample_t      at,
  dsp::TimelineTick    anchor_tick,
  const dsp::TempoMap &tempo_map) const noexcept
{
  const auto ticks =
    tempo_map.samples_to_tick (static_cast<units::precise_sample_t> (at))
    - anchor_tick;
  return au::round_as<int64_t> (
    units::samples, ticks.asQuantity () / source_->bpm * sample_rate_);
}

units::sample_t
StretchPlayer::cursor_at (units::sample_t stream) const noexcept
{
  const auto first_pass = source_->layout.first_pass_length ();
  const auto loop_length = source_->layout.loop_length ();
  if (stream < kNoSamples)
    {
      auto remainder = stream % loop_length;
      if (remainder < kNoSamples)
        remainder += loop_length;
      return first_pass + remainder;
    }
  if (stream < first_pass)
    return stream;
  return first_pass + ((stream - first_pass) % loop_length);
}

units::sample_t
StretchPlayer::contiguous_frames (units::sample_t stream) const noexcept
{
  const auto first_pass = source_->layout.first_pass_length ();
  const auto loop_length = source_->layout.loop_length ();
  if (stream < kNoSamples)
    {
      auto remainder = stream % loop_length;
      if (remainder < kNoSamples)
        remainder += loop_length;
      return loop_length - remainder;
    }
  if (stream < first_pass)
    return first_pass - stream;
  return loop_length - ((stream - first_pass) % loop_length);
}

bool
StretchPlayer::renders_on_live_grid (
  units::sample_t at,
  units::sample_t anchor_sample,
  units::sample_t live_stream) const noexcept
{
  const auto offset = at - anchor_sample;
  const auto pass = rendered_->pass_at (offset);
  if (!pass.has_value ())
    return false;
  const auto render_frame = pass->source_start + (offset - pass->start);
  const auto render_stream =
    dsp::get_source_frame_at (source_->render_warp, render_frame);
  const auto first_pass = source_->layout.first_pass_length ();
  const auto loop_length = source_->layout.loop_length ();
  const auto live_index = cursor_at (live_stream);
  const auto tolerance = units::samples (2);
  if (live_index >= first_pass && render_stream >= first_pass)
    {
      auto difference = abs (live_index - render_stream) % loop_length;
      difference = min (difference, loop_length - difference);
      return difference <= tolerance;
    }
  return abs (live_index - render_stream) <= tolerance;
}

void
StretchPlayer::feed_stream (units::sample_t count) noexcept
{
  while (count > kNoSamples)
    {
      const auto take = min (
        min (count, contiguous_frames (fed_stream_)),
        units::samples (
          static_cast<int64_t> (engine_->max_frames_per_process ())));
      const auto index = cursor_at (fed_stream_).in<int> (units::samples);
      input_ptrs_[0] = source_->samples.getReadPointer (0, index);
      input_ptrs_[1] = source_->samples.getReadPointer (1, index);
      engine_->process (
        std::span<const float * const>{
          input_ptrs_.data (), input_ptrs_.size () },
        static_cast<std::size_t> (take.in<int64_t> (units::samples)));
      fed_stream_ += take;
      count -= take;
    }
}

units::sample_t
StretchPlayer::feed_extra (
  units::sample_t output_deficit,
  std::size_t    &bridge_budget) noexcept
{
  const auto per_player_left =
    block_frames_ * kExtraFramesPerBlock - extra_used_;
  if (per_player_left <= kNoSamples || bridge_budget == 0)
    return kNoSamples;
  const auto shared_left = units::samples (static_cast<int64_t> (bridge_budget));
  const auto budget_left = min (per_player_left, shared_left);
  const auto desired =
    (std::
       max) (int64_t{ 1 },
             static_cast<int64_t> (std::ceil (
               static_cast<double> (output_deficit.in<int64_t> (units::samples))
               / ratio_)));
  auto take_frames =
    (std::
       min) (desired, static_cast<int64_t> (engine_->max_frames_per_process ()));
  take_frames =
    (std::min) (take_frames, budget_left.in<int64_t> (units::samples));
  if (take_frames <= 0)
    return kNoSamples;
  const auto take = units::samples (take_frames);
  feed_stream (take);
  extra_used_ += take;
  bridge_budget -= static_cast<std::size_t> (take_frames);
  return take;
}

void
StretchPlayer::discard_until (units::sample_t elapsed) noexcept
{
  while (discarded_ < elapsed)
    {
      const auto available =
        units::samples (static_cast<int64_t> (engine_->available ()));
      if (available <= kNoSamples)
        break;
      const auto want =
        min (min (available, elapsed - discarded_), scratch_frames_);
      const auto want_frames =
        static_cast<std::size_t> (want.in<int64_t> (units::samples));
      const auto got = units::samples (
        static_cast<int64_t> (engine_->retrieve (
          std::span<float * const>{ scratch_ptrs_.data (), scratch_ptrs_.size () },
          want_frames)));
      if (got <= kNoSamples)
        break;
      discarded_ += got;
    }
}

void
StretchPlayer::top_up (units::sample_t needed, std::size_t &bridge_budget) noexcept
{
  while (true)
    {
      const auto available =
        units::samples (static_cast<int64_t> (engine_->available ()));
      if (available >= needed)
        break;
      const auto fed = feed_extra (needed - available, bridge_budget);
      if (fed <= kNoSamples)
        break;
    }
}

void
StretchPlayer::add_render_output (
  units::sample_t                 from,
  units::sample_t                 to,
  units::sample_t                 anchor_sample,
  dsp::ReadBlock                  block,
  std::span<const dsp::AudioFade> base_fades,
  std::optional<dsp::AudioFade>   cross_fade_out,
  dsp::StereoOutput               out) noexcept
{
  std::array<dsp::AudioFade, 5> fade_array;
  assert (
    base_fades.size () + (cross_fade_out.has_value () ? 1 : 0)
    <= fade_array.size ());
  std::size_t index = 0;
  for (const auto &fade : base_fades)
    fade_array[index++] = fade;
  if (cross_fade_out.has_value ())
    fade_array[index++] = *cross_fade_out;
  dsp::read_audio_range (
    *rendered_, anchor_sample,
    dsp::ReadRange{ .from = from, .to = to, .end = std::nullopt }, block,
    std::span<const dsp::AudioFade>{ fade_array.data (), index }, out);
}

void
StretchPlayer::add_engine_output (
  units::sample_t                 from,
  units::sample_t                 to,
  dsp::ReadBlock                  block,
  std::span<const dsp::AudioFade> base_fades,
  std::optional<dsp::AudioFade>   cross_fade_in,
  dsp::StereoOutput               out) noexcept
{
  std::array<dsp::AudioFade, 5> fade_array;
  assert (
    base_fades.size () + (cross_fade_in.has_value () ? 1 : 0)
    <= fade_array.size ());
  std::size_t index = 0;
  for (const auto &fade : base_fades)
    fade_array[index++] = fade;
  if (cross_fade_in.has_value ())
    fade_array[index++] = *cross_fade_in;
  const auto fades =
    std::span<const dsp::AudioFade>{ fade_array.data (), index };

  while (shortfall_ > kNoSamples)
    {
      const auto available =
        units::samples (static_cast<int64_t> (engine_->available ()));
      if (available <= kNoSamples)
        break;
      const auto drop = min (min (available, shortfall_), scratch_frames_);
      const auto drop_frames =
        static_cast<std::size_t> (drop.in<int64_t> (units::samples));
      const auto got = units::samples (
        static_cast<int64_t> (engine_->retrieve (
          std::span<float * const>{ scratch_ptrs_.data (), scratch_ptrs_.size () },
          drop_frames)));
      if (got <= kNoSamples)
        break;
      shortfall_ -= got;
    }

  auto at = from;
  while (at < to)
    {
      const auto want = min (to - at, scratch_frames_);
      const auto want_frames =
        static_cast<std::size_t> (want.in<int64_t> (units::samples));
      const auto got = units::samples (
        static_cast<int64_t> (engine_->retrieve (
          std::span<float * const>{ scratch_ptrs_.data (), scratch_ptrs_.size () },
          want_frames)));
      const auto got_frames =
        static_cast<std::size_t> (got.in<int64_t> (units::samples));
      if (got_frames < want_frames)
        {
          for (
            const auto channel :
            std::views::iota (std::size_t{ 0 }, scratch_ptrs_.size ()))
            std::fill_n (
              scratch_ptrs_[channel] + got_frames, want_frames - got_frames,
              0.f);
          shortfall_ += want - got;
        }
      dsp::add_audio_run (
        std::span<const float>{ scratch_ptrs_[0], want_frames },
        std::span<const float>{ scratch_ptrs_[1], want_frames }, at, block,
        fades, out);
      at += want;
    }
}

} // namespace zrythm::structure::tracks
