// SPDX-FileCopyrightText: © 2026-2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <numbers>
#include <random>
#include <ranges>
#include <utility>
#include <vector>

#include "dsp/rubberband_options.h"
#include "dsp/rubberband_timestretch_engine.h"
#include "dsp/time_warp_map.h"
#include "dsp/timestretch_engine.h"
#include "utils/audio.h"
#include "utils/units.h"
#include "utils/views.h"

#include <gtest/gtest.h>
#include <rubberband/RubberBandStretcher.h>

namespace zrythm::dsp
{

namespace
{
constexpr double kSampleRateHz = 44100.0;

/** A mono→stereo sine buffer at a fixed frequency. */
utils::audio::AudioBuffer
make_sine (int channels, int64_t frames, double freq)
{
  utils::audio::AudioBuffer buf (channels, static_cast<int> (frames));
  for (int c = 0; c < channels; ++c)
    for (int64_t i = 0; i < frames; ++i)
      buf.setSample (
        c, static_cast<int> (i),
        static_cast<float> (std::sin (
          2.0 * std::numbers::pi * freq * static_cast<double> (i)
          / kSampleRateHz)));
  return buf;
}

TimeWarpMap
make_constant_warp (int64_t source, int64_t output)
{
  TimeWarpMap m;
  m.source_length = units::samples (source);
  m.output_length = units::samples (output);
  m.anchors.push_back ({ units::samples (0), units::samples (0) });
  m.anchors.push_back ({ units::samples (source), units::samples (output) });
  return m;
}

/** A non-linear (quadratic-ish) warp emulating a tempo ramp. */
TimeWarpMap
make_ramp_warp (int64_t source)
{
  const int64_t output = source * 3 / 2;
  TimeWarpMap   m;
  m.source_length = units::samples (source);
  m.output_length = units::samples (output);
  constexpr int steps = 20;
  for (int i = 0; i <= steps; ++i)
    {
      const double f = static_cast<double> (i) / steps;
      const auto   sf =
        static_cast<int64_t> (std::llround (f * static_cast<double> (source)));
      // output(t) grows as t^1.5 — monotonic, non-linear, like a tempo ramp.
      const auto of = static_cast<int64_t> (
        std::llround (static_cast<double> (output) * std::pow (f, 1.5)));
      m.anchors.push_back ({ units::samples (sf), units::samples (of) });
    }
  return m;
}

double
rms (const utils::audio::AudioBuffer &buf)
{
  double sum = 0.0;
  for (int c = 0; c < buf.getNumChannels (); ++c)
    for (int i = 0; i < buf.getNumSamples (); ++i)
      {
        const double s = buf.getSample (c, i);
        sum += s * s;
      }
  return std::sqrt (
    sum / static_cast<double> (buf.getNumChannels () * buf.getNumSamples ()));
}
} // namespace

TEST (TimeStretchEngineFactoryTest, ListsAndCreatesRubberBand)
{
  const auto engines = available_timestretch_engines ();
  ASSERT_FALSE (engines.empty ());
  EXPECT_EQ (engines.front ().id, TimeStretchEngineId::RubberBand);

  auto engine = create_timestretch_engine (
    TimeStretchEngineId::RubberBand, units::sample_rate (44100));
  ASSERT_NE (engine, nullptr);
  EXPECT_EQ (engine->id (), "rubberband");
  EXPECT_TRUE (engine->supports (StretchOptions::Algorithm::Polyphonic));
  EXPECT_FALSE (engine->supports (StretchOptions::Algorithm::Repitch));
}

TEST (RubberBandTimeStretchEngineTest, IdentityPreservesLengthAndEnergy)
{
  constexpr int64_t kFrames = 4410; // 0.1 s
  const auto        input = make_sine (/*channels=*/2, kFrames, /*freq=*/440.0);
  const auto        warp = make_constant_warp (kFrames, kFrames);
  ASSERT_TRUE (warp.is_valid ());

  auto engine = create_default_timestretch_engine (
    StretchOptions{}, units::sample_rate (44100));
  const auto out = engine->stretch (input, warp, StretchOptions{});

  // Exact length contract.
  EXPECT_EQ (out.getNumSamples (), static_cast<int> (kFrames));
  EXPECT_EQ (out.getNumChannels (), 2);
  // Energy is roughly preserved at ratio 1 (phase-vocoder introduces small
  // differences, so compare RMS, not sample-by-sample).
  EXPECT_NEAR (rms (out), rms (input), 0.05);
}

TEST (RubberBandTimeStretchEngineTest, ConstantRatioTwoDoublesLength)
{
  constexpr int64_t kFrames = 4410;
  const auto        input = make_sine (2, kFrames, 440.0);
  const auto        warp = make_constant_warp (kFrames, 2 * kFrames);
  ASSERT_TRUE (warp.is_valid ());

  auto engine = create_timestretch_engine (
    TimeStretchEngineId::RubberBand, units::sample_rate (44100));
  const auto out = engine->stretch (input, warp, StretchOptions{});

  EXPECT_EQ (out.getNumSamples (), static_cast<int> (2 * kFrames));
  // Output should carry energy (not silent).
  EXPECT_GT (rms (out), 0.05);
}

TEST (RubberBandTimeStretchEngineTest, LinearRampProducesExactLength)
{
  constexpr int64_t kFrames = 8820; // 0.2 s
  const auto        input = make_sine (2, kFrames, 300.0);
  const auto        warp = make_ramp_warp (kFrames);
  ASSERT_TRUE (warp.is_valid ());

  auto engine = create_timestretch_engine (
    TimeStretchEngineId::RubberBand, units::sample_rate (44100));
  const auto out = engine->stretch (input, warp, StretchOptions{});

  EXPECT_EQ (
    out.getNumSamples (),
    static_cast<int> (warp.output_length.in (units::samples)));
  EXPECT_GT (rms (out), 0.05);
}

// The engine reads its channel count from the input buffer, so mono must work
// the same as stereo (ported from the legacy stretcher test).
TEST (RubberBandTimeStretchEngineTest, MonoInputWorks)
{
  constexpr int64_t kFrames = 4410;
  const auto        input = make_sine (/*channels=*/1, kFrames, 440.0);
  const auto        warp = make_constant_warp (kFrames, kFrames);
  ASSERT_TRUE (warp.is_valid ());

  auto engine = create_timestretch_engine (
    TimeStretchEngineId::RubberBand, units::sample_rate (44100));
  const auto out = engine->stretch (input, warp, StretchOptions{});

  EXPECT_EQ (out.getNumChannels (), 1);
  EXPECT_EQ (out.getNumSamples (), static_cast<int> (kFrames));
  EXPECT_NEAR (rms (out), rms (input), 0.05);
}

// A short input (well below a second) exercises RubberBand's offline handling
// of sub-window signals without crashing or truncating (ported from the legacy
// realtime-block test, adapted to the offline/whole-input model).
TEST (RubberBandTimeStretchEngineTest, ShortInputProducesExactLength)
{
  constexpr int64_t kFrames = 512;
  const auto        input = make_sine (2, kFrames, 440.0);
  const auto        warp = make_constant_warp (kFrames, 2 * kFrames);
  ASSERT_TRUE (warp.is_valid ());

  auto engine = create_timestretch_engine (
    TimeStretchEngineId::RubberBand, units::sample_rate (44100));
  const auto out = engine->stretch (input, warp, StretchOptions{});

  EXPECT_EQ (out.getNumSamples (), static_cast<int> (2 * kFrames));
  // Even a short, heavily-stretched signal should not come back silent.
  EXPECT_GT (rms (out), 0.01);
}

TEST (RubberBandTimeStretchEngineTest, NviRejectsInvalidPreconditions)
{
  constexpr int64_t kFrames = 4410;
  const auto        input = make_sine (1, kFrames, 440.0);

  auto engine = create_timestretch_engine (
    TimeStretchEngineId::RubberBand, units::sample_rate (44100));

  // Invalid warp (empty).
  TimeWarpMap bad;
  EXPECT_THROW (
    (void) engine->stretch (input, bad, StretchOptions{}),
    std::invalid_argument);

  // Source length mismatch.
  auto warp = make_constant_warp (kFrames, 2 * kFrames);
  warp.source_length =
    units::samples (kFrames + 1); // now inconsistent with anchors
  EXPECT_THROW (
    (void) engine->stretch (input, warp, StretchOptions{}),
    std::invalid_argument);

  // Repitch (varispeed) is not supported by RubberBand, which always
  // preserves pitch. The NVI layer rejects it via supports() rather than
  // silently producing pitch-preserved output.
  const auto     good_warp = make_constant_warp (kFrames, kFrames);
  StretchOptions repitch{ .algorithm = StretchOptions::Algorithm::Repitch };
  EXPECT_THROW (
    (void) engine->stretch (input, good_warp, repitch), std::invalid_argument);
}

// Extreme stretch ratios (e.g., 1 BPM project with 120 BPM source = 120x)
// must produce full-length output with energy throughout. Using a full
// 8192-sample block at 20x ratio ensures RubberBand's internal output buffer
// (initially 131072) is exceeded per-block, exercising the buffer-growth path.
TEST (RubberBandTimeStretchEngineTest, ExtremeStretchRatioProducesFullOutput)
{
  constexpr int64_t kFrames = 8192; // one full process block
  constexpr int64_t kRatio = 20;    // 8192*20 = 163840 > 131072 default buffer
  const auto        input = make_sine (2, kFrames, 440.0);
  const auto        warp = make_constant_warp (kFrames, kFrames * kRatio);
  ASSERT_TRUE (warp.is_valid ());

  auto engine = create_default_timestretch_engine (
    StretchOptions{}, units::sample_rate (44100));
  const auto out = engine->stretch (input, warp, StretchOptions{});

  EXPECT_EQ (out.getNumSamples (), static_cast<int> (kFrames * kRatio));

  // The last 10% must carry energy — not truncated or silent.
  const int check_start = out.getNumSamples () * 9 / 10;
  double    sum = 0.0;
  int       count = 0;
  for (int c = 0; c < out.getNumChannels (); ++c)
    for (int i = check_start; i < out.getNumSamples (); ++i)
      {
        sum += std::pow (out.getSample (c, i), 2.0);
        ++count;
      }
  const double tail_rms = std::sqrt (sum / count);
  EXPECT_GT (tail_rms, 0.01) << "Output tail is near-silent at extreme ratio";
}

// ---------------------------------------------------------------------------
// Following the plan.
//
// The default engine is given plans with a constant ratio, with tempo
// changes and with tempo ramps. A plan is a list of anchors (source frame,
// output frame); the first one is (0, 0) and the last one is the end of the
// clip. Between two anchors the output advances at a constant ratio (output
// frames per source frame).
//
// Three signals read the output:
// - a click train, a 2 ms burst every 1024 source frames, gives the output
//   position of each click and its level;
// - a 441 Hz sine whose amplitude rises linearly from 0 to 1 over the source
//   gives the level of the output against the plan, read as the peak over a
//   window;
// - a sine whose frequency rises linearly from 1000 Hz to 4000 Hz over the
//   source gives the source frame heard at an output position, read from
//   its pitch over a window around the position.
// ---------------------------------------------------------------------------
namespace
{
struct Plan
{
  const char * name;
  int64_t      source;
  /** Source and output frames of each anchor; the first one is (0, 0). */
  std::vector<std::pair<int64_t, int64_t>> anchors;
  /**
   * Largest allowed distance of a click from its planned position in each
   * segment, in source frames.
   */
  std::vector<int64_t> click_tolerance;
};

const std::vector<Plan> kConstantPlans{
  { "5/6", 52920, { { 0, 0 }, { 52920, 44100 } }, { 48 } },
  { "5/4", 52920, { { 0, 0 }, { 52920, 66150 } }, { 40 } },
  { "2",   44100, { { 0, 0 }, { 44100, 88200 } }, { 80 } },
};

/** Plans with one or two tempo changes; every inner anchor is a change. */
const std::vector<Plan> kChangePlans{
  { "1 then 2",
   44100, { { 0, 0 }, { 22050, 22050 }, { 44100, 66150 } },
   { 16, 80 }     },
  { "5/6 then 5/4",
   52920, { { 0, 0 }, { 26460, 22050 }, { 52920, 55125 } },
   { 48, 40 }     },
  { "1, 2, 1",
   88200, { { 0, 0 }, { 22050, 22050 }, { 44100, 66150 }, { 88200, 110250 } },
   { 16, 80, 16 } },
  { "2 then 1",
   88200, { { 0, 0 }, { 44100, 88200 }, { 88200, 132300 } },
   { 80, 16 }     },
  { "1, 5/6, 1",
   88200, { { 0, 0 }, { 22050, 22050 }, { 66150, 58800 }, { 88200, 80850 } },
   { 16, 48, 16 } },
};

/**
 * The Rubber Band options that the engine makes for each algorithm in
 * offline mode.
 */
const std::vector<
  std::pair<StretchOptions::Algorithm, RubberBand::RubberBandStretcher::Options>>
  kOfflineOptionsByAlgorithm{
    { StretchOptions::Algorithm::Polyphonic,
     RubberBand::RubberBandStretcher::OptionProcessOffline
        | RubberBand::RubberBandStretcher::OptionEngineFiner       },
    { StretchOptions::Algorithm::Beats,
     static_cast<RubberBand::RubberBandStretcher::Options> (
        RubberBand::RubberBandStretcher::OptionProcessOffline
        | RubberBand::RubberBandStretcher::OptionEngineFaster
        | RubberBand::RubberBandStretcher::OptionDetectorPercussive
        | RubberBand::RubberBandStretcher::OptionTransientsCrisp)  },
    { StretchOptions::Algorithm::Monophonic,
     static_cast<RubberBand::RubberBandStretcher::Options> (
        RubberBand::RubberBandStretcher::OptionProcessOffline
        | RubberBand::RubberBandStretcher::OptionEngineFaster
        | RubberBand::RubberBandStretcher::OptionDetectorSoft
        | RubberBand::RubberBandStretcher::OptionTransientsSmooth) },
};

constexpr int64_t kRampStep = 2205; // 50 ms

/**
 * @brief A plan whose ratio changes linearly inside each part: part @c i runs
 * for @c lengths[i] source frames with the ratio going from @c ratios[i] to
 * @c ratios[i + 1].
 *
 * It has an anchor every kRampStep source frames inside a part and one at its
 * end.
 */
Plan
make_ramp_plan (
  const char *                name,
  const std::vector<int64_t> &lengths,
  const std::vector<double>  &ratios)
{
  Plan plan{
    .name = name, .source = 0, .anchors = { { 0, 0 } }, .click_tolerance = {}
  };
  int64_t source = 0;
  int64_t output = 0;
  for (const auto part : std::views::iota (std::size_t{ 0 }, lengths.size ()))
    {
      const double  length = static_cast<double> (lengths[part]);
      const double  first = ratios[part];
      const double  change = ratios[part + 1] - first;
      const int64_t part_source = source;
      const int64_t part_output = output;
      int64_t       previous_source = 0;
      int64_t       previous_output = output;
      const auto    add_anchor = [&] (int64_t at) {
        const double end = static_cast<double> (at);
        output =
          part_output
          + static_cast<int64_t> (
            std::llround (first * end + change * end * end / (2.0 * length)));
        source = part_source + at;
        const double slope =
          static_cast<double> (output - previous_output)
          / static_cast<double> (at - previous_source);
        plan.anchors.push_back ({ source, output });
        // 24 source frames near the original tempo, plus 100 source frames
        // for each unit of ratio away from it.
        plan.click_tolerance.push_back (
          static_cast<int64_t> (
            std::llround (24.0 + 100.0 * std::abs (slope - 1.0))));
        previous_source = at;
        previous_output = output;
      };
      for (int64_t at = kRampStep; at < lengths[part]; at += kRampStep)
        add_anchor (at);
      add_anchor (lengths[part]);
    }
  plan.source = source;
  return plan;
}

/**
 * @brief Plans shaped like one or two linear tempo ramps, each followed by a
 * part with a constant ratio.
 *
 * The ratios rise, fall, and cross the original tempo.
 */
const std::vector<Plan> kRampPlans{
  make_ramp_plan ("ramp 1 to 2", { 44100, 11025 }, { 1.0, 2.0, 2.0 }),
  make_ramp_plan (
    "ramp 1 to 2 to 1",
    { 22050, 22050, 11025 },
    { 1.0, 2.0, 1.0, 1.0 }),
  make_ramp_plan ("ramp 1 to 5/6", { 44100, 11025 }, { 1.0, 5.0 / 6.0, 5.0 / 6.0 }),
  make_ramp_plan (
    "ramp 5/6 to 5/4",
    { 44100, 11025 },
    { 5.0 / 6.0, 5.0 / 4.0, 5.0 / 4.0 }),
};

/** Stretches @p input along @p plan with the default engine. */
utils::audio::AudioBuffer
stretch (const utils::audio::AudioBuffer &input, const Plan &plan)
{
  TimeWarpMap warp;
  warp.source_length = units::samples (plan.source);
  warp.output_length = units::samples (plan.anchors.back ().second);
  for (const auto &[source, output] : plan.anchors)
    warp.anchors.push_back (
      { units::samples (source), units::samples (output) });
  EXPECT_TRUE (warp.is_valid ());

  auto engine = create_default_timestretch_engine (
    StretchOptions{}, units::sample_rate (44100));
  return engine->stretch (input, warp, StretchOptions{});
}

/**
 * @brief Stretches @p input along @p plan with @p options and, when @p with_map
 * is set, a key frame map made from the anchors of @p plan, at @p pitch_scale.
 *
 * The engine returns the planned number of frames.
 */
utils::audio::AudioBuffer
stretch_with_options (
  const utils::audio::AudioBuffer         &input,
  const Plan                              &plan,
  RubberBand::RubberBandStretcher::Options options,
  double                                   pitch_scale = 1.0,
  bool                                     with_map = true)
{
  using RBS = RubberBand::RubberBandStretcher;

  const auto source_frames = static_cast<size_t> (plan.source);
  const auto output_frames = static_cast<size_t> (plan.anchors.back ().second);

  std::map<size_t, size_t> keyframes;
  for (const auto &[source, output] : plan.anchors)
    keyframes.emplace (
      static_cast<size_t> (source), static_cast<size_t> (output));

  RBS stretcher (
    static_cast<size_t> (kSampleRateHz), 1, options,
    static_cast<double> (output_frames) / static_cast<double> (source_frames),
    pitch_scale);
  stretcher.setExpectedInputDuration (source_frames);
  if (with_map)
    stretcher.setKeyFrameMap (keyframes);

  const float * read_ptrs[1] = { input.getReadPointer (0) };
  stretcher.study (read_ptrs, source_frames, true);

  utils::audio::AudioBuffer out (1, static_cast<int> (output_frames));
  size_t                    retrieved = 0;
  const auto                drain = [&] () {
    while (retrieved < output_frames)
      {
        const int avail = stretcher.available ();
        if (avail <= 0)
          return;
        const size_t want =
          std::min (static_cast<size_t> (avail), output_frames - retrieved);
        float * write_ptrs[1] = {
          out.getWritePointer (0) + static_cast<int> (retrieved)
        };
        const size_t got = stretcher.retrieve (write_ptrs, want);
        if (got == 0)
          return;
        retrieved += got;
      }
  };

  for (size_t offset = 0; offset < source_frames;)
    {
      const size_t required =
        std::min (stretcher.getSamplesRequired (), source_frames - offset);
      read_ptrs[0] = input.getReadPointer (0) + static_cast<int> (offset);
      stretcher.process (
        read_ptrs, required, offset + required == source_frames);
      drain ();
      offset += required;
    }
  drain ();

  EXPECT_EQ (retrieved, output_frames)
    << "the engine returned " << retrieved << " of " << output_frames
    << " frames";

  return out;
}

/** Index of the segment of @p plan that holds @p source_frame. */
size_t
segment_of_source (const Plan &plan, int64_t source_frame)
{
  size_t segment = 0;
  while (
    segment + 2 < plan.anchors.size ()
    && source_frame >= plan.anchors[segment + 1].first)
    ++segment;
  return segment;
}

/** Ratio (output frames per source frame) of segment @p segment. */
double
segment_ratio (const Plan &plan, size_t segment)
{
  const auto [in0, out0] = plan.anchors[segment];
  const auto [in1, out1] = plan.anchors[segment + 1];
  return static_cast<double> (out1 - out0) / static_cast<double> (in1 - in0);
}

/**
 * @brief Copies @p plans with the click tolerance of each segment set for the
 * effective ratio at @p pitch_scale, which is the time ratio of the segment
 * times the pitch scale.
 *
 * The spread of a click grows with the effective ratio: measured 25 source
 * frames at 1.25, 47 at 1.5, 68 at 1.875 and 85 at 3.
 */
std::vector<Plan>
at_pitch_scale (const std::vector<Plan> &plans, double pitch_scale)
{
  auto shifted = plans;
  for (auto &plan : shifted)
    {
      for (
        const auto s :
        std::views::iota (std::size_t{ 0 }, plan.anchors.size () - 1))
        {
          plan.click_tolerance[s] = static_cast<int64_t> (std::llround (
            40.0
            + 50.0 * std::abs (segment_ratio (plan, s) * pitch_scale - 1.0)));
        }
    }
  return shifted;
}

/** Whether segment @p segment of @p plan plays at the original tempo. */
bool
plays_original_tempo (const Plan &plan, size_t segment)
{
  const auto [in0, out0] = plan.anchors[segment];
  const auto [in1, out1] = plan.anchors[segment + 1];
  return in1 - in0 == out1 - out0;
}

/** Output frame that the plan gives to @p source_frame. */
int64_t
plan_output_at (const Plan &plan, int64_t source_frame)
{
  const size_t segment = segment_of_source (plan, source_frame);
  const auto [in0, out0] = plan.anchors[segment];
  return out0
         + static_cast<int64_t> (std::llround (
           static_cast<double> (source_frame - in0)
           * segment_ratio (plan, segment)));
}

/** Source frame that the plan puts at @p output_frame. */
int64_t
plan_source_at (const Plan &plan, int64_t output_frame)
{
  size_t segment = 0;
  while (
    segment + 2 < plan.anchors.size ()
    && output_frame >= plan.anchors[segment + 1].second)
    ++segment;
  const auto [in0, out0] = plan.anchors[segment];
  return in0
         + static_cast<int64_t> (std::llround (
           static_cast<double> (output_frame - out0)
           / segment_ratio (plan, segment)));
}

/**
 * Largest absolute value of channel 0 of @p buf over the frames from @p begin
 * to @p end, cut to the buffer.
 */
float
peak_of (const utils::audio::AudioBuffer &buf, int64_t begin, int64_t end)
{
  float peak = 0.f;
  for (
    const auto i : std::views::iota (
      std::max<int64_t> (0, begin),
      std::min<int64_t> (buf.getNumSamples (), end)))
    peak = std::max (peak, std::abs (buf.getSample (0, static_cast<int> (i))));
  return peak;
}

utils::audio::AudioBuffer
make_ramped_sine (int64_t frames)
{
  utils::audio::AudioBuffer buf (1, static_cast<int> (frames));
  for (int64_t i = 0; i < frames; ++i)
    {
      const double amplitude =
        static_cast<double> (i) / static_cast<double> (frames - 1);
      buf.setSample (
        0, static_cast<int> (i),
        static_cast<float> (
          amplitude
          * std::sin (
            2.0 * std::numbers::pi * 441.0 * static_cast<double> (i)
            / kSampleRateHz)));
    }
  return buf;
}

/** Five tones with fixed phases. */
utils::audio::AudioBuffer
make_chord (int64_t frames)
{
  const std::vector<double> frequencies{ 220.0, 277.18, 329.63, 440.0, 554.37 };
  std::mt19937              phase_generator (12345);
  std::uniform_real_distribution<double> phase_distribution (
    0.0, 2.0 * std::numbers::pi);
  std::vector<double> phases;
  for (const auto _ : frequencies)
    phases.push_back (phase_distribution (phase_generator));

  utils::audio::AudioBuffer buf (1, static_cast<int> (frames));
  for (int64_t i = 0; i < frames; ++i)
    {
      double sample = 0.0;
      for (
        const auto k : std::views::iota (std::size_t{ 0 }, frequencies.size ()))
        sample += std::sin (
          2.0 * std::numbers::pi * frequencies[k] * static_cast<double> (i)
            / kSampleRateHz
          + phases[k]);
      buf.setSample (0, static_cast<int> (i), static_cast<float> (sample / 5.0));
    }
  return buf;
}

/**
 * Distance between the peak of a stretched ramped sine over the 500 samples
 * from @p begin and the plan at the end of that window.
 */
double
loudness_error (
  const Plan                      &plan,
  const utils::audio::AudioBuffer &out,
  int64_t                          begin)
{
  constexpr int64_t kWindow = 500;
  // The amplitude of the plan rises, so the peak of a window is the plan at
  // the end of the window.
  const auto expected =
    static_cast<double> (plan_source_at (plan, begin + kWindow - 1))
    / static_cast<double> (plan.source - 1);
  const auto heard = static_cast<double> (peak_of (out, begin, begin + kWindow));
  return std::abs (heard - expected);
}

/**
 * A sine whose frequency rises linearly from 1000 Hz to 4000 Hz over the
 * source.
 */
utils::audio::AudioBuffer
make_sweep (int64_t frames)
{
  constexpr double f0 = 1000.0;
  constexpr double f1 = 4000.0;
  const double     duration = static_cast<double> (frames - 1) / kSampleRateHz;
  utils::audio::AudioBuffer buf (1, static_cast<int> (frames));
  for (int64_t i = 0; i < frames; ++i)
    {
      const double t = static_cast<double> (i) / kSampleRateHz;
      const double phase =
        2.0 * std::numbers::pi * (f0 * t + (f1 - f0) * t * t / (2.0 * duration));
      buf.setSample (
        0, static_cast<int> (i), static_cast<float> (0.8 * std::sin (phase)));
    }
  return buf;
}

/**
 * Source frame heard at @p output_frame of a stretched sweep, from the rising
 * zero crossings over the 3000 samples around the position.
 */
int64_t
swept_source_at (
  const utils::audio::AudioBuffer &out,
  int64_t                          output_frame,
  int64_t                          source)
{
  const int64_t total = out.getNumSamples ();
  const int64_t begin = std::max<int64_t> (0, output_frame - 1500);
  const int64_t end = std::min<int64_t> (total, output_frame + 1500);
  int64_t       first = -1;
  int64_t       last = -1;
  int64_t       count = 0;
  for (int64_t i = std::max<int64_t> (begin, 1); i < end; ++i)
    {
      if (
        out.getSample (0, static_cast<int> (i - 1)) <= 0.f
        && out.getSample (0, static_cast<int> (i)) > 0.f)
        {
          if (first < 0)
            first = i;
          last = i;
          ++count;
        }
    }
  if (count < 2)
    return -1;
  const double frequency =
    static_cast<double> (count - 1) * kSampleRateHz
    / static_cast<double> (last - first);
  return static_cast<int64_t> (std::llround (
    (frequency - 1000.0) / 3000.0 * static_cast<double> (source - 1)));
}

constexpr int64_t kClickPeriod = 1024;
constexpr int64_t kClickLength = 88; // 2 ms

/**
 * A click train: a Hann-windowed burst of a 2 kHz sine every kClickPeriod
 * source frames.
 */
utils::audio::AudioBuffer
make_clicks (int64_t frames)
{
  utils::audio::AudioBuffer buf (1, static_cast<int> (frames));
  buf.clear ();
  for (
    int64_t start = kClickPeriod; start + kClickLength < frames - kClickPeriod;
    start += kClickPeriod)
    {
      for (int64_t i = 0; i < kClickLength; ++i)
        {
          const double window =
            0.5
            - 0.5
                * std::cos (
                  2.0 * std::numbers::pi * static_cast<double> (i)
                  / static_cast<double> (kClickLength));
          buf.setSample (
            0, static_cast<int> (start + i),
            static_cast<float> (
              window
              * std::sin (
                2.0 * std::numbers::pi * 2000.0 * static_cast<double> (i)
                / kSampleRateHz)));
        }
    }
  return buf;
}

struct Click
{
  /** Centre of the click in the source. */
  int64_t source;
  /** Output position of the click minus its planned one, in source frames. */
  int64_t error;
  /** Peak of the click in the output over its peak in the input. */
  float peak_ratio;
};

/**
 * Reads each click of the train that lies at least 3000 source frames from both
 * ends of the clip.
 */
std::vector<Click>
read_clicks (
  const utils::audio::AudioBuffer &input,
  const utils::audio::AudioBuffer &out,
  const Plan                      &plan)
{
  constexpr int64_t  kSearchHalf = 400;
  constexpr int64_t  kEdge = 3000;
  std::vector<Click> clicks;
  for (
    int64_t start = kClickPeriod;
    start + kClickLength < plan.source - kClickPeriod; start += kClickPeriod)
    {
      const int64_t centre = start + kClickLength / 2;
      if (centre < kEdge || centre > plan.source - kEdge)
        continue;

      const float   input_peak = peak_of (input, start, start + kClickLength);
      const int64_t planned = plan_output_at (plan, centre);
      const int64_t begin = std::max<int64_t> (0, planned - kSearchHalf);
      const int64_t end =
        std::min<int64_t> (out.getNumSamples (), planned + kSearchHalf);
      float   peak = 0.f;
      int64_t at = planned;
      for (const auto o : std::views::iota (begin, end))
        {
          const float value = std::abs (out.getSample (0, static_cast<int> (o)));
          if (value > peak)
            {
              peak = value;
              at = o;
            }
        }

      const size_t segment = segment_of_source (plan, centre);
      clicks.push_back (
        { centre,
          static_cast<int64_t> (std::llround (
            static_cast<double> (at - planned) / segment_ratio (plan, segment))),
          peak / input_peak });
    }
  return clicks;
}

/**
 * @brief Checks the level of @p clicks: a click keeps its level within 5
 * percent at the original tempo, and keeps between 25 and 100 percent of it
 * when stretched.
 *
 * With a pitch shift the engine stretches also the parts at the original tempo,
 * so every click gets the bounds of a stretched one.
 */
void
expect_clicks_audible (
  const Plan               &plan,
  const std::vector<Click> &clicks,
  bool                      pitch_shifted = false)
{
  for (const auto &click : clicks)
    {
      const size_t segment = segment_of_source (plan, click.source);
      if (!pitch_shifted && plays_original_tempo (plan, segment))
        {
          EXPECT_NEAR (click.peak_ratio, 1.f, 0.05f)
            << plan.name << ": the click at source frame " << click.source;
        }
      else
        {
          EXPECT_GE (click.peak_ratio, 0.25f)
            << plan.name << ": the click at source frame " << click.source;
          EXPECT_LE (click.peak_ratio, 1.f)
            << plan.name << ": the click at source frame " << click.source;
        }
    }
}

/**
 * @brief Checks every click of the train stretched along @p plan into @p out:
 * it lands within the tolerance of its segment and keeps its level (see
 * expect_clicks_audible()).
 *
 * Returns the clicks.
 */
std::vector<Click>
expect_clicks_within_tolerance (
  const Plan                      &plan,
  const utils::audio::AudioBuffer &out,
  bool                             pitch_shifted = false)
{
  const auto input = make_clicks (plan.source);
  const auto clicks = read_clicks (input, out, plan);
  EXPECT_FALSE (clicks.empty ());
  for (const auto &click : clicks)
    {
      const size_t segment = segment_of_source (plan, click.source);
      EXPECT_LE (std::abs (click.error), plan.click_tolerance[segment])
        << plan.name << ": the click at source frame " << click.source
        << " lies " << click.error << " source frames from the plan";
    }
  expect_clicks_audible (plan, clicks, pitch_shifted);
  return clicks;
}

/** Mean error of @p clicks in source frames. */
double
mean_click_error (const std::vector<Click> &clicks)
{
  return static_cast<double> (std::ranges::fold_left (
           clicks | std::views::transform ([] (const Click &click) {
             return click.error;
           }),
           int64_t{ 0 }, std::plus{}))
         / static_cast<double> (clicks.size ());
}

/**
 * Checks the clicks of a plan with isolated tempo changes: every click is
 * within the tolerance of its segment, the mean error of all clicks stays
 * within 12 source frames, and after each tempo change the mean error of the
 * first four clicks stays within 24 source frames.
 */
void
expect_clicks_on_plan (const Plan &plan)
{
  const auto clicks = expect_clicks_within_tolerance (
    plan, stretch (make_clicks (plan.source), plan));

  const double mean_error = mean_click_error (clicks);
  EXPECT_LE (std::abs (mean_error), 12.0)
    << plan.name << ": the mean click error is " << mean_error
    << " source frames";

  for (
    const auto a : std::views::iota (std::size_t{ 1 }, plan.anchors.size () - 1))
    {
      const int64_t anchor = plan.anchors[a].first;
      const auto    after_change =
        clicks | std::views::filter ([&] (const Click &click) {
          return click.source > anchor;
        })
        | std::views::take (4) | std::ranges::to<std::vector> ();
      ASSERT_EQ (after_change.size (), 4u) << plan.name;
      const double mean_after_change = mean_click_error (after_change);
      EXPECT_LE (std::abs (mean_after_change), 24.0)
        << plan.name
        << ": the mean error of the first four clicks after "
           "the change at source frame "
        << anchor << " is " << mean_after_change << " source frames";
    }
}
} // namespace

// A phase vocoder spreads a click over the frames that contain it, so a
// stretched click lands up to some eighty source frames from its planned
// position and loses part of its level.
TEST (RubberBandTimeStretchEngineTest, ClicksLandOnPlanAtConstantRatio)
{
  for (const auto &plan : kConstantPlans)
    {
      SCOPED_TRACE (plan.name);
      expect_clicks_on_plan (plan);
    }
}

// Across a tempo change the clicks stay within the same bounds as at a
// constant ratio. A part at the original tempo, also after a change, passes
// the clicks through with their level.
TEST (RubberBandTimeStretchEngineTest, ClicksLandOnPlanAcrossTempoChanges)
{
  for (const auto &plan : kChangePlans)
    {
      SCOPED_TRACE (plan.name);
      expect_clicks_on_plan (plan);
    }
}

// A tempo change in the first hop of the engine lies before the centre of
// its second frame. The clicks after it land on the plan as with any other
// change.
TEST (RubberBandTimeStretchEngineTest, ClicksLandOnPlanWithChangeInFirstHop)
{
  const Plan plan{
    "1 then 2 from 23",
    44100,
    { { 0, 0 }, { 23, 23 }, { 44100, 88177 } },
    { 16, 80 }
  };
  expect_clicks_on_plan (plan);
}

// A clip that starts before a tempo change has an identity anchor at the
// boundary followed by a stretch anchor. For every algorithm, the engine
// returns the planned number of frames, and the output has the planned
// length with audio in its stretched part. The R2 engine handles the map in
// blocks and reports the segment of 23 samples as too short for one.
TEST (RubberBandTimeStretchEngineTest, IdentityAnchorBeforeStretchNotSilenced)
{
  constexpr int64_t kFrames = 4410; // 0.1 s
  const auto        input = make_sine (1, kFrames, 440.0);

  // The clip starts 23 samples before a tempo change and plays at twice
  // its length from there on.
  TimeWarpMap warp;
  warp.source_length = units::samples (kFrames);
  warp.output_length = units::samples (2 * kFrames);
  warp.anchors.push_back ({ units::samples (0), units::samples (0) });
  warp.anchors.push_back ({ units::samples (23), units::samples (23) });
  warp.anchors.push_back (
    { units::samples (kFrames), units::samples (2 * kFrames) });
  ASSERT_TRUE (warp.is_valid ());

  const Plan plan{
    "1 then 2 from 23",
    kFrames,
    { { 0, 0 }, { 23, 23 }, { kFrames, 2 * kFrames } },
    { 16, 80 }
  };

  auto engine = create_default_timestretch_engine (
    StretchOptions{}, units::sample_rate (44100));
  for (const auto &[algorithm, engine_options] : kOfflineOptionsByAlgorithm)
    {
      SCOPED_TRACE (static_cast<int> (algorithm));
      StretchOptions options{ .algorithm = algorithm };

      // stretch_with_options() checks that the engine returns the planned
      // number of frames.
      stretch_with_options (input, plan, engine_options);

      const auto out = engine->stretch (input, warp, options);
      EXPECT_EQ (out.getNumSamples (), static_cast<int> (2 * kFrames));

      // The second half of the output carries audio.
      const int half = out.getNumSamples () / 2;
      double    sum = 0.0;
      int       count = 0;
      for (int c = 0; c < out.getNumChannels (); ++c)
        for (int i = half; i < out.getNumSamples (); ++i)
          {
            const double s = out.getSample (c, i);
            sum += s * s;
            ++count;
          }
      const double second_half_rms = std::sqrt (sum / count);
      EXPECT_GT (second_half_rms, 0.05);
    }
}

// The window option selects the short Rubber Band window for every
// algorithm, and changes no other flag.
TEST (RubberBandOptionsTest, WindowOptionSelectsTheShortWindow)
{
  using RBS = RubberBand::RubberBandStretcher;
  const auto flags_for =
    [] (StretchOptions::Algorithm algorithm, StretchOptions::Window window) {
      return detail::make_rubberband_options (
        StretchOptions{ .algorithm = algorithm, .window = window },
        RBS::OptionProcessOffline, detail::RubberBandEngine::ByAlgorithm);
    };
  for (const auto &[algorithm, _] : kOfflineOptionsByAlgorithm)
    {
      SCOPED_TRACE (static_cast<int> (algorithm));
      const auto standard =
        flags_for (algorithm, StretchOptions::Window::Standard);
      const auto short_window =
        flags_for (algorithm, StretchOptions::Window::Short);
      EXPECT_EQ (standard & RBS::OptionWindowShort, 0);
      EXPECT_EQ (
        short_window,
        static_cast<RBS::Options> (standard | RBS::OptionWindowShort));
    }
}

// The output starts at output frame 0, so the engine refuses a map whose
// first key frame maps source frame 0 to a later output frame. It renders
// as without a map.
TEST (RubberBandTimeStretchEngineTest, MapWithOffsetOriginIsRefused)
{
  using RBS = RubberBand::RubberBandStretcher;
  const Plan plan{
    "2 from 4410", 44100, { { 0, 4410 }, { 44100, 92610 } },
      { 80 }
  };
  const auto input = make_clicks (plan.source);
  const auto options = RBS::OptionProcessOffline | RBS::OptionEngineFiner;

  const auto refused = stretch_with_options (input, plan, options);
  const auto without_map =
    stretch_with_options (input, plan, options, 1.0, false);

  ASSERT_EQ (refused.getNumSamples (), without_map.getNumSamples ());
  const auto largest_difference = std::ranges::max (
    std::views::iota (0, refused.getNumSamples ())
    | std::views::transform ([&] (const int i) {
        return std::abs (
          refused.getSample (0, i) - without_map.getSample (0, i));
      }));
  EXPECT_EQ (largest_difference, 0.f);
}

// With the short window option the engine reads more input per frame than
// its longest FFT size, so the centre of its first frame lies before the
// start of the source. Every click lands within 128 source frames of the
// plan and the clicks of a clip average within 48 source frames of it.
// Measured, the short window spreads a click wider than the default one: up
// to 97 source frames from the plan, against 61 with the default window.
TEST (RubberBandTimeStretchEngineTest, ShortWindowClicksLandOnPlan)
{
  using RBS = RubberBand::RubberBandStretcher;
  constexpr int64_t kTolerance = 128;
  constexpr double  kMeanTolerance = 48.0;
  for (const auto &plan : kConstantPlans)
    {
      SCOPED_TRACE (plan.name);
      const auto input = make_clicks (plan.source);
      const auto out = stretch_with_options (
        input, plan,
        RBS::OptionProcessOffline | RBS::OptionEngineFiner
          | RBS::OptionWindowShort);
      const auto clicks = read_clicks (input, out, plan);
      ASSERT_FALSE (clicks.empty ());
      for (const auto &click : clicks)
        {
          EXPECT_LE (std::abs (click.error), kTolerance)
            << "the click at source frame " << click.source << " lies "
            << click.error << " source frames from the plan";
        }
      expect_clicks_audible (plan, clicks);
      const auto mean_error = mean_click_error (clicks);
      EXPECT_LE (std::abs (mean_error), kMeanTolerance)
        << "the mean click error is " << mean_error << " source frames";
    }
}

// The engine stretches with the short window when the options ask for it,
// for every algorithm: its output equals the output of Rubber Band with the
// short window, which differs from the output with the standard window.
TEST (
  RubberBandTimeStretchEngineTest,
  ShortWindowOptionStretchesWithTheShortWindow)
{
  using RBS = RubberBand::RubberBandStretcher;
  const auto &plan = kConstantPlans.front ();
  const auto  input = make_clicks (plan.source);

  TimeWarpMap warp;
  warp.source_length = units::samples (plan.source);
  warp.output_length = units::samples (plan.anchors.back ().second);
  for (const auto &[source, output] : plan.anchors)
    {
      warp.anchors.push_back (
        { units::samples (source), units::samples (output) });
    }

  auto engine = create_default_timestretch_engine (
    StretchOptions{}, units::sample_rate (44100));
  for (const auto &[algorithm, engine_options] : kOfflineOptionsByAlgorithm)
    {
      SCOPED_TRACE (static_cast<int> (algorithm));
      const auto standard = stretch_with_options (input, plan, engine_options);
      const auto expected = stretch_with_options (
        input, plan,
        static_cast<RBS::Options> (engine_options | RBS::OptionWindowShort));
      const StretchOptions options{
        .algorithm = algorithm, .window = StretchOptions::Window::Short
      };
      const auto out = engine->stretch (input, warp, options);

      ASSERT_EQ (out.getNumSamples (), expected.getNumSamples ());
      const auto largest_difference = std::ranges::max (
        std::views::iota (0, expected.getNumSamples ())
        | std::views::transform ([&] (const int i) {
            return std::abs (
              expected.getSample (0, i) - standard.getSample (0, i));
          }));
      ASSERT_GT (largest_difference, 0.f);
      for (const auto i : std::views::iota (0, out.getNumSamples ()))
        {
          EXPECT_EQ (out.getSample (0, i), expected.getSample (0, i))
            << "sample " << i;
        }
    }
}

// With a pitch scale of 1.5 the engine resamples the output after the
// stretch, so the stretch before the resampler runs at 1.5 times the time
// ratio of each part, while the returned output follows the plan. The clicks
// land within the tolerance of their segment, which is set from that
// effective ratio, their mean error stays within 12 source frames, and they
// keep between 25 and 100 percent of their level.
TEST (RubberBandTimeStretchEngineTest, ClicksLandOnPlanAtPitchShift)
{
  using RBS = RubberBand::RubberBandStretcher;
  auto plans = at_pitch_scale (kConstantPlans, 1.5);
  plans.append_range (at_pitch_scale (kChangePlans, 1.5));
  for (const auto &plan : plans)
    {
      SCOPED_TRACE (plan.name);
      const auto clicks = expect_clicks_within_tolerance (
        plan,
        stretch_with_options (
          make_clicks (plan.source), plan,
          RBS::OptionProcessOffline | RBS::OptionEngineFiner, 1.5),
        true); // pitch shifted
      const auto mean_error = mean_click_error (clicks);
      EXPECT_LE (std::abs (mean_error), 12.0)
        << "the mean click error is " << mean_error << " source frames";
    }
}

// Across a tempo ramp the clicks stay within the bounds of their segment,
// and the mean error of all clicks stays within 12 source frames.
TEST (RubberBandTimeStretchEngineTest, ClicksLandOnPlanAcrossTempoRamp)
{
  for (const auto &plan : kRampPlans)
    {
      SCOPED_TRACE (plan.name);
      const auto clicks = expect_clicks_within_tolerance (
        plan, stretch (make_clicks (plan.source), plan));
      const auto mean_error = mean_click_error (clicks);
      EXPECT_LE (std::abs (mean_error), 12.0)
        << "the mean click error is " << mean_error << " source frames";
    }
}

// Around a tempo change the loudness follows the plan in every window of 500
// samples from 1500 samples before to 500 samples after the change. The
// window reads the peak, so a dip shorter than the window does not show.
TEST (RubberBandTimeStretchEngineTest, LoudnessFollowsPlanAcrossTempoChanges)
{
  constexpr double kTolerance = 0.03;
  for (const auto &plan : kChangePlans)
    {
      SCOPED_TRACE (plan.name);
      const auto out = stretch (make_ramped_sine (plan.source), plan);
      for (
        const auto a :
        std::views::iota (std::size_t{ 1 }, plan.anchors.size () - 1))
        {
          const int64_t anchor = plan.anchors[a].second;
          for (
            const auto delta :
            { int64_t{ -1500 }, int64_t{ -1000 }, int64_t{ -500 }, int64_t{ 0 } })
            {
              EXPECT_LE (loudness_error (plan, out, anchor + delta), kTolerance)
                << "the window starting " << delta
                << " samples from the change at output frame " << anchor;
            }
        }
    }
}

// At a constant ratio and across a tempo ramp the loudness follows the plan
// in every window of 500 samples, from 1500 samples after the start of the
// clip to 1500 samples before its end. The last window ends at least 1000
// samples before the end.
TEST (
  RubberBandTimeStretchEngineTest,
  LoudnessFollowsPlanAtConstantRatioAndAcrossTempoRamp)
{
  constexpr int64_t kStep = 500;
  constexpr double  kTolerance = 0.01;
  auto              plans = kConstantPlans;
  plans.append_range (kRampPlans);
  for (const auto &plan : plans)
    {
      SCOPED_TRACE (plan.name);
      const auto    out = stretch (make_ramped_sine (plan.source), plan);
      const int64_t total = out.getNumSamples ();
      for (
        const auto begin :
        std::views::iota (int64_t{ 1500 }, total - 1500)
          | utils::views::stride (kStep))
        {
          EXPECT_LE (loudness_error (plan, out, begin), kTolerance)
            << "at the window starting at output frame " << begin;
        }
    }
}

// After a change back to the original tempo the output is the original audio
// again. The engine crossfades from the stretched frames to the original
// ones over 256 samples centred on the change. The test compares windows of
// 100 samples with the original: it allows a difference of 65 percent of
// the level of the original in the windows that start less than 200 samples
// after the change, 5 percent in the windows that start up to 1000 samples
// after it, and 1 percent after that.
TEST (
  RubberBandTimeStretchEngineTest,
  OriginalTempoPartAfterChangeIsOriginalAgain)
{
  constexpr int64_t kWindow = 100;
  auto              plans = kChangePlans;
  plans.append_range (kRampPlans);
  for (const auto &plan : plans)
    {
      SCOPED_TRACE (plan.name);
      const auto input = make_chord (plan.source);
      const auto out = stretch (input, plan);
      for (
        const auto a :
        std::views::iota (std::size_t{ 1 }, plan.anchors.size () - 1))
        {
          if (!plays_original_tempo (plan, a))
            continue;

          const int64_t anchor = plan.anchors[a].second;
          const int64_t source = plan.anchors[a].first;
          const int64_t end =
            std::min (plan.anchors[a + 1].second - 1024, anchor + 4000);
          for (
            const auto begin :
            std::views::iota (anchor, end) | utils::views::stride (kWindow))
            {
              double sum_original = 0.0;
              double sum_error = 0.0;
              for (const auto i : std::views::iota (begin, begin + kWindow))
                {
                  const double original = input.getSample (
                    0, static_cast<int> (source + (i - anchor)));
                  const double heard = out.getSample (0, static_cast<int> (i));
                  sum_original += original * original;
                  sum_error += (heard - original) * (heard - original);
                }
              const double  error = std::sqrt (sum_error / sum_original);
              const int64_t after = begin - anchor;
              const double  tolerance =
                after < 2 * kWindow ? 0.65 : (after < 1000 ? 0.05 : 0.01);
              EXPECT_LE (error, tolerance)
                << "the window starting " << after
                << " samples after the change at output frame " << anchor
                << " differs from the original by " << error;
            }
        }
    }
}

// Around a tempo change the source frame heard 2000 and 4000 samples from the
// change is within 64 source frames of the plan. At 1000 samples the reading
// window of 3000 samples includes the end of one ratio and the start of the
// other, and the reading is within 256 source frames.
TEST (RubberBandTimeStretchEngineTest, PitchFollowsPlanAcrossTempoChanges)
{
  for (const auto &plan : kChangePlans)
    {
      SCOPED_TRACE (plan.name);
      const auto out = stretch (make_sweep (plan.source), plan);
      for (
        const auto a :
        std::views::iota (std::size_t{ 1 }, plan.anchors.size () - 1))
        {
          const int64_t anchor = plan.anchors[a].second;
          for (
            const auto delta :
            { int64_t{ -4000 }, int64_t{ -2000 }, int64_t{ -1000 },
              int64_t{ 1000 }, int64_t{ 2000 }, int64_t{ 4000 } })
            {
              const int64_t planned = plan_source_at (plan, anchor + delta);
              const int64_t heard =
                swept_source_at (out, anchor + delta, plan.source);
              const int64_t tolerance = std::abs (delta) < 2000 ? 256 : 64;
              EXPECT_LE (std::abs (heard - planned), tolerance)
                << delta << " samples from the change at output frame "
                << anchor << ", the sweep reads source frame " << heard
                << " against the plan " << planned;
            }
        }
    }
}

// A plan that keeps the original tempo everywhere passes the audio through.
// The engine fades its first and last window, so the middle of the clip is
// compared. The signal is a sum of sines below 20 kHz, because the
// pass-through leaves out the last frequency bin below Nyquist and the
// Nyquist bin.
TEST (RubberBandTimeStretchEngineTest, IdentityPlanPassesAudioThrough)
{
  constexpr int64_t         kFrames = 44100;
  const std::vector<double> frequencies{
    100.0, 440.0, 1000.0, 3000.0, 8000.0, 15000.0
  };
  utils::audio::AudioBuffer input (1, static_cast<int> (kFrames));
  for (const auto i : std::views::iota (int64_t{ 0 }, kFrames))
    {
      double sample = 0.0;
      for (const auto frequency : frequencies)
        sample += std::sin (
          2.0 * std::numbers::pi * frequency * static_cast<double> (i)
          / kSampleRateHz);
      input.setSample (
        0, static_cast<int> (i),
        static_cast<float> (sample / static_cast<double> (frequencies.size ())));
    }

  const Plan plan{
    "identity",
    kFrames,
    { { 0, 0 },
      { 11025, 11025 },
      { 22050, 22050 },
      { 33075, 33075 },
      { kFrames, kFrames } },
    {}
  };
  const auto out = stretch (input, plan);
  ASSERT_EQ (out.getNumSamples (), static_cast<int> (kFrames));

  float max_difference = 0.f;
  for (const auto i : std::views::iota (int64_t{ 1024 }, kFrames - 1024))
    max_difference = std::max (
      max_difference,
      std::abs (
        out.getSample (0, static_cast<int> (i))
        - input.getSample (0, static_cast<int> (i))));
  EXPECT_LT (max_difference, 1e-5f);
}

// The real-time engine has no key frame map. Fed a sine in blocks of 256
// samples at ratio 2, it returns the sine at the level of the input and
// within 10 percent of twice the length of the input.
TEST (RubberBandTimeStretchEngineTest, RealTimeModeStretchesBlocksAtDoubleTempo)
{
  using RBS = RubberBand::RubberBandStretcher;
  constexpr int64_t kFrames = 44100;
  constexpr size_t  kBlock = 256;
  constexpr double  kRatio = 2.0;
  constexpr double  kAmplitude = 0.5;

  utils::audio::AudioBuffer input (1, static_cast<int> (kFrames));
  for (const auto i : std::views::iota (int64_t{ 0 }, kFrames))
    {
      input.setSample (
        0, static_cast<int> (i),
        static_cast<float> (
          kAmplitude
          * std::sin (
            2.0 * std::numbers::pi * 440.0 * static_cast<double> (i)
            / kSampleRateHz)));
    }

  RBS stretcher (
    static_cast<size_t> (kSampleRateHz), 1,
    RBS::OptionProcessRealTime | RBS::OptionEngineFiner, kRatio, 1.0);

  std::vector<float> out;
  std::vector<float> scratch (kBlock * 16);
  const float *      read_ptrs[1] = { input.getReadPointer (0) };
  const auto         drain = [&] () {
    for (
      int avail = stretcher.available (); avail > 0;
      avail = stretcher.available ())
      {
        float *    write_ptrs[1] = { scratch.data () };
        const auto want =
          std::min (static_cast<size_t> (avail), scratch.size ());
        const size_t got = stretcher.retrieve (write_ptrs, want);
        if (got == 0)
          return;
        out.append_range (scratch | std::views::take (got));
      }
  };

  for (
    int64_t offset = 0; offset < kFrames;
    offset += static_cast<int64_t> (kBlock))
    {
      const size_t block = static_cast<size_t> (
        std::min<int64_t> (static_cast<int64_t> (kBlock), kFrames - offset));
      read_ptrs[0] = input.getReadPointer (0) + static_cast<int> (offset);
      stretcher.process (
        read_ptrs, block, offset + static_cast<int64_t> (block) >= kFrames);
      drain ();
    }
  drain ();
  ASSERT_FALSE (out.empty ());

  const double planned = static_cast<double> (kFrames) * kRatio;
  EXPECT_NEAR (static_cast<double> (out.size ()), planned, 0.1 * planned);

  const auto middle =
    out | std::views::drop (out.size () / 4)
    | std::views::take (out.size () / 2);
  const double rms = std::sqrt (
    std::ranges::fold_left (
      middle | std::views::transform ([] (const float sample) {
        return static_cast<double> (sample) * static_cast<double> (sample);
      }),
      0.0, std::plus{})
    / static_cast<double> (std::ranges::distance (middle)));
  const double input_rms = kAmplitude / std::numbers::sqrt2;
  EXPECT_NEAR (rms, input_rms, 0.05 * input_rms);

  const double peak = std::ranges::max (
    out | std::views::transform ([] (const float sample) {
      return std::abs (sample);
    }));
  EXPECT_LT (peak, 0.6);
}

} // namespace zrythm::dsp
