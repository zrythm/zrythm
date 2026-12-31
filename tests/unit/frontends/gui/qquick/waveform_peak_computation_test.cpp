// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <thread>
#include <vector>

#include "dsp/audio_block_store.h"
#include "dsp/content_time_warp.h"
#include "dsp/file_audio_source.h"
#include "dsp/position.h"
#include "dsp/rendered_clip.h"
#include "dsp/rendered_clip_reader.h"
#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/tick_types.h"
#include "dsp/timebase.h"
#include "frontends/gui/qquick/audio_clip_waveform_canvas_item.h"
#include "frontends/gui/qquick/waveform_canvas_renderer.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/audio_source_object.h"
#include "structure/arrangement/clip_renderer.h"
#include "structure/arrangement/timeline_data_provider.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/track_processor.h"
#include "utils/expandable_tick_range.h"
#include "utils/io_utils.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <QCoreApplication>
#include <QSignalSpy>

#include "helpers/deferred_audio_render_worker.h"
#include "helpers/scoped_qcoreapplication.h"

#include <gtest/gtest.h>
#include <juce_audio_basics/juce_audio_basics.h>

namespace zrythm::frontends::gui::qquick
{

namespace
{

/// Creates a mono buffer of @p num_samples filled with @p value.
juce::AudioSampleBuffer
make_mono_buffer (int num_samples, float value = 0.0f)
{
  juce::AudioSampleBuffer buf (1, num_samples);
  for (int i = 0; i < num_samples; ++i)
    buf.setSample (0, i, value);
  return buf;
}

/// Creates a stereo buffer where each channel is filled independently.
juce::AudioSampleBuffer
make_stereo_buffer (int num_samples, float ch0_value, float ch1_value)
{
  juce::AudioSampleBuffer buf (2, num_samples);
  buf.clear ();
  for (int i = 0; i < num_samples; ++i)
    {
      buf.setSample (0, i, ch0_value);
      buf.setSample (1, i, ch1_value);
    }
  return buf;
}

/// Convenience wrapper: computes a linear frame mapping then peaks.
/// Used by tests that don't need non-linear mapping.
std::vector<std::vector<WaveformPeak>>
compute_peaks_linear (
  const juce::AudioSampleBuffer &buf,
  int                            canvas_width,
  qreal                          reference_width,
  qreal                          reference_x)
{
  auto frames = compute_linear_frame_mapping (
    canvas_width, reference_width, reference_x, buf.getNumSamples ());
  return compute_waveform_peaks (buf, frames, canvas_width);
}

/**
 * @brief Creates a rendered clip from @p buffer with an intro of @p
 * intro_frames frames followed by a loop pass of @p loop_frames frames.
 */
std::shared_ptr<dsp::RenderedAudioClip>
make_rendered_clip (
  juce::AudioSampleBuffer buffer,
  int64_t                 intro_frames,
  int64_t                 loop_frames)
{
  auto clip = std::make_shared<dsp::RenderedAudioClip> ();
  clip->samples = std::move (buffer);
  clip->intro_length = units::samples (intro_frames);
  clip->loop_length = units::samples (loop_frames);
  return clip;
}

/**
 * @brief Returns a rendered clip of 1100 samples that does not repeat. Block
 * b of 100 samples holds the value b / 10, so a peak tells which block a
 * pixel shows.
 */
std::shared_ptr<dsp::RenderedAudioClip>
make_block_clip ()
{
  juce::AudioSampleBuffer buf (1, 1100);
  for (const auto i : std::views::iota (0, 1100))
    buf.setSample (0, i, static_cast<float> (i / 100) / 10.0f);
  return make_rendered_clip (std::move (buf), 1100, 0);
}

/**
 * @brief Returns a rendered clip whose first 500 frames are silent and whose
 * last 500 frames hold +1.0. The clip repeats its last 500 frames.
 */
std::shared_ptr<dsp::RenderedAudioClip>
make_repeating_clip ()
{
  juce::AudioSampleBuffer buf (1, 1000);
  buf.clear ();
  for (const auto i : std::views::iota (500, 1000))
    buf.setSample (0, i, 1.0f);
  return make_rendered_clip (std::move (buf), 500, 500);
}

} // namespace

// ===========================================================================
// compute_frame_mapping tests
// ===========================================================================

TEST (FrameMappingTest, LinearMappingIsUniform)
{
  // 100 pixels, reference_width=100, total_frames=1000
  // Each pixel should cover exactly 10 frames
  auto frames = compute_linear_frame_mapping (100, 100, 0, 1000);
  ASSERT_EQ (frames.size (), 101u); // canvas_width + 1
  for (int i = 0; i <= 100; ++i)
    EXPECT_EQ (frames[i], i * 10);
}

TEST (FrameMappingTest, LinearMappingWithReferenceWidth)
{
  // Canvas=200px but reference_width=100 → density is 1000 samples / 100px
  // Pixels 0-99 map to frames 0-999, pixels 100-199 map beyond buffer
  auto frames = compute_linear_frame_mapping (200, 100, 0, 1000);
  ASSERT_EQ (frames.size (), 201u);
  EXPECT_EQ (frames[0], 0);
  EXPECT_EQ (frames[100], 1000); // boundary
  EXPECT_EQ (frames[200], 2000); // beyond buffer
}

TEST (FrameMappingTest, LinearMappingWithReferenceX)
{
  // reference_x=50, reference_width=100
  // Pixel 0 → fraction 50/100 = 0.5 → frame 500
  auto frames = compute_linear_frame_mapping (50, 100, 50, 1000);
  ASSERT_EQ (frames.size (), 51u);
  EXPECT_EQ (frames[0], 500);
  EXPECT_EQ (frames[50], 1000);
}

TEST (FrameMappingTest, NonLinearQuadraticMapping)
{
  // Simulates a tempo ramp: content fraction → frame is quadratic
  // frame(frac) = frac^2 * 1000
  // At frac=0: 0, frac=0.5: 250, frac=1.0: 1000
  auto frames = compute_frame_mapping (100, 100, 0, [] (double f) {
    return static_cast<int64_t> (f * f * 1000);
  });
  ASSERT_EQ (frames.size (), 101u);
  EXPECT_EQ (frames[0], 0);
  EXPECT_EQ (frames[50], 250);
  EXPECT_EQ (frames[100], 1000);

  // Verify the mapping is non-uniform: pixel 0 covers more frames than pixel 99
  const int64_t early_span = frames[1] - frames[0];   // frac 0.00→0.01
  const int64_t late_span = frames[100] - frames[99]; // frac 0.99→1.00
  EXPECT_GT (late_span, early_span);
}

TEST (FrameMappingTest, NonLinearMappingMatchesConverter)
{
  // Verify that each frame matches the converter function exactly
  const auto converter = [] (double f) {
    return static_cast<int64_t> (std::pow (f, 1.5) * 5000);
  };
  auto frames = compute_frame_mapping (50, 50, 0, converter);
  ASSERT_EQ (frames.size (), 51u);
  for (int i = 0; i <= 50; ++i)
    {
      const double frac = static_cast<double> (i) / 50.0;
      EXPECT_EQ (frames[i], converter (frac));
    }
}

TEST (FrameMappingTest, ZeroCanvasWidthReturnsEmpty)
{
  auto frames = compute_linear_frame_mapping (0, 100, 0, 1000);
  EXPECT_TRUE (frames.empty ());
}

TEST (FrameMappingTest, ReferenceWidthFallbackToCanvasWidth)
{
  // reference_width=0 → should fall back to canvas_width
  auto frames = compute_linear_frame_mapping (10, 0, 0, 100);
  ASSERT_EQ (frames.size (), 11u);
  EXPECT_EQ (frames[0], 0);
  EXPECT_EQ (frames[10], 100);
}

// ===========================================================================
// compute_waveform_peaks tests (using linear frame mapping)
// ===========================================================================

TEST (WaveformPeakComputationTest, BasicMonoBuffer)
{
  juce::AudioSampleBuffer buf (1, 1000);
  for (int i = 0; i < 500; ++i)
    buf.setSample (0, i, 1.0f);
  for (int i = 500; i < 1000; ++i)
    buf.setSample (0, i, -1.0f);

  auto peaks = compute_peaks_linear (buf, 100, 100, 0);

  ASSERT_EQ (peaks.size (), 1u);
  ASSERT_EQ (peaks[0].size (), 100u);

  EXPECT_FLOAT_EQ (peaks[0][0].min, 1.0f);
  EXPECT_FLOAT_EQ (peaks[0][0].max, 1.0f);
  EXPECT_FLOAT_EQ (peaks[0][49].min, 1.0f);
  EXPECT_FLOAT_EQ (peaks[0][49].max, 1.0f);

  EXPECT_FLOAT_EQ (peaks[0][50].min, 0.0f);
  EXPECT_FLOAT_EQ (peaks[0][50].max, 0.0f);
  EXPECT_FLOAT_EQ (peaks[0][99].min, 0.0f);
  EXPECT_FLOAT_EQ (peaks[0][99].max, 0.0f);
}

TEST (WaveformPeakComputationTest, BasicStereoBuffer)
{
  auto buf = make_stereo_buffer (100, 0.5f, -0.5f);
  auto peaks = compute_peaks_linear (buf, 10, 10, 0);

  ASSERT_EQ (peaks.size (), 2u);
  EXPECT_FLOAT_EQ (peaks[0][0].min, 0.75f);
  EXPECT_FLOAT_EQ (peaks[0][0].max, 0.75f);
  EXPECT_FLOAT_EQ (peaks[1][0].min, 0.25f);
  EXPECT_FLOAT_EQ (peaks[1][0].max, 0.25f);
}

TEST (WaveformPeakComputationTest, PeakRangeSpansPositiveAndNegative)
{
  juce::AudioSampleBuffer buf2 (1, 10);
  for (int i = 0; i < 5; ++i)
    buf2.setSample (0, i, 1.0f);
  for (int i = 5; i < 10; ++i)
    buf2.setSample (0, i, -1.0f);

  auto peaks = compute_peaks_linear (buf2, 1, 1, 0);
  ASSERT_EQ (peaks[0].size (), 1u);
  EXPECT_FLOAT_EQ (peaks[0][0].min, 0.0f);
  EXPECT_FLOAT_EQ (peaks[0][0].max, 1.0f);
}

TEST (WaveformPeakComputationTest, NoLoopCanvasWiderThanReference)
{
  auto buf = make_mono_buffer (1000, 1.0f);
  auto peaks = compute_peaks_linear (buf, 200, 100, 0);

  ASSERT_EQ (peaks[0].size (), 200u);
  EXPECT_FLOAT_EQ (peaks[0][50].min, 1.0f);
  EXPECT_FLOAT_EQ (peaks[0][50].max, 1.0f);
  EXPECT_FLOAT_EQ (peaks[0][100].min, 0.5f);
  EXPECT_FLOAT_EQ (peaks[0][100].max, 0.5f);
  EXPECT_FLOAT_EQ (peaks[0][199].min, 0.5f);
  EXPECT_FLOAT_EQ (peaks[0][199].max, 0.5f);
}

TEST (WaveformPeakComputationTest, RenderedClipRepeatsItsLoopPass)
{
  const auto clip = make_repeating_clip ();

  // 1500 samples cover the first pass and two loop passes.
  auto frames = compute_linear_frame_mapping (150, 150, 0, 1500);
  auto peaks = compute_rendered_clip_peaks (*clip, frames, 150);

  ASSERT_EQ (peaks.size (), 1u);
  ASSERT_EQ (peaks[0].size (), 150u);
  // The first pass is silent.
  EXPECT_FLOAT_EQ (peaks[0][10].min, 0.5f);
  EXPECT_FLOAT_EQ (peaks[0][10].max, 0.5f);
  // The loop pass and the repeated pass show the loop audio.
  EXPECT_FLOAT_EQ (peaks[0][60].min, 1.0f);
  EXPECT_FLOAT_EQ (peaks[0][60].max, 1.0f);
  EXPECT_FLOAT_EQ (peaks[0][120].min, 1.0f);
  EXPECT_FLOAT_EQ (peaks[0][120].max, 1.0f);
}

TEST (WaveformPeakComputationTest, PixelsPastANonRepeatingClipAreSilent)
{
  auto       buf = make_mono_buffer (1000, 1.0f);
  const auto clip = make_rendered_clip (std::move (buf), 1000, 0);

  // Pixels span 2000 samples, twice the length of the clip.
  auto frames = compute_linear_frame_mapping (20, 20, 0, 2000);
  auto peaks = compute_rendered_clip_peaks (*clip, frames, 20);
  ASSERT_EQ (peaks.size (), 1u);
  EXPECT_FLOAT_EQ (peaks[0][5].max, 1.0f);
  EXPECT_FLOAT_EQ (peaks[0][15].min, 0.5f);
  EXPECT_FLOAT_EQ (peaks[0][15].max, 0.5f);
}

TEST (WaveformPeakComputationTest, LoopRegionRepeatsPastANonRepeatingClip)
{
  const auto clip = make_block_clip ();
  // The loop pass of the clip starts at sample 600 and plays [200, 600).
  const WaveformLoopRegion loop_region{
    .start = units::samples (200), .end = units::samples (600)
  };

  // 16 pixels of 100 samples: 11 lie inside the clip and 5 past its end.
  auto frames = compute_linear_frame_mapping (16, 16, 0, 1600);
  auto peaks = compute_rendered_clip_peaks (*clip, frames, 16, loop_region);

  ASSERT_EQ (peaks.size (), 1u);
  ASSERT_EQ (peaks[0].size (), 16u);
  // Pixels inside the clip show the clip.
  EXPECT_FLOAT_EQ (peaks[0][5].max, 0.75f);
  EXPECT_FLOAT_EQ (peaks[0][10].max, 1.0f);
  // The loop passes start at 600 and are 400 samples long. Position 1100
  // lies 500 samples into them and plays sample 300 (block 3). Position
  // 1200 plays sample 400, 1300 plays sample 500, 1400 plays sample 200 and
  // 1500 plays sample 300 again.
  EXPECT_FLOAT_EQ (peaks[0][11].max, 0.65f);
  EXPECT_FLOAT_EQ (peaks[0][12].max, 0.70f);
  EXPECT_FLOAT_EQ (peaks[0][13].max, 0.75f);
  EXPECT_FLOAT_EQ (peaks[0][14].max, 0.60f);
  EXPECT_FLOAT_EQ (peaks[0][15].max, 0.65f);
}

TEST (WaveformPeakComputationTest, LoopRegionJoinsThePartsOfAPixelAcrossALoopEnd)
{
  const auto               clip = make_block_clip ();
  const WaveformLoopRegion loop_region{
    .start = units::samples (200), .end = units::samples (600)
  };

  // The pixel covers [1350, 1450). Its first 50 samples play samples 550 to
  // 600 of the loop and its last 50 samples play samples 200 to 250.
  const std::vector<int64_t> frames{ 1350, 1450 };
  auto peaks = compute_rendered_clip_peaks (*clip, frames, 1, loop_region);

  ASSERT_EQ (peaks.size (), 1u);
  ASSERT_EQ (peaks[0].size (), 1u);
  EXPECT_FLOAT_EQ (peaks[0][0].min, 0.60f);
  EXPECT_FLOAT_EQ (peaks[0][0].max, 0.75f);
}

TEST (WaveformPeakComputationTest, LoopRegionLeavesAClipThatRepeatsUnchanged)
{
  const auto clip = make_repeating_clip ();
  // A region over the silent first pass would show silence past the end of
  // the clip.
  const WaveformLoopRegion loop_region{
    .start = units::samples (0), .end = units::samples (100)
  };

  auto frames = compute_linear_frame_mapping (150, 150, 0, 1500);
  auto peaks = compute_rendered_clip_peaks (*clip, frames, 150, loop_region);

  ASSERT_EQ (peaks.size (), 1u);
  ASSERT_EQ (peaks[0].size (), 150u);
  EXPECT_FLOAT_EQ (peaks[0][120].min, 1.0f);
  EXPECT_FLOAT_EQ (peaks[0][120].max, 1.0f);
}

TEST (WaveformPeakComputationTest, EmptyLoopRegionReturnsNoPeaks)
{
  const auto               clip = make_block_clip ();
  const WaveformLoopRegion loop_region{
    .start = units::samples (600), .end = units::samples (600)
  };
  auto frames = compute_linear_frame_mapping (16, 16, 0, 1600);

  EXPECT_TRUE (
    compute_rendered_clip_peaks (*clip, frames, 16, loop_region).empty ());
}

// The gains of the fades scale the peaks of the clip.
TEST (WaveformPeakComputationTest, FadesScaleThePeaksOfTheClip)
{
  const auto clip = make_block_clip ();
  // A linear fade-in over the first 500 samples and a linear fade-out over
  // the last 500 samples.
  const std::array<dsp::AudioFade, 2> fades{
    dsp::AudioFade{
                   .start = units::samples (0),
                   .end = units::samples (500),
                   .curve = dsp::CurveOptions{},
                   .start_higher = false,
                   },
    dsp::AudioFade{
                   .start = units::samples (600),
                   .end = units::samples (1100),
                   .curve = dsp::CurveOptions{},
                   .start_higher = true,
                   },
  };

  // 11 pixels of 100 samples.
  const auto frames = compute_linear_frame_mapping (11, 11, 0, 1100);
  const auto peaks =
    compute_rendered_clip_peaks (*clip, frames, 11, std::nullopt, fades);

  ASSERT_EQ (peaks.size (), 1u);
  ASSERT_EQ (peaks[0].size (), 11u);
  // A linear ramp over n samples has gain i / (n - 1) at its sample i.
  const auto faded_peak = [] (float value, float gain) {
    return (value * gain + 1.f) * 0.5f;
  };
  // The first sample of the fade-in has gain 0.
  EXPECT_FLOAT_EQ (peaks[0][0].min, 0.5f);
  EXPECT_FLOAT_EQ (peaks[0][0].max, 0.5f);
  // Pixel 1 covers samples 100 to 199 of block 1, which holds 0.1.
  EXPECT_NEAR (peaks[0][1].min, faded_peak (0.1f, 100.f / 499.f), 1e-6f);
  EXPECT_NEAR (peaks[0][1].max, faded_peak (0.1f, 199.f / 499.f), 1e-6f);
  // Pixel 4 covers samples 400 to 499 of block 4, which holds 0.4. The last
  // sample of the fade-in has gain 1.
  EXPECT_NEAR (peaks[0][4].min, faded_peak (0.4f, 400.f / 499.f), 1e-6f);
  EXPECT_FLOAT_EQ (peaks[0][4].max, faded_peak (0.4f, 1.f));
  // Between the fades the clip plays at full gain.
  EXPECT_FLOAT_EQ (peaks[0][5].min, 0.75f);
  EXPECT_FLOAT_EQ (peaks[0][5].max, 0.75f);
  // Pixel 6 covers samples 600 to 699 of block 6, which holds 0.6. The first
  // sample of the fade-out has gain 1 and the gain falls from there.
  EXPECT_FLOAT_EQ (peaks[0][6].max, faded_peak (0.6f, 1.f));
  EXPECT_NEAR (peaks[0][6].min, faded_peak (0.6f, 1.f - 99.f / 499.f), 1e-6f);
  // Pixel 10 covers samples 1000 to 1099 of block 10, which holds 1.0. The
  // last sample of the fade-out has gain 0.
  EXPECT_NEAR (peaks[0][10].max, faded_peak (1.f, 1.f - 400.f / 499.f), 1e-6f);
  EXPECT_FLOAT_EQ (peaks[0][10].min, 0.5f);
}

// The gains of fades that cover one sample multiply.
TEST (WaveformPeakComputationTest, OverlappingFadesMultiplyTheirGains)
{
  const auto clip = make_block_clip ();
  // Two linear fade-ins over the first 500 samples.
  const std::array<dsp::AudioFade, 2> fades{
    dsp::AudioFade{
                   .start = units::samples (0),
                   .end = units::samples (500),
                   .curve = dsp::CurveOptions{},
                   .start_higher = false,
                   },
    dsp::AudioFade{
                   .start = units::samples (0),
                   .end = units::samples (500),
                   .curve = dsp::CurveOptions{},
                   .start_higher = false,
                   },
  };

  // One pixel over samples 100 to 199 of block 1, which holds 0.1.
  const std::vector<int64_t> frames{ 100, 200 };
  const auto                 peaks =
    compute_rendered_clip_peaks (*clip, frames, 1, std::nullopt, fades);

  ASSERT_EQ (peaks.size (), 1u);
  ASSERT_EQ (peaks[0].size (), 1u);
  const auto gain = [] (float position) { return position / 499.f; };
  EXPECT_NEAR (
    peaks[0][0].min, (0.1f * gain (100.f) * gain (100.f) + 1.f) * 0.5f, 1e-6f);
  EXPECT_NEAR (
    peaks[0][0].max, (0.1f * gain (199.f) * gain (199.f) + 1.f) * 0.5f, 1e-6f);
}

// The loop pass that a loop region shows past the end of the clip plays
// without fades.
TEST (WaveformPeakComputationTest, LoopRegionPastTheClipPlaysWithoutFades)
{
  const auto               clip = make_block_clip ();
  const WaveformLoopRegion loop_region{
    .start = units::samples (200), .end = units::samples (600)
  };
  // A linear fade-out over the last 500 samples of the clip.
  const std::array<dsp::AudioFade, 1> fades{
    dsp::AudioFade{
                   .start = units::samples (600),
                   .end = units::samples (1100),
                   .curve = dsp::CurveOptions{},
                   .start_higher = true,
                   },
  };

  // 16 pixels of 100 samples: 11 lie inside the clip and 5 past its end.
  const auto frames = compute_linear_frame_mapping (16, 16, 0, 1600);
  const auto peaks =
    compute_rendered_clip_peaks (*clip, frames, 16, loop_region, fades);

  ASSERT_EQ (peaks.size (), 1u);
  ASSERT_EQ (peaks[0].size (), 16u);
  // The last pixel of the clip ends with its fade-out.
  EXPECT_FLOAT_EQ (peaks[0][10].min, 0.5f);
  // Pixel 11 lies past the end of the clip and plays sample 300 (block 3).
  EXPECT_FLOAT_EQ (peaks[0][11].min, 0.65f);
  EXPECT_FLOAT_EQ (peaks[0][11].max, 0.65f);
}

TEST (WaveformPeakComputationTest, EmptyBufferReturnsEmpty)
{
  juce::AudioSampleBuffer buf (1, 0);
  auto                    peaks = compute_peaks_linear (buf, 100, 100, 0);
  EXPECT_TRUE (peaks.empty ());
}

TEST (WaveformPeakComputationTest, ZeroCanvasWidthReturnsEmpty)
{
  auto buf = make_mono_buffer (100, 1.0f);
  auto peaks = compute_peaks_linear (buf, 0, 100, 0);
  EXPECT_TRUE (peaks.empty ());
}

TEST (WaveformPeakComputationTest, ZeroChannelsReturnsEmpty)
{
  juce::AudioSampleBuffer buf (0, 100);
  auto                    peaks = compute_peaks_linear (buf, 100, 100, 0);
  EXPECT_TRUE (peaks.empty ());
}

TEST (WaveformPeakComputationTest, SingleSampleBuffer)
{
  juce::AudioSampleBuffer buf (1, 1);
  buf.setSample (0, 0, 0.7f);

  auto peaks = compute_peaks_linear (buf, 10, 10, 0);
  ASSERT_EQ (peaks[0].size (), 10u);
  EXPECT_FLOAT_EQ (peaks[0][0].min, 0.85f);
  EXPECT_FLOAT_EQ (peaks[0][0].max, 0.85f);
}

TEST (WaveformPeakComputationTest, ReferenceXOffsetShiftsContent)
{
  auto buf = make_mono_buffer (1000, 0.0f);
  buf.setSample (0, 500, 1.0f);

  auto peaks = compute_peaks_linear (buf, 50, 100, 50);
  ASSERT_EQ (peaks[0].size (), 50u);
  EXPECT_FLOAT_EQ (peaks[0][0].max, 1.0f);
}

// ===========================================================================
// Non-linear frame mapping with peaks (simulated tempo ramp)
// ===========================================================================

TEST (WaveformPeakComputationTest, NonLinearMappingPlacesPeakAtCorrectPixel)
{
  // Buffer: 1000 samples, all silence except sample 250 = +1.0
  auto buf = make_mono_buffer (1000, 0.0f);
  buf.setSample (0, 250, 1.0f);

  // Quadratic mapping: frame = frac^2 * 1000
  // frac=0.5 → frame=250. So pixel 50 (of 100) should show the impulse.
  auto frames = compute_frame_mapping (100, 100, 0, [] (double f) {
    return static_cast<int64_t> (f * f * 1000);
  });
  auto peaks = compute_waveform_peaks (buf, frames, 100);

  ASSERT_EQ (peaks[0].size (), 100u);

  // With quadratic mapping, the impulse at frame 250 should appear at pixel 50,
  // NOT at pixel 25 (which is where linear mapping would put 250/1000*100).
  EXPECT_FLOAT_EQ (peaks[0][50].max, 1.0f);

  // With linear mapping, frame 250 = pixel 25 — verify it's NOT at pixel 50.
  auto linear_peaks = compute_peaks_linear (buf, 100, 100, 0);
  EXPECT_FLOAT_EQ (linear_peaks[0][25].max, 1.0f);
  // Pixel 50 is silence (amplitude 0.0 → normalized 0.5)
  EXPECT_FLOAT_EQ (linear_peaks[0][50].max, 0.5f);
}

// ===========================================================================
// compute_timeline_frame_mapping tests
// ===========================================================================

namespace
{

constexpr auto kTestSampleRate = units::sample_rate (44100.0);

} // namespace

TEST (TimelineFrameMappingTest, ConstantTempoMatchesLinear)
{
  dsp::TempoMap tempo_map (kTestSampleRate);

  const dsp::TimelineTick clip_start_tick{ units::ticks (0.0) };
  const double            timeline_tick_duration = 1920.0;

  const auto tl_frames = compute_timeline_frame_mapping (
    100, 100, 0, tempo_map, clip_start_tick, timeline_tick_duration);

  const int64_t total_samples =
    tempo_map
      .tick_to_samples_rounded (
        dsp::TimelineTick{ units::ticks (timeline_tick_duration) })
      .in (units::samples);
  const auto lin_frames =
    compute_linear_frame_mapping (100, 100, 0, total_samples);

  ASSERT_EQ (tl_frames.size (), lin_frames.size ());
  ASSERT_EQ (tl_frames.size (), 101u);
  for (size_t i = 0; i < tl_frames.size (); ++i)
    {
      EXPECT_NEAR (tl_frames[i], lin_frames[i], 1) << "Mismatch at pixel " << i;
    }
}

TEST (TimelineFrameMappingTest, TempoChangeProducesNonLinearMapping)
{
  // 120 BPM for first 1920 ticks, 60 BPM thereafter
  dsp::TempoMap tempo_map (kTestSampleRate);
  tempo_map.add_tempo_event (
    units::ticks (1920), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

  const dsp::TimelineTick clip_start_tick{ units::ticks (0.0) };
  const double            timeline_tick_duration = 3840.0;

  // At 120 BPM: 1920 ticks = 44100 samples
  // At 60 BPM: 1920 ticks = 88200 samples
  // Total: 132300 samples
  const int64_t midpoint_sample = 44100;
  const int64_t total_samples = 132300;

  const auto frames = compute_timeline_frame_mapping (
    100, 100, 0, tempo_map, clip_start_tick, timeline_tick_duration);

  ASSERT_EQ (frames.size (), 101u);

  // At fraction 0 (clip start): frame 0
  EXPECT_EQ (frames[0], 0);

  // At fraction 0.5 (tick 1920 — tempo change boundary):
  // Non-linear: tick_to_samples(1920) = 44100
  // Linear would give: 0.5 * 132300 = 66150
  EXPECT_EQ (frames[50], midpoint_sample);
  EXPECT_NE (frames[50], total_samples / 2);

  // At fraction 1.0 (tick 3840): total samples
  EXPECT_EQ (frames[100], total_samples);

  // Non-uniformity: first-half pixels cover fewer samples than second-half
  // First quarter (120 BPM): 22050 samples across 25 pixels
  // Third quarter (60 BPM): 44100 samples across 25 pixels
  const int64_t first_quarter_span = frames[25] - frames[0];
  const int64_t third_quarter_span = frames[75] - frames[50];
  EXPECT_GT (third_quarter_span, first_quarter_span);
}

TEST (TimelineFrameMappingTest, NonZeroStartTickMatchesRelativeOffset)
{
  // Clip starts at tick 3840 (in the 60 BPM region of the previous test's map)
  dsp::TempoMap tempo_map (kTestSampleRate);
  tempo_map.add_tempo_event (
    units::ticks (1920), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

  const dsp::TimelineTick clip_start_tick{ units::ticks (3840.0) };
  const double            timeline_tick_duration = 1920.0;

  const auto frames = compute_timeline_frame_mapping (
    50, 50, 0, tempo_map, clip_start_tick, timeline_tick_duration);

  ASSERT_EQ (frames.size (), 51u);

  // All 1920 ticks at 60 BPM: 88200 samples total
  const auto clip_start_sample =
    tempo_map.tick_to_samples_rounded (clip_start_tick);
  const auto clip_end_sample = tempo_map.tick_to_samples_rounded (
    dsp::TimelineTick{ units::ticks (3840.0 + 1920.0) });
  const int64_t expected_total =
    (clip_end_sample - clip_start_sample).in (units::samples);

  EXPECT_EQ (frames[0], 0);
  EXPECT_EQ (frames[50], expected_total);
}

TEST (TimelineFrameMappingTest, RespectsReferenceX)
{
  dsp::TempoMap tempo_map (kTestSampleRate);
  tempo_map.add_tempo_event (
    units::ticks (1920), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

  const dsp::TimelineTick clip_start_tick{ units::ticks (0.0) };
  const double            timeline_tick_duration = 3840.0;

  // reference_x = 50, reference_width = 100
  // Pixel 0 → fraction 50/100 = 0.5 → tick 1920 → sample 44100
  const auto frames = compute_timeline_frame_mapping (
    50, 100, 50, tempo_map, clip_start_tick, timeline_tick_duration);

  ASSERT_EQ (frames.size (), 51u);
  EXPECT_EQ (frames[0], 44100);
}

// ===========================================================================
// compute_source_frame_mapping tests
// ===========================================================================

TEST (SourceFrameMappingTest, IdentityWarpMatchesLinear)
{
  dsp::TempoMap         tempo_map (kTestSampleRate);
  dsp::TempoMapWrapper  wrapper (tempo_map);
  dsp::TimelinePosition pos;
  dsp::ContentPosition  len;
  len.setTicks (3840.0);
  dsp::ContentTimeWarp warp (wrapper, &pos, &len);
  warp.configure_as_project (units::bpm (120.0));

  const auto frames = compute_source_frame_mapping (
    100, 100, 0, warp, dsp::ContentTick{ units::ticks (3840.0) },
    dsp::TimelineTick{ units::ticks (3840.0) }, 88200);

  ASSERT_EQ (frames.size (), 101u);
  EXPECT_EQ (frames[0], 0);
  EXPECT_EQ (frames[50], 44100);
  EXPECT_EQ (frames[100], 88200);
}

TEST (SourceFrameMappingTest, SourceWarpWithTempoChangeAlignsMidpoint)
{
  // 120 BPM for 1920 ticks (1.0 s), 60 BPM thereafter.
  // Source is 2.0 s @ 120 BPM = 3840 content ticks = 88200 frames.
  // In Source (Absolute) mode: first 1.0 s = 1920 timeline ticks,
  // second 1.0 s = 960 timeline ticks, total timeline span = 2880 ticks.
  dsp::TempoMap tempo_map (kTestSampleRate);
  tempo_map.add_tempo_event (
    units::ticks (1920), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);
  dsp::TempoMapWrapper  wrapper (tempo_map);
  dsp::TimelinePosition pos;
  dsp::ContentPosition  len;
  len.setTicks (3840.0);
  dsp::ContentTimeWarp warp (wrapper, &pos, &len);
  warp.configure_as_source (units::bpm (120.0));

  const dsp::ContentTick  source_content{ units::ticks (3840.0) };
  const dsp::TimelineTick source_timeline =
    warp.contentToTimelineTicksRelative (source_content);
  ASSERT_NEAR (source_timeline.asDouble (), 2880.0, 1.0);

  // 300 px wide: pixel 200 sits at 2/3 of 2880 = 1920 timeline ticks = 1.0 s
  // = exact midpoint frame 44100.
  const auto frames = compute_source_frame_mapping (
    300, 300, 0, warp, source_content, source_timeline, 88200);

  ASSERT_EQ (frames.size (), 301u);
  EXPECT_EQ (frames[0], 0);
  EXPECT_NEAR (frames[200], 44100, 1);
  EXPECT_NEAR (frames[300], 88200, 1);
}

TEST (SourceFrameMappingTest, NonZeroClipStartAcrossTempoChangeAndReferenceX)
{
  // 120 BPM up to tick 3840, 60 BPM thereafter.
  // Clip sits at tick 1920 (1920 ticks = 1.0 s before the tempo drop).
  // 2.0 s @ 120 BPM = 3840 content ticks = 88200 frames -> 2880 timeline ticks.
  dsp::TempoMap tempo_map (kTestSampleRate);
  tempo_map.add_tempo_event (
    units::ticks (3840), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);
  dsp::TempoMapWrapper  wrapper (tempo_map);
  dsp::TimelinePosition pos;
  pos.setTicks (1920.0);
  dsp::ContentPosition len;
  len.setTicks (3840.0);
  dsp::ContentTimeWarp warp (wrapper, &pos, &len);
  warp.configure_as_source (units::bpm (120.0));

  const dsp::ContentTick  source_content{ units::ticks (3840.0) };
  const dsp::TimelineTick source_timeline =
    warp.contentToTimelineTicksRelative (source_content);
  ASSERT_NEAR (source_timeline.asDouble (), 2880.0, 1.0);

  // With reference_x = 200 on reference_width = 300, pixel 0 lands at the
  // tempo boundary (1920 relative timeline ticks = 1.0 s = frame 44100) and
  // pixel 100 lands at the end of the source (frame 88200).
  const auto frames = compute_source_frame_mapping (
    100, 300, 200, warp, source_content, source_timeline, 88200);
  ASSERT_EQ (frames.size (), 101u);
  EXPECT_NEAR (frames[0], 44100, 1);
  EXPECT_NEAR (frames[100], 88200, 1);
}

TEST (SourceFrameMappingTest, NegativeFractionReturnsMinusOne)
{
  dsp::TempoMap         tempo_map (kTestSampleRate);
  dsp::TempoMapWrapper  wrapper (tempo_map);
  dsp::TimelinePosition pos;
  dsp::ContentPosition  len;
  len.setTicks (1920.0);
  dsp::ContentTimeWarp warp (wrapper, &pos, &len);
  warp.configure_as_source (units::bpm (120.0));

  const auto frames = compute_source_frame_mapping (
    50, 100, -10, warp, dsp::ContentTick{ units::ticks (1920.0) },
    dsp::TimelineTick{ units::ticks (1920.0) }, 44100);

  ASSERT_EQ (frames.size (), 51u);
  EXPECT_EQ (frames[0], -1);
  EXPECT_EQ (frames[9], -1);
  EXPECT_EQ (frames[10], 0);
  EXPECT_GT (frames[50], 0);
}

TEST (SourceFrameMappingTest, ZeroWidthOrZeroSourceReturnsSafeDefaults)
{
  dsp::TempoMap         tempo_map (kTestSampleRate);
  dsp::TempoMapWrapper  wrapper (tempo_map);
  dsp::TimelinePosition pos;
  dsp::ContentPosition  len;
  dsp::ContentTimeWarp  warp (wrapper, &pos, &len);

  EXPECT_TRUE (
    compute_source_frame_mapping (
      0, 100, 0, warp, dsp::ContentTick{ units::ticks (1920.0) },
      dsp::TimelineTick{ units::ticks (1920.0) }, 44100)
      .empty ());

  const auto zero_frames = compute_source_frame_mapping (
    10, 10, 0, warp, dsp::ContentTick{ units::ticks (1920.0) },
    dsp::TimelineTick{ units::ticks (1920.0) }, 0);
  ASSERT_EQ (zero_frames.size (), 11u);
  for (const auto f : zero_frames)
    EXPECT_EQ (f, 0);
}

// ===========================================================================
// AudioClipWaveformCanvasItem UnwoundContent mode tests
// ===========================================================================

class AudioClipWaveformCanvasItemTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    app_ = std::make_unique<test_helpers::ScopedQCoreApplication> ();
    tempo_map_ = std::make_unique<dsp::TempoMap> (kTestSampleRate);
    tempo_map_wrapper_ = std::make_unique<dsp::TempoMapWrapper> (*tempo_map_);
  }

  /// Creates an AudioClip backed by a linear ramp [0.0, 1.0) of @p num_frames
  /// samples at @p source_bpm.
  std::unique_ptr<structure::arrangement::AudioClip> make_ramp_clip (
    units::bpm_t source_bpm = units::bpm (120.0),
    int          num_frames = 44100)
  {
    utils::audio::AudioBuffer buf (2, num_frames);
    for (int i = 0; i < num_frames; ++i)
      {
        const float sample =
          static_cast<float> (i) / static_cast<float> (num_frames);
        buf.setSample (0, i, sample);
        buf.setSample (1, i, sample);
      }

    auto source_ref = utils::create_object<dsp::FileAudioSource> (
      registry_, buf, utils::audio::BitDepth::BIT_DEPTH_32,
      units::sample_rate (44100), source_bpm, u8"ramp");
    auto source_obj_ref =
      utils::create_object<structure::arrangement::AudioSourceObject> (
        registry_, *tempo_map_wrapper_, registry_, source_ref);

    auto clip = std::make_unique<structure::arrangement::AudioClip> (
      *tempo_map_wrapper_, registry_);
    clip->set_source (source_obj_ref);
    return clip;
  }

  std::unique_ptr<test_helpers::ScopedQCoreApplication> app_;
  std::unique_ptr<dsp::TempoMap>                        tempo_map_;
  std::unique_ptr<dsp::TempoMapWrapper>                 tempo_map_wrapper_;
  utils::ObjectRegistry                                 registry_;
};

TEST_F (
  AudioClipWaveformCanvasItemTest,
  UnwoundContentShowsFullUnshiftedUnloopedSource)
{
  auto clip = make_ramp_clip ();
  // Source is 1.0 s @ 120 BPM = 1920 ticks = 44100 frames.
  // Shift clip start to half a beat (480 ticks), end the loop at one beat
  // (960 ticks), extend the clip to 4 beats (3840 ticks = looped), and halve
  // clip gain.
  clip->setTrackBounds (false);
  clip->clipStartPosition ()->setTicks (480.0);
  clip->loopStartPosition ()->setTicks (0.0);
  clip->loopEndPosition ()->setTicks (960.0);
  clip->setLengthTicks (3840.0);
  clip->setGain (0.5f);
  ASSERT_TRUE (clip->looped ());

  AudioClipWaveformCanvasItem canvas;
  canvas.setDisplayMode (
    AudioClipWaveformCanvasItem::DisplayMode::UnwoundContent);
  canvas.setAudioClip (clip.get ());

  EXPECT_EQ (canvas.renderedClip (), nullptr);
  ASSERT_NE (canvas.audioBuffer (), nullptr);
  EXPECT_EQ (canvas.audioBuffer ()->getNumSamples (), 44100);

  // Frame 0 holds unshifted, unscaled source frame 0.
  EXPECT_FLOAT_EQ (canvas.audioBuffer ()->getSample (0, 0), 0.0f);
  // Frame 33075 (3/4 of source, past loopEnd at 960 ticks = 22050 frames) is
  // still the unlooped source ramp value.
  EXPECT_NEAR (canvas.audioBuffer ()->getSample (0, 33075), 0.75f, 1e-4f);

  // Switching to RenderedClip mode shows the looped, clipStart-shifted buffer.
  const auto gen_before = canvas.bufferGeneration ();
  QSignalSpy mode_spy (
    &canvas, &AudioClipWaveformCanvasItem::displayModeChanged);
  canvas.setDisplayMode (AudioClipWaveformCanvasItem::DisplayMode::RenderedClip);
  EXPECT_EQ (mode_spy.size (), 1);
  EXPECT_GT (canvas.bufferGeneration (), gen_before);
  ASSERT_NE (canvas.renderedClip (), nullptr);
  EXPECT_TRUE (canvas.renderedClip ()->repeats ());
  EXPECT_EQ (canvas.audioBuffer (), &canvas.renderedClip ()->samples);
  ASSERT_NE (canvas.audioBuffer (), nullptr);
  EXPECT_EQ (canvas.audioBuffer ()->getNumSamples (), 33075);
  EXPECT_EQ (canvas.renderedClip ()->intro_length, units::samples (11025));
  EXPECT_EQ (canvas.renderedClip ()->loop_length, units::samples (22050));
  // At sample 500, the rendered clip reads from clipStart (11025) + 500 =
  // 11525, scaled by gain 0.5.
  EXPECT_NEAR (
    canvas.audioBuffer ()->getSample (0, 500), (11525.0f / 44100.0f) * 0.5f,
    1e-3f);
}

TEST_F (
  AudioClipWaveformCanvasItemTest,
  LoopPreviewRegionCoversTheLoopOfAClipThatDoesNotRepeat)
{
  auto clip = make_ramp_clip ();
  // One second at 120 BPM. The loop covers the whole clip.
  clip->setTrackBounds (false);
  clip->setLengthTicks (1920.0);

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_FALSE (canvas.renderedClip ()->repeats ());
  // Without a loop preview, the positions past the clip stay silent.
  EXPECT_EQ (canvas.loopPreviewRegion (), std::nullopt);

  canvas.setLoopPreview (true);
  const auto region = canvas.loopPreviewRegion ();
  ASSERT_TRUE (region.has_value ());
  EXPECT_EQ (region->start, units::samples (0));
  EXPECT_EQ (region->end, units::samples (44100));

  // The unwound content shows no loop.
  canvas.setDisplayMode (
    AudioClipWaveformCanvasItem::DisplayMode::UnwoundContent);
  EXPECT_EQ (canvas.loopPreviewRegion (), std::nullopt);
  canvas.setDisplayMode (AudioClipWaveformCanvasItem::DisplayMode::RenderedClip);
  ASSERT_TRUE (canvas.loopPreviewRegion ().has_value ());

  // A clip that repeats plays its loop pass past its end.
  clip->loopEndPosition ()->setTicks (960.0);
  QCoreApplication::processEvents ();
  ASSERT_TRUE (canvas.renderedClip ()->repeats ());
  EXPECT_EQ (canvas.loopPreviewRegion (), std::nullopt);
}

TEST_F (
  AudioClipWaveformCanvasItemTest,
  LoopPreviewRegionLiesAfterTheIntroOfAClipThatDoesNotRepeat)
{
  auto clip = make_ramp_clip ();
  // One second at 120 BPM. The loop covers its second three quarters and
  // ends with the clip.
  clip->setLengthTicks (1920.0);
  clip->set_loop_range (
    dsp::ContentTick{ units::ticks (0.0) },
    dsp::ContentTick{ units::ticks (480.0) },
    dsp::ContentTick{ units::ticks (1920.0) });

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_FALSE (canvas.renderedClip ()->repeats ());
  canvas.setLoopPreview (true);

  const auto region = canvas.loopPreviewRegion ();
  ASSERT_TRUE (region.has_value ());
  EXPECT_EQ (region->start, units::samples (11025));
  EXPECT_EQ (region->end, units::samples (44100));
}

// A clip that grew gets the audio of its new part from its own blocks of the
// audio source. The first block of the source is missing here, so a render
// of the whole clip fails.
TEST_F (
  AudioClipWaveformCanvasItemTest,
  AppendsTheNewPartWhenOnlyTheLengthOfTheClipGrew)
{
  constexpr int64_t block_frames =
    dsp::AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float));
  const int64_t first_length = block_frames + 500;
  const int64_t frames = 2 * block_frames + 1000;
  auto clip = make_ramp_clip (units::bpm (0.0), static_cast<int> (frames));
  clip->setLengthTicks (
    tempo_map_->samples_to_tick (units::samples (first_length)).asDouble ());

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (canvas.renderedClip ()->samples.getNumSamples (), first_length);

  auto &source =
    clip
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  const auto temp_dir = utils::io::make_tmp_dir ();
  auto       store = std::make_shared<dsp::AudioBlockStore> (
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "blocks");
  source.set_store (store);
  source.flush_tail ();
  ASSERT_GE (source.get_spans ().size (), 2u);
  store->delete_block (source.get_spans ().front ().block);

  // The clip grows to the end of its source.
  clip->setLengthTicks (
    tempo_map_->samples_to_tick (units::samples (frames)).asDouble ());
  QCoreApplication::processEvents ();

  // The waveform shows the whole clip.
  ASSERT_NE (canvas.renderedClip (), nullptr);
  EXPECT_EQ (canvas.renderedClip ()->samples.getNumSamples (), frames);
}

// Frames that were appended to the source of a clip are shown by reading
// them, as a recording appends them. The first block of the source is
// missing here, so a render of the whole clip fails.
TEST_F (AudioClipWaveformCanvasItemTest, ShowsTheFramesAppendedToTheSource)
{
  constexpr int64_t block_frames =
    dsp::AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float));
  const int64_t source_frames = block_frames + 500;
  const int64_t appended_frames = 2000;
  // The clip is longer than its source, so its end is silent at first.
  const int64_t clip_frames = 2 * block_frames;
  auto          clip =
    make_ramp_clip (units::bpm (0.0), static_cast<int> (source_frames));
  clip->setLengthTicks (
    tempo_map_->samples_to_tick (units::samples (clip_frames)).asDouble ());

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (canvas.renderedClip ()->samples.getNumSamples (), clip_frames);

  auto &source =
    clip
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  const auto temp_dir = utils::io::make_tmp_dir ();
  auto       store = std::make_shared<dsp::AudioBlockStore> (
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "blocks");
  source.set_store (store);
  source.flush_tail ();
  store->delete_block (source.get_spans ().front ().block);

  utils::audio::AudioBuffer frames (2, static_cast<int> (appended_frames));
  for (const auto i : std::views::iota (0, static_cast<int> (appended_frames)))
    {
      frames.setSample (0, i, 0.25f);
      frames.setSample (1, i, 0.5f);
    }
  source.append_frames (frames);
  QCoreApplication::processEvents ();

  // The waveform keeps its earlier samples and shows the appended frames
  // where the source was silent before.
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (canvas.renderedClip ()->samples.getNumSamples (), clip_frames);
  for (const auto i : { int64_t{ 0 }, int64_t{ 25 }, source_frames - 1 })
    {
      EXPECT_FLOAT_EQ (
        canvas.renderedClip ()->samples.getSample (0, static_cast<int> (i)),
        static_cast<float> (i) / static_cast<float> (source_frames))
        << "Sample " << i;
    }
  const auto appended_at = static_cast<int> (source_frames + 100);
  EXPECT_FLOAT_EQ (
    canvas.renderedClip ()->samples.getSample (0, appended_at), 0.25f);
  EXPECT_FLOAT_EQ (
    canvas.renderedClip ()->samples.getSample (1, appended_at), 0.5f);
  EXPECT_FLOAT_EQ (
    canvas.renderedClip ()->samples.getSample (
      0, static_cast<int> (source_frames + appended_frames)),
    0.0f);
}

// The appends of one event loop pass are shown by one render. A recording
// appends one packet after the other and grows its clip after each packet.
TEST_F (
  AudioClipWaveformCanvasItemTest,
  ShowsTheAppendsOfOneEventLoopPassInOneRender)
{
  // The clip is as long as its source, as the clip of a recording.
  const int64_t source_frames = 44100;
  auto          clip =
    make_ramp_clip (units::bpm (0.0), static_cast<int> (source_frames));
  clip->setLengthTicks (
    tempo_map_->samples_to_tick (units::samples (source_frames)).asDouble ());

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  const auto * render_before = canvas.renderedClip ().get ();
  const auto   generation_before = canvas.bufferGeneration ();

  auto &source =
    clip
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  const auto temp_dir = utils::io::make_tmp_dir ();
  auto       store = std::make_shared<dsp::AudioBlockStore> (
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "blocks");
  source.set_store (store);
  constexpr int64_t packet_frames = 2000;
  const auto        append_a_packet = [&] (float value) {
    utils::audio::AudioBuffer frames (2, static_cast<int> (packet_frames));
    for (const auto i : std::views::iota (0, static_cast<int> (packet_frames)))
      {
        frames.setSample (0, i, value);
        frames.setSample (1, i, value);
      }
    const auto frames_before = source.get_num_frames ();
    source.append_frames (frames);
    ASSERT_EQ (
      source.get_num_frames (), frames_before + units::samples (packet_frames))
      << "The source must hold the packet";
    // The clip grows to the end of the frames of the source.
    clip->setLengthTicks (
      tempo_map_
        ->samples_to_tick (frames_before + units::samples (packet_frames))
        .asDouble ());
  };
  append_a_packet (0.25f);
  append_a_packet (0.5f);

  // The render of the appended frames waits for the event loop.
  EXPECT_EQ (canvas.bufferGeneration (), generation_before);
  EXPECT_EQ (canvas.renderedClip ().get (), render_before);

  QCoreApplication::processEvents ();

  // One render shows both packets.
  EXPECT_EQ (canvas.bufferGeneration (), generation_before + 1);
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (
    canvas.renderedClip ()->samples.getNumSamples (),
    source_frames + 2 * packet_frames);
  for (const auto channel : std::views::iota (0, 2))
    {
      const auto sample = [&] (int64_t frame) {
        return canvas.renderedClip ()->samples.getSample (
          channel, static_cast<int> (frame));
      };
      // The frames of the source before the appends stay as they were.
      EXPECT_FLOAT_EQ (
        sample (source_frames - 1),
        static_cast<float> (source_frames - 1)
          / static_cast<float> (source_frames));
      // Both packets are shown where the source ended before.
      EXPECT_FLOAT_EQ (sample (source_frames + 100), 0.25f);
      EXPECT_FLOAT_EQ (sample (source_frames + packet_frames + 100), 0.5f);
    }
}

// The clip grows and frames are appended to its source in one event loop
// pass, with the growth first. The appended frames lie in the part of the
// earlier render that the growth kept. The first block of the source is
// missing here, so a render of the whole clip fails.
TEST_F (
  AudioClipWaveformCanvasItemTest,
  ShowsAppendedFramesAfterTheClipGrewEarlierInTheSameEventLoopPass)
{
  constexpr int64_t block_frames =
    dsp::AudioBlockStore::kTargetBlockPayloadBytes / (2 * sizeof (float));
  const int64_t source_frames = block_frames + 500;
  const int64_t appended_frames = 2000;
  // The clip is longer than its source, so its end is silent at first.
  const int64_t clip_frames = 2 * block_frames;
  auto          clip =
    make_ramp_clip (units::bpm (0.0), static_cast<int> (source_frames));
  clip->setLengthTicks (
    tempo_map_->samples_to_tick (units::samples (clip_frames)).asDouble ());

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (canvas.renderedClip ()->samples.getNumSamples (), clip_frames);

  auto &source =
    clip
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  const auto temp_dir = utils::io::make_tmp_dir ();
  auto       store = std::make_shared<dsp::AudioBlockStore> (
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "blocks");
  source.set_store (store);
  source.flush_tail ();
  store->delete_block (source.get_spans ().front ().block);

  // The clip grows first, then the frames are appended.
  clip->setLengthTicks (
    tempo_map_->samples_to_tick (units::samples (clip_frames + appended_frames))
      .asDouble ());
  utils::audio::AudioBuffer frames (2, static_cast<int> (appended_frames));
  for (const auto i : std::views::iota (0, static_cast<int> (appended_frames)))
    {
      frames.setSample (0, i, 0.25f);
      frames.setSample (1, i, 0.5f);
    }
  source.append_frames (frames);
  QCoreApplication::processEvents ();

  // The waveform shows the appended frames where the source was silent
  // before.
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (
    canvas.renderedClip ()->samples.getNumSamples (),
    clip_frames + appended_frames);
  const auto appended_at = static_cast<int> (source_frames + 100);
  EXPECT_FLOAT_EQ (
    canvas.renderedClip ()->samples.getSample (0, appended_at), 0.25f);
  EXPECT_FLOAT_EQ (
    canvas.renderedClip ()->samples.getSample (1, appended_at), 0.5f);
}

// The clip grows and frames are appended to its source in one event loop
// pass, with the growth first. The appended frames start at the end of the
// earlier render, which the growth read after the appends.
TEST_F (
  AudioClipWaveformCanvasItemTest,
  ShowsTheAppendsThatStartAtTheEndOfTheEarlierRenderInOneRender)
{
  // The clip is as long as its source, as the clip of a recording.
  const int64_t     source_frames = 44100;
  constexpr int64_t appended_frames = 2000;
  auto              clip =
    make_ramp_clip (units::bpm (0.0), static_cast<int> (source_frames));
  clip->setLengthTicks (
    tempo_map_->samples_to_tick (units::samples (source_frames)).asDouble ());

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (canvas.renderedClip ()->samples.getNumSamples (), source_frames);
  const auto generation_before = canvas.bufferGeneration ();

  auto &source =
    clip
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  const auto temp_dir = utils::io::make_tmp_dir ();
  auto       store = std::make_shared<dsp::AudioBlockStore> (
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "blocks");
  source.set_store (store);

  // The clip grows first, then the frames are appended.
  clip->setLengthTicks (
    tempo_map_
      ->samples_to_tick (units::samples (source_frames + appended_frames))
      .asDouble ());
  utils::audio::AudioBuffer frames (2, static_cast<int> (appended_frames));
  for (const auto i : std::views::iota (0, static_cast<int> (appended_frames)))
    {
      frames.setSample (0, i, 0.25f);
      frames.setSample (1, i, 0.5f);
    }
  source.append_frames (frames);
  QCoreApplication::processEvents ();

  // The render of the growth shows the appended frames.
  EXPECT_EQ (canvas.bufferGeneration (), generation_before + 1);
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (
    canvas.renderedClip ()->samples.getNumSamples (),
    source_frames + appended_frames);
  const auto appended_at = static_cast<int> (source_frames + 100);
  EXPECT_FLOAT_EQ (
    canvas.renderedClip ()->samples.getSample (0, appended_at), 0.25f);
  EXPECT_FLOAT_EQ (
    canvas.renderedClip ()->samples.getSample (1, appended_at), 0.5f);
}

// The clip stops playing its source once and grows in one event loop pass,
// and frames are appended to its source after that. The clip is rendered as
// a whole once.
TEST_F (
  AudioClipWaveformCanvasItemTest,
  RendersTheWholeClipOnceWhenItGrewAndStoppedPlayingItsSourceOnce)
{
  auto clip = make_ramp_clip (units::bpm (120.0), 44100);

  AudioClipWaveformCanvasItem canvas;
  canvas.setTempoMap (tempo_map_wrapper_.get ());
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (canvas.renderedClip ()->samples.getNumSamples (), 44100);
  ASSERT_TRUE (
    structure::arrangement::ClipRenderer::plays_the_source_once (*clip));
  const auto generation_before = canvas.bufferGeneration ();

  auto &source =
    clip
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  const auto temp_dir = utils::io::make_tmp_dir ();
  auto       store = std::make_shared<dsp::AudioBlockStore> (
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "blocks");
  source.set_store (store);

  // The project tempo drops to half the tempo of the source, which stretches
  // the clip to twice its length. Then the frames are appended.
  tempo_map_wrapper_->setBaseBpm (60.0);
  ASSERT_FALSE (
    structure::arrangement::ClipRenderer::plays_the_source_once (*clip));
  utils::audio::AudioBuffer frames (2, 2000);
  for (const auto i : std::views::iota (0, frames.getNumSamples ()))
    {
      frames.setSample (0, i, 0.25f);
      frames.setSample (1, i, 0.25f);
    }
  source.append_frames (frames);
  // The second pass runs what the first pass queued.
  QCoreApplication::processEvents ();
  QCoreApplication::processEvents ();

  EXPECT_EQ (canvas.bufferGeneration (), generation_before + 1);
  ASSERT_NE (canvas.renderedClip (), nullptr);
  EXPECT_EQ (canvas.renderedClip ()->samples.getNumSamples (), 88200);
}

// A clip is rendered again as a whole when it grew after it stopped being
// stretched. The samples of its stretched render are not the frames of its
// source.
TEST_F (
  AudioClipWaveformCanvasItemTest,
  RendersTheWholeClipWhenItGrewAfterItStoppedBeingStretched)
{
  // 44100 frames at 100 BPM. At the project tempo of 120 BPM the clip is
  // stretched to 36750 samples.
  auto clip = make_ramp_clip (units::bpm (100.0), 44100);

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (canvas.renderedClip ()->samples.getNumSamples (), 36750);

  // The absolute timebase plays the source at its own speed. The clip is
  // then 44100 samples long.
  clip->timebaseProvider ()->setOverride (dsp::Timebase::Absolute);
  QCoreApplication::processEvents ();

  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (canvas.renderedClip ()->samples.getNumSamples (), 44100);
  // The waveform is the source at its own speed.
  for (const auto i : { 0, 11025, 22050, 33075, 44099 })
    {
      EXPECT_FLOAT_EQ (
        canvas.renderedClip ()->samples.getSample (0, i),
        static_cast<float> (i) / 44100.0f)
        << "Sample " << i;
    }
}

// An append that arrives before the item rendered a change of the clip
// renders the whole clip. The samples of the earlier render belong to the
// clip before the change.
TEST_F (
  AudioClipWaveformCanvasItemTest,
  RendersTheWholeClipWhenAnAppendFollowsAnUnrenderedChange)
{
  // The clip is twice as long as its source, so its end is silent at first.
  const int64_t source_frames = 44100;
  const int64_t clip_frames = 2 * source_frames;
  auto          clip =
    make_ramp_clip (units::bpm (0.0), static_cast<int> (source_frames));
  clip->setLengthTicks (
    tempo_map_->samples_to_tick (units::samples (clip_frames)).asDouble ());

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);

  auto &source =
    clip
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  const auto temp_dir = utils::io::make_tmp_dir ();
  auto       store = std::make_shared<dsp::AudioBlockStore> (
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "blocks");
  source.set_store (store);
  source.flush_tail ();
  QCoreApplication::processEvents ();

  // The gain change waits in the event loop while the frames are appended.
  clip->setGain (0.5f);
  utils::audio::AudioBuffer frames (2, 2000);
  for (const auto i : std::views::iota (0, frames.getNumSamples ()))
    {
      frames.setSample (0, i, 0.25f);
      frames.setSample (1, i, 0.25f);
    }
  source.append_frames (frames);
  QCoreApplication::processEvents ();

  // The whole clip is rendered at the new gain.
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (canvas.renderedClip ()->samples.getNumSamples (), clip_frames);
  EXPECT_FLOAT_EQ (canvas.renderedClip ()->samples.getSample (0, 22050), 0.25f);
  EXPECT_FLOAT_EQ (
    canvas.renderedClip ()->samples.getSample (
      0, static_cast<int> (source_frames + 100)),
    0.125f);
}

TEST_F (
  AudioClipWaveformCanvasItemTest,
  LoopPreviewRegionIsCountedFromTheClipStart)
{
  // The tempo drops to 60 BPM at tick 1440. The passes of the clip are
  // stretched differently from there on, so the clip is rendered as one
  // pass that does not repeat.
  tempo_map_->add_tempo_event (
    units::ticks (1440), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);
  auto clip = make_ramp_clip ();
  // The clip is two beats long. Its content starts at half a beat, where
  // its loop also starts, and the loop ends at tick 1440.
  clip->setLengthTicks (1920.0);
  clip->set_loop_range (
    dsp::ContentTick{ units::ticks (480.0) },
    dsp::ContentTick{ units::ticks (480.0) },
    dsp::ContentTick{ units::ticks (1440.0) });

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_FALSE (canvas.renderedClip ()->repeats ());
  canvas.setLoopPreview (true);

  // The rendered clip starts at the clip start marker, and its first pass
  // is the loop: 960 ticks at 120 BPM.
  const auto region = canvas.loopPreviewRegion ();
  ASSERT_TRUE (region.has_value ());
  EXPECT_EQ (region->start, units::samples (0));
  EXPECT_EQ (region->end, units::samples (22050));
}

TEST_F (
  AudioClipWaveformCanvasItemTest,
  LoopPreviewRegionNeedsTheLoopToStartAtTheClipStart)
{
  tempo_map_->add_tempo_event (
    units::ticks (1440), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);
  auto clip = make_ramp_clip ();
  // The content starts at half a beat, inside a loop that starts with the
  // content.
  clip->setLengthTicks (1920.0);
  clip->set_loop_range (
    dsp::ContentTick{ units::ticks (480.0) },
    dsp::ContentTick{ units::ticks (0.0) },
    dsp::ContentTick{ units::ticks (1440.0) });

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_FALSE (canvas.renderedClip ()->repeats ());
  canvas.setLoopPreview (true);

  // The first pass of the rendered clip holds only the end of the loop.
  EXPECT_EQ (canvas.loopPreviewRegion (), std::nullopt);
}

TEST_F (
  AudioClipWaveformCanvasItemTest,
  UnwoundContentAppliesTransformEntriesAndIgnoresLoopEdits)
{
  auto clip = make_ramp_clip ();

  AudioClipWaveformCanvasItem canvas;
  canvas.setDisplayMode (
    AudioClipWaveformCanvasItem::DisplayMode::UnwoundContent);
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.audioBuffer (), nullptr);
  EXPECT_FLOAT_EQ (canvas.audioBuffer ()->getSample (0, 0), 0.0f);

  // Reverse the first half of the source [0, 960 ticks = 22050 frames].
  clip->set_transform_entries (
    {
      structure::arrangement::AudioFunction::Entry{
                                                   .start = dsp::ContentTick{ units::ticks (0.0) },
                                                   .end = dsp::ContentTick{ units::ticks (960.0) },
                                                   .enabled = true,
                                                   .kind = structure::arrangement::AudioFunction::Reverse{},
                                                   },
  });
  QCoreApplication::processEvents ();

  ASSERT_NE (canvas.audioBuffer (), nullptr);
  // Frame 0 now holds frame 22049 (~0.5), while frame 33075 (~0.75) is untouched.
  EXPECT_NEAR (
    canvas.audioBuffer ()->getSample (0, 0), 22049.0f / 44100.0f, 1e-4f);
  EXPECT_NEAR (canvas.audioBuffer ()->getSample (0, 33075), 0.75f, 1e-4f);

  // Editing clip start or loop points in UnwoundContent mode does not rebuild
  // the buffer or bump bufferGeneration.
  const auto gen_before_loop_edit = canvas.bufferGeneration ();
  clip->setTrackBounds (false);
  clip->clipStartPosition ()->setTicks (480.0);
  clip->loopEndPosition ()->setTicks (960.0);
  QCoreApplication::processEvents ();
  EXPECT_EQ (canvas.bufferGeneration (), gen_before_loop_edit);

  // Changing timebase alters ContentTimeWarp and triggers a repaint
  // (bumps bufferGeneration) so frame mapping updates.
  clip->timebaseProvider ()->setOverride (dsp::Timebase::Absolute);
  QCoreApplication::processEvents ();
  EXPECT_GT (canvas.bufferGeneration (), gen_before_loop_edit);
}

TEST_F (
  AudioClipWaveformCanvasItemTest,
  ComputeFrameMappingRunsOffMainThreadAndFollowsWarpChanges)
{
  // 120 BPM for 1920 ticks (1.0 s), then 60 BPM thereafter.
  // 2.0 s @ 120 BPM = 88200 frames = 3840 content ticks.
  tempo_map_->add_tempo_event (
    units::ticks (1920), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);
  auto clip = make_ramp_clip (units::bpm (120.0), 88200);

  AudioClipWaveformCanvasItem canvas;
  canvas.setDisplayMode (
    AudioClipWaveformCanvasItem::DisplayMode::UnwoundContent);
  canvas.setAudioClip (clip.get ());

  // Runs computeFrameMapping() on a worker thread, matching Qt Quick's
  // synchronizeData() render thread while the main thread is blocked.
  const auto map_on_render_thread = [&] (int width) {
    std::vector<int64_t> frames;
    std::jthread         render_thread ([&] {
      frames =
        canvas.computeFrameMapping (width, static_cast<double> (width), 0.0);
    });
    render_thread.join ();
    return frames;
  };

  // Musical mode (identity warp): pixel 200 of 300 is 2/3 of 88200 = 58800.
  const auto musical_frames = map_on_render_thread (300);
  ASSERT_EQ (musical_frames.size (), 301u);
  EXPECT_EQ (musical_frames.front (), 0);
  EXPECT_NEAR (musical_frames[200], 58800, 1);
  EXPECT_EQ (musical_frames.back (), 88200);

  // Switching to Absolute mode reconfigures ContentTimeWarp so 2.0 s spans
  // 2880 timeline ticks (1920 at 120 BPM + 960 at 60 BPM). Pixel 200 of 300
  // sits at 1920 timeline ticks = 1.0 s = exact midpoint frame 44100.
  clip->timebaseProvider ()->setOverride (dsp::Timebase::Absolute);
  const auto absolute_frames = map_on_render_thread (300);
  ASSERT_EQ (absolute_frames.size (), 301u);
  EXPECT_EQ (absolute_frames.front (), 0);
  EXPECT_NEAR (absolute_frames[200], 44100, 1);
  EXPECT_NEAR (absolute_frames.back (), 88200, 1);

  canvas.setDisplayMode (AudioClipWaveformCanvasItem::DisplayMode::RenderedClip);
  const auto rendered_frames = map_on_render_thread (300);
  ASSERT_EQ (rendered_frames.size (), 301u);
  EXPECT_EQ (rendered_frames.front (), 0);
  EXPECT_NEAR (rendered_frames.back (), 88200, 1);
}

TEST_F (
  AudioClipWaveformCanvasItemTest,
  DeferredQmlCompletionPopulatesOnceAndCancelsStaleQueuedReserialize)
{
  struct DeferredCanvas final : AudioClipWaveformCanvasItem
  {
    using AudioClipWaveformCanvasItem::classBegin;
    using AudioClipWaveformCanvasItem::componentComplete;
  };

  auto           clip = make_ramp_clip ();
  DeferredCanvas canvas;
  canvas.classBegin ();
  canvas.setAudioClip (clip.get ());
  canvas.setDisplayMode (
    AudioClipWaveformCanvasItem::DisplayMode::UnwoundContent);
  // No buffer build runs before QML finishes setting properties.
  EXPECT_EQ (canvas.bufferGeneration (), 0u);
  EXPECT_EQ (canvas.audioBuffer (), nullptr);

  canvas.componentComplete ();
  EXPECT_EQ (canvas.bufferGeneration (), 1u);
  ASSERT_NE (canvas.audioBuffer (), nullptr);
  EXPECT_EQ (canvas.audioBuffer ()->getNumSamples (), 44100);

  // Queue a reserialize via renderedAudioChanged, then switch displayMode
  // synchronously before the event loop drains: the stale queued reserialize
  // does not rebuild a second time.
  clip->set_transform_entries (
    {
      structure::arrangement::AudioFunction::Entry{
                                                   .start = dsp::ContentTick{ units::ticks (0.0) },
                                                   .end = dsp::ContentTick{ units::ticks (960.0) },
                                                   .enabled = true,
                                                   .kind = structure::arrangement::AudioFunction::Invert{},
                                                   },
  });
  canvas.setDisplayMode (AudioClipWaveformCanvasItem::DisplayMode::RenderedClip);
  const auto gen_after_mode_switch = canvas.bufferGeneration ();
  QCoreApplication::processEvents ();
  EXPECT_EQ (canvas.bufferGeneration (), gen_after_mode_switch);
}

TEST_F (
  AudioClipWaveformCanvasItemTest,
  MovingZeroBpmClipInConstantTempoDoesNotReserialize)
{
  auto clip = make_ramp_clip (units::bpm (0.0));

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  const auto gen_before = canvas.bufferGeneration ();

  clip->position ()->setTicks (1920.0);
  QCoreApplication::processEvents ();
  EXPECT_EQ (canvas.bufferGeneration (), gen_before);
}

// A change of the stretch map of a clip renders the clip again, also when
// the clip and loop markers keep their positions.
TEST_F (AudioClipWaveformCanvasItemTest, RendersTheClipAgainWhenItsWarpChanges)
{
  // 44100 frames at 100 BPM, stretched at the project tempo of 120 BPM.
  auto clip = make_ramp_clip (units::bpm (100.0), 44100);

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (canvas.renderedClip ()->samples.getNumSamples (), 36750);

  const std::array<dsp::ContentTimeWarp::WarpPoint, 3> identity_markers{
    dsp::ContentTimeWarp::WarpPoint{
                                    .content_ticks = dsp::ContentTick{ units::ticks (0.0) },
                                    .timeline_delta_ticks = dsp::TimelineTick{ units::ticks (0.0) },
                                    },
    dsp::ContentTimeWarp::WarpPoint{
                                    .content_ticks = dsp::ContentTick{ units::ticks (800.0) },
                                    .timeline_delta_ticks = dsp::TimelineTick{ units::ticks (800.0) },
                                    },
    dsp::ContentTimeWarp::WarpPoint{
                                    .content_ticks = dsp::ContentTick{ units::ticks (1600.0) },
                                    .timeline_delta_ticks = dsp::TimelineTick{ units::ticks (1600.0) },
                                    },
  };
  clip->contentWarp ()->configure_as_warped (
    units::bpm (100.0), identity_markers);
  QCoreApplication::processEvents ();
  ASSERT_NE (canvas.renderedClip (), nullptr);
  const auto * render_before = canvas.renderedClip ().get ();

  const std::array<dsp::ContentTimeWarp::WarpPoint, 3> changed_markers{
    dsp::ContentTimeWarp::WarpPoint{
                                    .content_ticks = dsp::ContentTick{ units::ticks (0.0) },
                                    .timeline_delta_ticks = dsp::TimelineTick{ units::ticks (0.0) },
                                    },
    dsp::ContentTimeWarp::WarpPoint{
                                    .content_ticks = dsp::ContentTick{ units::ticks (800.0) },
                                    .timeline_delta_ticks = dsp::TimelineTick{ units::ticks (1000.0) },
                                    },
    dsp::ContentTimeWarp::WarpPoint{
                                    .content_ticks = dsp::ContentTick{ units::ticks (1600.0) },
                                    .timeline_delta_ticks = dsp::TimelineTick{ units::ticks (1600.0) },
                                    },
  };
  clip->contentWarp ()->configure_as_warped (
    units::bpm (100.0), changed_markers);
  QCoreApplication::processEvents ();
  ASSERT_NE (canvas.renderedClip (), nullptr);
  EXPECT_NE (canvas.renderedClip ().get (), render_before);
}

// Moving a clip without a source BPM to a place with another tempo renders
// the clip at the tempo of its new start.
TEST_F (
  AudioClipWaveformCanvasItemTest,
  RendersTheClipAgainWhenItsStartMovesToAnotherTempo)
{
  tempo_map_->add_tempo_event (
    units::ticks (1920), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);
  auto clip = make_ramp_clip (units::bpm (0.0), 44100);
  clip->setLengthTicks (1920.0);

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (canvas.renderedClip ()->samples.getNumSamples (), 44100);

  // One second of the clip at 60 BPM spans two seconds of samples.
  clip->position ()->setTicks (1920.0);
  QCoreApplication::processEvents ();
  ASSERT_NE (canvas.renderedClip (), nullptr);
  EXPECT_EQ (canvas.renderedClip ()->samples.getNumSamples (), 88200);
}

// Rewritten source content and appended frames in one event loop pass show
// the rewritten content in the render of the clip.
TEST_F (
  AudioClipWaveformCanvasItemTest,
  RendersTheWholeClipWhenItsSourceChangesBeforeAnAppend)
{
  auto clip = make_ramp_clip (units::bpm (120.0), 44100);
  clip->setLengthTicks (1920.0);

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (canvas.renderedClip ()->samples.getNumSamples (), 44100);

  auto &source =
    clip
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  const auto temp_dir = utils::io::make_tmp_dir ();
  auto       store = std::make_shared<dsp::AudioBlockStore> (
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "blocks");
  source.set_store (store);

  // The source content is rewritten, then frames are appended, before the
  // queued render runs.
  utils::audio::AudioBuffer rewritten (2, 44100);
  rewritten.clear ();
  for (const auto i : std::views::iota (0, 44100))
    {
      rewritten.setSample (0, i, 0.25f);
      rewritten.setSample (1, i, 0.25f);
    }
  source.set_content (rewritten, units::sample_rate (44100));
  utils::audio::AudioBuffer appended (2, 2000);
  appended.clear ();
  for (const auto i : std::views::iota (0, 2000))
    {
      appended.setSample (0, i, 0.5f);
      appended.setSample (1, i, 0.5f);
    }
  source.append_frames (appended);
  clip->length ()->setTicks (
    tempo_map_->samples_to_tick (units::samples (46100)).asDouble ());
  QCoreApplication::processEvents ();

  // The whole clip is rendered again from the rewritten source.
  ASSERT_NE (canvas.renderedClip (), nullptr);
  ASSERT_EQ (canvas.renderedClip ()->samples.getNumSamples (), 46100);
  EXPECT_FLOAT_EQ (canvas.renderedClip ()->samples.getSample (0, 0), 0.25f);
  EXPECT_FLOAT_EQ (canvas.renderedClip ()->samples.getSample (0, 44100), 0.5f);
  EXPECT_FLOAT_EQ (canvas.renderedClip ()->samples.getSample (0, 46099), 0.5f);
}

// The loop markers of a clip that must be stretched again move while its
// new render waits on the worker. The waveform keeps the earlier render and
// repaints for the loop markers.
TEST_F (
  AudioClipWaveformCanvasItemTest,
  RepaintsWhenTheLoopRegionMovesWithoutANewRender)
{
  // 44100 frames at 120 BPM, as long as the project tempo of 120 BPM.
  auto clip = make_ramp_clip (units::bpm (120.0), 44100);
  auto worker = std::make_shared<test_helpers::DeferredAudioRenderWorker> ();
  structure::tracks::FinalTrackDependencies deps{
    *tempo_map_wrapper_, registry_, {}, registry_, worker
  };
  structure::tracks::TrackFactory factory (
    [deps] () -> structure::tracks::FinalTrackDependencies { return deps; });
  auto track_ref =
    factory.create_empty_track (structure::tracks::Track::Type::Audio);

  AudioClipWaveformCanvasItem canvas;
  canvas.setTrack (track_ref.get ());
  canvas.setTempoMap (tempo_map_wrapper_.get ());
  canvas.setLoopPreview (true);
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  const auto * render_before = canvas.renderedClip ().get ();
  auto         region = canvas.loopPreviewRegion ();
  ASSERT_TRUE (region.has_value ());
  ASSERT_EQ (region->end, units::samples (44100));
  const auto generation_before = canvas.bufferGeneration ();

  // The project tempo drops to half the tempo of the source. The clip must
  // be stretched again, and its loop end lies at twice the samples.
  tempo_map_wrapper_->setBaseBpm (60.0);
  QCoreApplication::processEvents ();
  ASSERT_EQ (worker->job_count (), 1u);
  EXPECT_EQ (canvas.renderedClip ().get (), render_before);
  ASSERT_NE (canvas.renderedClip (), nullptr);
  region = canvas.loopPreviewRegion ();
  ASSERT_TRUE (region.has_value ());
  EXPECT_EQ (region->end, units::samples (88200));
  EXPECT_EQ (canvas.bufferGeneration (), generation_before + 1);

  // The waveform shows the render of the worker when its end is delivered.
  worker->finish_oldest_job ();
  QCoreApplication::processEvents ();
  ASSERT_NE (canvas.renderedClip (), nullptr);
  EXPECT_NE (canvas.renderedClip ().get (), render_before);
  EXPECT_EQ (canvas.bufferGeneration (), generation_before + 2);
}

// The waveform shows the fades of the clip's fade range and repaints when
// they change, without rendering the clip again.
TEST_F (
  AudioClipWaveformCanvasItemTest,
  ShowsTheFadesOfTheClipWithoutRenderingItAgain)
{
  auto clip = make_ramp_clip ();

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);
  // The built-in fades of the clip are left out.
  EXPECT_TRUE (canvas.userFades ().empty ());

  const auto * render_before = canvas.renderedClip ().get ();
  const auto   generation_before = canvas.bufferGeneration ();
  // A fade-in and a fade-out of half a beat each.
  clip->fadeRange ()->fadeInLength ()->setTicks (480.0);
  clip->fadeRange ()->fadeOutLength ()->setTicks (480.0);

  ASSERT_EQ (canvas.userFades ().size (), 2u);
  EXPECT_EQ (canvas.userFades ()[0].start, units::samples (0));
  EXPECT_EQ (canvas.userFades ()[0].end, units::samples (11025));
  EXPECT_FALSE (canvas.userFades ()[0].start_higher);
  EXPECT_EQ (canvas.userFades ()[1].start, units::samples (33075));
  EXPECT_EQ (canvas.userFades ()[1].end, units::samples (44100));
  EXPECT_TRUE (canvas.userFades ()[1].start_higher);
  EXPECT_EQ (canvas.renderedClip ().get (), render_before);
  // Each change of a fade length repaints the waveform once.
  EXPECT_EQ (canvas.bufferGeneration (), generation_before + 2);
}

// The fades of a clip follow its length.
TEST_F (AudioClipWaveformCanvasItemTest, FadesFollowTheLengthOfTheClip)
{
  auto clip = make_ramp_clip ();
  clip->fadeRange ()->fadeOutLength ()->setTicks (480.0);

  AudioClipWaveformCanvasItem canvas;
  canvas.setAudioClip (clip.get ());
  ASSERT_EQ (canvas.userFades ().size (), 1u);
  EXPECT_EQ (canvas.userFades ()[0].start, units::samples (33075));
  EXPECT_EQ (canvas.userFades ()[0].end, units::samples (44100));

  // The clip ends after one beat.
  clip->setLengthTicks (960.0);
  QCoreApplication::processEvents ();
  ASSERT_EQ (canvas.userFades ().size (), 1u);
  EXPECT_EQ (canvas.userFades ()[0].start, units::samples (11025));
  EXPECT_EQ (canvas.userFades ()[0].end, units::samples (22050));
}

// The unwound content shows the source of the clip, which has no fades.
TEST_F (AudioClipWaveformCanvasItemTest, UnwoundContentHasNoFades)
{
  auto clip = make_ramp_clip ();
  clip->fadeRange ()->fadeInLength ()->setTicks (480.0);

  AudioClipWaveformCanvasItem canvas;
  canvas.setDisplayMode (
    AudioClipWaveformCanvasItem::DisplayMode::UnwoundContent);
  canvas.setAudioClip (clip.get ());
  EXPECT_TRUE (canvas.userFades ().empty ());

  canvas.setDisplayMode (AudioClipWaveformCanvasItem::DisplayMode::RenderedClip);
  EXPECT_EQ (canvas.userFades ().size (), 1u);
}

// The waveform of a clip in an audio track and the cache entry of the clip
// share one rendered clip.
TEST_F (
  AudioClipWaveformCanvasItemTest,
  WaveformAndCacheEntryShareTheRenderOfAClip)
{
  // 44100 frames at 100 BPM, stretched at the project tempo of 120 BPM.
  auto clip = make_ramp_clip (units::bpm (100.0), 44100);

  structure::tracks::FinalTrackDependencies deps{
    *tempo_map_wrapper_, registry_, {}, registry_
  };
  structure::tracks::TrackFactory factory (
    [deps] () -> structure::tracks::FinalTrackDependencies { return deps; });
  auto track_ref =
    factory.create_empty_track (structure::tracks::Track::Type::Audio);
  auto * track = track_ref.get ();
  auto  &provider =
    track->get_track_processor ()->timeline_audio_data_provider ();

  AudioClipWaveformCanvasItem canvas;
  canvas.setTrack (track);
  canvas.setAudioClip (clip.get ());
  ASSERT_NE (canvas.renderedClip (), nullptr);

  provider.generate_audio_events (
    *tempo_map_,
    std::vector<const structure::arrangement::AudioClip *>{ clip.get () },
    utils::ExpandableTickRange{});
  ASSERT_EQ (provider.audio_clips ().size (), 1u);
  EXPECT_EQ (
    provider.audio_clips ().front ().clip.get (), canvas.renderedClip ().get ());
}

// The waveform shows the render of a stretched clip in an audio track when
// the worker that renders it finishes.
TEST_F (
  AudioClipWaveformCanvasItemTest,
  WaveformShowsTheRenderItsTrackMadeAfterTheWorkerFinishes)
{
  auto clip = make_ramp_clip (units::bpm (100.0), 44100);
  auto worker = std::make_shared<test_helpers::DeferredAudioRenderWorker> ();
  structure::tracks::FinalTrackDependencies deps{
    *tempo_map_wrapper_, registry_, {}, registry_, worker
  };
  structure::tracks::TrackFactory factory (
    [deps] () -> structure::tracks::FinalTrackDependencies { return deps; });
  auto track_ref =
    factory.create_empty_track (structure::tracks::Track::Type::Audio);
  auto * track = track_ref.get ();
  auto  &provider =
    track->get_track_processor ()->timeline_audio_data_provider ();

  AudioClipWaveformCanvasItem canvas;
  canvas.setTrack (track);
  canvas.setAudioClip (clip.get ());
  EXPECT_EQ (canvas.renderedClip (), nullptr);
  ASSERT_EQ (worker->job_count (), 1u);

  worker->finish_oldest_job ();
  // The waveform shows the render after the event loop delivers the end
  // of the job.
  EXPECT_EQ (canvas.renderedClip (), nullptr);
  QCoreApplication::processEvents ();
  ASSERT_NE (canvas.renderedClip (), nullptr);

  provider.generate_audio_events (
    *tempo_map_,
    std::vector<const structure::arrangement::AudioClip *>{ clip.get () },
    utils::ExpandableTickRange{});
  EXPECT_EQ (worker->job_count (), 0u);
  ASSERT_EQ (provider.audio_clips ().size (), 1u);
  EXPECT_EQ (
    provider.audio_clips ().front ().clip.get (), canvas.renderedClip ().get ());
}

} // namespace zrythm::frontends::gui::qquick
