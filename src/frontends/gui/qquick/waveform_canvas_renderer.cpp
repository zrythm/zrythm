// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <ranges>
#include <span>
#include <vector>

#include "dsp/rendered_clip_reader.h"
#include "frontends/gui/qquick/audio_clip_waveform_canvas_item.h"
#include "frontends/gui/qquick/waveform_canvas_item.h"
#include "frontends/gui/qquick/waveform_canvas_renderer.h"
#include "utils/units.h"

#include <au/math.hh>

namespace zrythm::frontends::gui::qquick
{

namespace
{

/** Returns the height in the waveform of an audio value in [-1, 1]. */
float
to_peak (float value)
{
  return (std::clamp (value, -1.0f, 1.0f) + 1.0f) * 0.5f;
}

/** Minimum and maximum of each channel over the audio added so far. */
struct ChannelExtrema
{
  std::span<float> min_values;
  std::span<float> max_values;
  /** Whether audio was added. The entries hold audio only then. */
  bool has_audio{};
};

/**
 * @brief Adds the minimum and the maximum of each channel of @p clip to
 * @p extrema, over @p frame_count samples from the buffer index @p
 * first_index.
 *
 * The entries of @p extrema that hold no audio yet are replaced.
 */
void
add_unfaded_buffer_peaks (
  const dsp::RenderedAudioClip &clip,
  int                           first_index,
  std::size_t                   frame_count,
  ChannelExtrema               &extrema)
{
  for (const auto ch : std::views::iota (0zu, extrema.min_values.size ()))
    {
      const auto * samples =
        clip.samples.getReadPointer (static_cast<int> (ch), first_index);
      const auto range = juce::FloatVectorOperations::findMinAndMax (
        samples, static_cast<int> (frame_count));
      extrema.min_values[ch] =
        extrema.has_audio
          ? (std::min) (extrema.min_values[ch], range.getStart ())
          : range.getStart ();
      extrema.max_values[ch] =
        extrema.has_audio
          ? (std::max) (extrema.max_values[ch], range.getEnd ())
          : range.getEnd ();
    }
}

/**
 * @brief Adds each channel of @p clip to @p extrema with the gains of
 * @p fades applied, over @p frame_count samples from the buffer index @p
 * first_index.
 *
 * The sample at @p first_index plays at @p at samples after the clip start.
 * Each sample gets the product of the gains of the fades at its position.
 * The entries of @p extrema that hold no audio yet are replaced.
 */
void
add_faded_buffer_peaks (
  const dsp::RenderedAudioClip   &clip,
  int                             first_index,
  std::size_t                     frame_count,
  units::sample_t                 at,
  std::span<const dsp::AudioFade> fades,
  ChannelExtrema                 &extrema)
{
  const auto num_channels = extrema.min_values.size ();
  for (const auto i : std::views::iota (std::size_t{ 0 }, frame_count))
    {
      float gain = 1.f;
      for (const auto &fade : fades)
        gain *= dsp::get_fade_gain (
          fade, at + units::samples (static_cast<std::int64_t> (i)));
      // The first value replaces the entries, which hold no audio yet.
      const bool has_value = extrema.has_audio || i > 0;
      for (const auto ch : std::views::iota (0zu, num_channels))
        {
          const auto value =
            clip.samples.getReadPointer (static_cast<int> (ch), first_index)[i]
            * gain;
          extrema.min_values[ch] =
            has_value ? (std::min) (extrema.min_values[ch], value) : value;
          extrema.max_values[ch] =
            has_value ? (std::max) (extrema.max_values[ch], value) : value;
        }
    }
}

/**
 * @brief Adds @p count samples of @p clip from the buffer index @p
 * source_start to @p extrema, with the gains of @p fades applied.
 *
 * The first sample plays at @p position samples after the clip start.
 * Samples outside the buffer are left out.
 */
void
add_buffer_peaks (
  const dsp::RenderedAudioClip   &clip,
  units::sample_t                 source_start,
  units::sample_t                 count,
  units::sample_t                 position,
  std::span<const dsp::AudioFade> fades,
  ChannelExtrema                 &extrema)
{
  const auto total_frames =
    units::samples (static_cast<int64_t> (clip.samples.getNumSamples ()));
  const auto first = max (units::samples (0), source_start);
  const auto last = min (total_frames, source_start + count);
  if (first >= last)
    return;
  // The samples that are left out at the start move the positions of the
  // samples that are added.
  const auto at = position + (first - source_start);
  const auto frames = last - first;
  const auto frame_count = static_cast<std::size_t> (frames.in (units::samples));
  const auto first_index = static_cast<int> (first.in (units::samples));

  if (dsp::is_gain_one (fades, at, at + frames))
    add_unfaded_buffer_peaks (clip, first_index, frame_count, extrema);
  else
    add_faded_buffer_peaks (clip, first_index, frame_count, at, fades, extrema);
  extrema.has_audio = true;
}

/**
 * @brief Returns the sample of @p region that plays @p position samples
 * after the clip start.
 *
 * The loop passes of the clip start at the end of the region, and each pass
 * plays the region from its start.
 */
units::sample_t
map_to_loop_sample (const WaveformLoopRegion &region, units::sample_t position)
{
  const auto length = region.end - region.start;
  auto       phase = (position - region.end) % length;
  if (phase < units::samples (0))
    phase += length;
  return region.start + phase;
}

/**
 * @brief Adds the audio that @p clip plays in [@p from, @p to) to @p
 * extrema.
 *
 * Past the last pass of the clip, the positions play @p loop_wrap_region
 * when it is set. The audio of the passes of the clip gets the gains of @p
 * fades.
 */
void
add_range_peaks (
  const dsp::RenderedAudioClip     &clip,
  units::sample_t                   from,
  units::sample_t                   to,
  std::optional<WaveformLoopRegion> loop_wrap_region,
  std::span<const dsp::AudioFade>   fades,
  ChannelExtrema                   &extrema)
{
  auto sample_pos = from;
  while (sample_pos < to)
    {
      const auto pass = clip.pass_at (sample_pos);
      if (pass.has_value ())
        {
          const auto piece_end = min (to, pass->end);
          add_buffer_peaks (
            clip, pass->source_start + (sample_pos - pass->start),
            piece_end - sample_pos, sample_pos, fades, extrema);
          sample_pos = piece_end;
          continue;
        }
      if (!loop_wrap_region.has_value ())
        return;
      const auto &region = *loop_wrap_region;
      const auto  source = map_to_loop_sample (region, sample_pos);
      const auto  piece_end = min (to, sample_pos + (region.end - source));
      // The loop pass past the end of the clip plays without fades.
      add_buffer_peaks (
        clip, source, piece_end - sample_pos, sample_pos, {}, extrema);
      sample_pos = piece_end;
    }
}

} // namespace

std::vector<int64_t>
compute_frame_mapping (
  int                             canvas_width,
  double                          reference_width,
  double                          reference_x,
  std::function<int64_t (double)> content_fraction_to_frame)
{
  if (canvas_width <= 0)
    return {};

  const double eff_width =
    (reference_width > 0) ? reference_width : canvas_width;

  std::vector<int64_t> frames (static_cast<size_t> (canvas_width) + 1);
  for (const auto px : std::views::iota (0, canvas_width + 1))
    {
      const double fraction =
        (static_cast<double> (px) + reference_x) / eff_width;
      frames[static_cast<size_t> (px)] = content_fraction_to_frame (fraction);
    }
  return frames;
}

std::vector<int64_t>
compute_linear_frame_mapping (
  int     canvas_width,
  double  reference_width,
  double  reference_x,
  int64_t total_frames)
{
  return compute_frame_mapping (
    canvas_width, reference_width, reference_x, [total_frames] (double frac) {
      return static_cast<int64_t> (frac * static_cast<double> (total_frames));
    });
}

std::vector<int64_t>
compute_timeline_frame_mapping (
  int                  canvas_width,
  double               reference_width,
  double               reference_x,
  const dsp::TempoMap &tempo_map,
  dsp::TimelineTick    clip_start_tick,
  double               timeline_tick_duration)
{
  const auto clip_start_sample =
    tempo_map.tick_to_samples_rounded (clip_start_tick);

  return compute_frame_mapping (
    canvas_width, reference_width, reference_x, [&] (double fraction) {
      const auto tick = dsp::TimelineTick{ units::ticks (
        clip_start_tick.asDouble () + fraction * timeline_tick_duration) };
      const auto abs_sample = tempo_map.tick_to_samples_rounded (tick);
      return (abs_sample - clip_start_sample).in (units::samples);
    });
}

std::vector<int64_t>
compute_source_frame_mapping (
  int                         canvas_width,
  double                      reference_width,
  double                      reference_x,
  const dsp::ContentTimeWarp &warp,
  dsp::ContentTick            source_content_ticks,
  dsp::TimelineTick           source_timeline_ticks,
  int64_t                     total_frames)
{
  if (canvas_width <= 0)
    return {};
  if (
    source_content_ticks <= dsp::ContentTick{}
    || source_timeline_ticks <= dsp::TimelineTick{} || total_frames <= 0)
    return std::vector<int64_t> (static_cast<size_t> (canvas_width) + 1, 0);

  const double total_frames_d = static_cast<double> (total_frames);

  return compute_frame_mapping (
    canvas_width, reference_width, reference_x, [&] (double fraction) {
      if (fraction < 0.0)
        return int64_t{ -1 };
      const auto   rel_tl = fraction * source_timeline_ticks;
      const auto   ct = warp.timelineTicksRelativeToContent (rel_tl);
      const double frame = (ct / source_content_ticks) * total_frames_d;
      return static_cast<int64_t> (std::llround (frame));
    });
}

std::vector<std::vector<WaveformPeak>>
compute_waveform_peaks (
  const juce::AudioSampleBuffer &buffer,
  const std::vector<int64_t>    &pixel_frames,
  int                            canvas_width)
{
  const int     num_channels = buffer.getNumChannels ();
  const int64_t total_frames = buffer.getNumSamples ();

  if (num_channels == 0 || total_frames == 0 || canvas_width <= 0)
    return {};

  if (static_cast<int> (pixel_frames.size ()) < canvas_width + 1)
    return {};

  std::vector<std::vector<WaveformPeak>> peaks (num_channels);
  for (auto &peak : peaks)
    peak.resize (canvas_width);

  for (const auto px : std::views::iota (0, canvas_width))
    {
      const int64_t start_frame = pixel_frames[static_cast<size_t> (px)];
      int64_t       end_frame = pixel_frames[static_cast<size_t> (px) + 1];

      // A pixel outside the buffer is silent.
      if (start_frame < 0 || start_frame >= total_frames)
        {
          for (auto &peak : peaks)
            peak[px] = { .min = 0.5f, .max = 0.5f };
          continue;
        }
      end_frame = std::min (end_frame, total_frames);

      const int64_t count = std::max (int64_t{ 1 }, end_frame - start_frame);

      // Safety net: verify all buffer accesses are in bounds before
      // reaching juce::AudioSampleBuffer (whose assertions only log, not
      // abort, in some configurations).
      assert (start_frame >= 0 && start_frame < total_frames);
      assert (start_frame + count <= total_frames);

      for (const auto ch : std::views::iota (0, num_channels))
        {
          const float * samples =
            buffer.getReadPointer (ch, static_cast<int> (start_frame));
          const auto range = juce::FloatVectorOperations::findMinAndMax (
            samples, static_cast<int> (count));
          peaks[ch][px] = {
            .min = to_peak (range.getStart ()),
            .max = to_peak (range.getEnd ()),
          };
        }
    }

  return peaks;
}

std::vector<std::vector<WaveformPeak>>
compute_rendered_clip_peaks (
  const dsp::RenderedAudioClip     &clip,
  const std::vector<int64_t>       &pixel_frames,
  int                               canvas_width,
  std::optional<WaveformLoopRegion> loop_wrap_region,
  std::span<const dsp::AudioFade>   fades)
{
  const auto &buffer = clip.samples;
  const int   num_channels = buffer.getNumChannels ();
  const auto  total_frames =
    units::samples (static_cast<int64_t> (buffer.getNumSamples ()));

  if (
    num_channels == 0 || total_frames <= units::samples (0) || canvas_width <= 0)
    return {};

  if (static_cast<int> (pixel_frames.size ()) < canvas_width + 1)
    return {};

  if (
    loop_wrap_region.has_value ()
    && loop_wrap_region->end <= loop_wrap_region->start)
    return {};

  std::vector<std::vector<WaveformPeak>> peaks (num_channels);
  for (auto &peak : peaks)
    peak.resize (canvas_width);

  std::vector<float> min_values (static_cast<size_t> (num_channels));
  std::vector<float> max_values (static_cast<size_t> (num_channels));

  for (const auto px : std::views::iota (0, canvas_width))
    {
      const auto start_frame = pixel_frames[static_cast<size_t> (px)];
      const auto end_frame =
        std::max (start_frame + 1, pixel_frames[static_cast<size_t> (px) + 1]);

      // The pixel is silent when it lies before the clip.
      if (start_frame < 0)
        {
          for (auto &peak : peaks)
            peak[px] = { .min = 0.5f, .max = 0.5f };
          continue;
        }

      std::ranges::fill (min_values, 0.f);
      std::ranges::fill (max_values, 0.f);
      ChannelExtrema extrema{
        .min_values = min_values, .max_values = max_values
      };
      add_range_peaks (
        clip, units::samples (start_frame), units::samples (end_frame),
        loop_wrap_region, fades, extrema);

      for (const auto ch : std::views::iota (0, num_channels))
        {
          peaks[ch][px] = {
            .min = to_peak (min_values[ch]), .max = to_peak (max_values[ch])
          };
        }
    }

  return peaks;
}

void
WaveformCanvasRenderer::synchronizeData (QCanvasPainterItem * item)
{
  auto * waveform_item = qobject_cast<WaveformCanvasItem *> (item);
  if (waveform_item == nullptr)
    return;

  const float new_width = static_cast<float> (waveform_item->width ());
  const float new_height = static_cast<float> (waveform_item->height ());

  const bool size_changed =
    !qFuzzyCompare (prev_width_, new_width)
    || !qFuzzyCompare (prev_height_, new_height);
  const uint64_t new_generation = waveform_item->bufferGeneration ();
  const bool     buffer_changed = (new_generation != prev_generation_);

  reference_width_ = waveform_item->effectiveReferenceWidth ();
  reference_x_ = waveform_item->referenceX ();
  const bool source_changed =
    !qFuzzyCompare (prev_reference_width_, reference_width_)
    || !qFuzzyCompare (prev_reference_x_, reference_x_);

  // The raw pointers below are valid only for the duration of synchronizeData()
  // (the GUI thread is blocked during this call). compute_peaks() copies the
  // data into peaks_, which paint() reads.
  waveform_color_ = waveform_item->waveformColor ();
  outline_color_ = waveform_item->outlineColor ();
  audio_buffer_ = waveform_item->audioBuffer ();
  const auto * audio_clip_item =
    qobject_cast<const AudioClipWaveformCanvasItem *> (item);
  rendered_clip_ =
    audio_clip_item != nullptr ? audio_clip_item->renderedClip ().get () : nullptr;
  const auto loop_wrap_region =
    audio_clip_item != nullptr
      ? audio_clip_item->loopPreviewRegion ()
      : std::nullopt;
  const auto fades =
    audio_clip_item != nullptr
      ? audio_clip_item->userFades ()
      : std::span<const dsp::AudioFade>{};
  const bool loop_wrap_changed = loop_wrap_region != loop_wrap_region_;

  prev_generation_ = new_generation;
  prev_width_ = new_width;
  prev_height_ = new_height;
  canvas_width_ = new_width;
  canvas_height_ = new_height;
  prev_reference_width_ = reference_width_;
  prev_reference_x_ = reference_x_;
  loop_wrap_region_ = loop_wrap_region;

  if (buffer_changed || size_changed || source_changed || loop_wrap_changed)
    {
      // Compute per-pixel frame mapping only when peaks need recomputation.
      // Audio clips dispatch between RenderedClip timeline mapping and
      // UnwoundContent source-warp mapping; other waveform items use linear
      // mapping.
      const int canvas_width_int = static_cast<int> (new_width);
      if (audio_clip_item != nullptr)
        {
          pixel_frames_ = audio_clip_item->computeFrameMapping (
            canvas_width_int, reference_width_, reference_x_);
        }
      else
        {
          pixel_frames_ = compute_linear_frame_mapping (
            canvas_width_int, reference_width_, reference_x_,
            audio_buffer_ != nullptr ? audio_buffer_->getNumSamples () : 0);
        }
      compute_peaks (fades);
    }
}

void
WaveformCanvasRenderer::compute_peaks (std::span<const dsp::AudioFade> fades)
{
  if (rendered_clip_ != nullptr)
    {
      peaks_ = compute_rendered_clip_peaks (
        *rendered_clip_, pixel_frames_, static_cast<int> (canvas_width_),
        loop_wrap_region_, fades);
      num_channels_ = static_cast<int> (peaks_.size ());
      return;
    }

  if (audio_buffer_ == nullptr)
    {
      peaks_.clear ();
      num_channels_ = 0;
      return;
    }

  peaks_ = compute_waveform_peaks (
    *audio_buffer_, pixel_frames_, static_cast<int> (canvas_width_));
  num_channels_ = static_cast<int> (peaks_.size ());
}

void
WaveformCanvasRenderer::paint (QCanvasPainter * painter)
{
  if (peaks_.empty () || num_channels_ == 0)
    return;

  const float w = canvas_width_;
  const float h = canvas_height_;
  const float channel_height = h / static_cast<float> (num_channels_);
  const int   num_steps = static_cast<int> (peaks_[0].size ());
  const float px_step = w / static_cast<float> (num_steps);

  painter->setFillStyle (waveform_color_);
  painter->setStrokeStyle (outline_color_);
  painter->setLineWidth (1.0f);
  painter->setAntialias (0.0);

  for (const auto ch : std::views::iota (0, num_channels_))
    {
      painter->save ();
      painter->translate (0.0f, static_cast<float> (ch) * channel_height);

      painter->beginPath ();

      const auto &ch_peaks = peaks_.at (ch);

      // Upper envelope (max values) left-to-right
      for (const auto step : std::views::iota (0, num_steps))
        {
          const float px = static_cast<float> (step) * px_step;
          const float y = (1.0f - ch_peaks[step].max) * channel_height;
          if (step == 0)
            painter->moveTo (px, y);
          else
            painter->lineTo (px, y);
        }

      // Lower envelope (min values) right-to-left to close the shape
      for (
        const auto step : std::views::iota (0, num_steps) | std::views::reverse)
        {
          const float px = static_cast<float> (step) * px_step;
          const float y = (1.0f - ch_peaks[step].min) * channel_height;
          painter->lineTo (px, y);
        }

      painter->closePath ();
      painter->fill ();
      painter->stroke ();

      painter->restore ();
    }
}

} // namespace zrythm::frontends::gui::qquick
