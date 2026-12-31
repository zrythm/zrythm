// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include "dsp/content_time_warp.h"
#include "dsp/rendered_clip.h"
#include "dsp/rendered_clip_reader.h"
#include "dsp/tempo_map.h"
#include "dsp/tick_types.h"
#include "utils/units.h"

#include <QColor>
#include <QtCanvasPainter/qcanvaspainter.h>
#include <QtCanvasPainter/qcanvaspainteritemrenderer.h>

#include <juce_audio_basics/juce_audio_basics.h>

namespace zrythm::frontends::gui::qquick
{

class WaveformCanvasItem;

/// A min/max peak pair for one pixel column, normalized to [0, 1].
struct WaveformPeak
{
  float min;
  float max;
};

/**
 * @brief Computes per-pixel buffer frame indices for waveform rendering.
 *
 * For each pixel X (0 to @p canvas_width), maps to a content fraction via
 * @p (X + reference_x) / reference_width, then applies
 * @p content_fraction_to_frame to get the buffer frame index.
 *
 * For constant tempo, the converter is linear (@p frac * total_frames). For
 * tempo ramps, it follows the clip's ContentTimeWarp, producing a non-linear
 * mapping so the waveform matches what plays at each timeline position.
 *
 * @return Vector of @p canvas_width + 1 frame indices. Pixel X covers frames
 * [result[X], result[X + 1]).
 */
std::vector<int64_t>
compute_frame_mapping (
  int                             canvas_width,
  double                          reference_width,
  double                          reference_x,
  std::function<int64_t (double)> content_fraction_to_frame);

/**
 * @brief Computes the mapping where each content fraction maps to
 * @p frac * @p total_frames.
 *
 * This is @ref compute_frame_mapping with a linear converter.
 */
std::vector<int64_t>
compute_linear_frame_mapping (
  int     canvas_width,
  double  reference_width,
  double  reference_x,
  int64_t total_frames);

/**
 * @brief Maps per-pixel content fractions to buffer frames using the tempo
 * map's tick-to-sample conversion.
 *
 * Each pixel X maps to a timeline tick via
 * @p clip_start_tick + fraction * @p timeline_tick_duration, then to a
 * buffer-relative sample via @p tempo_map.tick_to_samples_rounded(). This
 * produces a non-linear mapping when tempo changes within the clip, so the
 * waveform visually aligns with what plays at each timeline position.
 *
 * @return Vector of @p canvas_width + 1 frame indices.
 */
std::vector<int64_t>
compute_timeline_frame_mapping (
  int                  canvas_width,
  double               reference_width,
  double               reference_x,
  const dsp::TempoMap &tempo_map,
  dsp::TimelineTick    clip_start_tick,
  double               timeline_tick_duration);

/**
 * @brief Maps per-pixel fractions across an unwound audio source to native
 * source frames through @p warp.
 *
 * Each pixel X maps to a clip-relative timeline tick via
 * `fraction * source_timeline_ticks`, converts back to content ticks through
 * @p warp, and scales from `[0, source_content_ticks]` to `[0, total_frames]`.
 * Negative fractions map to `-1`.
 *
 * @return Vector of @p canvas_width + 1 frame indices.
 */
std::vector<int64_t>
compute_source_frame_mapping (
  int                         canvas_width,
  double                      reference_width,
  double                      reference_x,
  const dsp::ContentTimeWarp &warp,
  dsp::ContentTick            source_content_ticks,
  dsp::TimelineTick           source_timeline_ticks,
  int64_t                     total_frames);

/**
 * @brief Computes waveform peaks for an audio buffer using a precomputed
 * per-pixel frame mapping.
 *
 * @param buffer Source audio (can have multiple channels).
 * @param pixel_frames Frame indices for each pixel boundary (size must be at
 * least @p canvas_width + 1). Pixel X covers frames [pixel_frames[X],
 * pixel_frames[X + 1]).
 * @param canvas_width Number of pixel columns to compute.
 *
 * @return Peaks indexed as `[channel][pixel]`. The outer dimension has one
 * entry per audio channel and the inner dimension one per pixel column.
 */
std::vector<std::vector<WaveformPeak>>
compute_waveform_peaks (
  const juce::AudioSampleBuffer &buffer,
  const std::vector<int64_t>    &pixel_frames,
  int                            canvas_width);

/** The samples that the loop pass of a clip plays, in samples from the clip
 * start. */
struct WaveformLoopRegion
{
  units::sample_t start;
  units::sample_t end;

  friend bool
  operator== (const WaveformLoopRegion &, const WaveformLoopRegion &) = default;
};

/**
 * @brief Computes waveform peaks for a rendered clip.
 *
 * @param clip The rendered clip. Pixels past the end of a clip that repeats
 * show the loop pass.
 * @param pixel_frames Clip-relative sample indices for each pixel boundary
 * (size must be at least @p canvas_width + 1). Pixel X covers frames
 * [pixel_frames[X], pixel_frames[X + 1]).
 * @param canvas_width Number of pixel columns to compute.
 * @param loop_wrap_region The loop region of the clip, for a clip that does
 * not repeat. Past the end of the clip, the loop pass of the clip continues
 * in this region as it would at the clip end. A clip that repeats plays its
 * own loop pass and does not use the region.
 * @param fades The fades whose gains are applied to the samples of the clip,
 * in samples from the clip start. The gains of the fades that cover a sample
 * multiply. The loop pass that @p loop_wrap_region shows past the end of the
 * clip plays without fades.
 *
 * @return Peaks indexed as `[channel][pixel]`. A pixel where no audio plays
 * has zero amplitude. The vector is empty when @p loop_wrap_region is set
 * and its end is not past its start.
 */
std::vector<std::vector<WaveformPeak>>
compute_rendered_clip_peaks (
  const dsp::RenderedAudioClip     &clip,
  const std::vector<int64_t>       &pixel_frames,
  int                               canvas_width,
  std::optional<WaveformLoopRegion> loop_wrap_region = std::nullopt,
  std::span<const dsp::AudioFade>   fades = {});

/**
 * @brief Renders audio waveform peaks using QCanvasPainter.
 *
 * Peak computation happens in synchronizeData() (render thread).
 * Drawing happens in paint() (render thread).
 */
class WaveformCanvasRenderer : public QCanvasPainterItemRenderer
{
public:
  WaveformCanvasRenderer () = default;
  Q_DISABLE_COPY_MOVE (WaveformCanvasRenderer)

  void synchronizeData (QCanvasPainterItem * item) override;
  void paint (QCanvasPainter * painter) override;

private:
  void compute_peaks (std::span<const dsp::AudioFade> fades);

  // Cached visual state from the item
  QColor waveform_color_;
  QColor outline_color_;
  float  canvas_width_ = 0.0f;
  float  canvas_height_ = 0.0f;

  // Content density decoupling (from ClipCanvasItemBase)
  double reference_width_ = 0;
  double reference_x_ = 0;

  // Cached pointer to the audio buffer the item shows (owned by the item or
  // by its rendered clip)
  const juce::AudioSampleBuffer * audio_buffer_ = nullptr;
  // Cached rendered clip of the item, or nullptr
  const dsp::RenderedAudioClip * rendered_clip_ = nullptr;
  // Loop region that plays past the end of a clip that does not repeat, or
  // nullopt when those positions are silent
  std::optional<WaveformLoopRegion> loop_wrap_region_;

  // Precomputed per-pixel frame mapping (size = canvas_width + 1)
  std::vector<int64_t> pixel_frames_;

  // Cached peak data
  std::vector<std::vector<WaveformPeak>> peaks_;
  int                                    num_channels_ = 0;

  // Change detection
  uint64_t prev_generation_ = 0;
  float    prev_width_ = 0.0f;
  float    prev_height_ = 0.0f;
  double   prev_reference_width_ = 0;
  double   prev_reference_x_ = 0;
};

} // namespace zrythm::frontends::gui::qquick
