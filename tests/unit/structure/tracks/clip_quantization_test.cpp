// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <array>
#include <cstdint>
#include <memory>

#include "dsp/tempo_map.h"
#include "dsp/tick_types.h"
#include "structure/tracks/clip_quantization.h"
#include "utils/units.h"

#include <gtest/gtest.h>

namespace zrythm::structure::tracks
{

class ClipQuantizationTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    tempo_map_ = std::make_unique<dsp::TempoMap> (units::sample_rate (44100));
  }

  // At 120 BPM and 44.1 kHz: one bar of 4/4 is 88200 samples, one beat is
  // 22050 samples, one tick is 22.96875 samples.
  static constexpr int64_t kBar = 88200;
  static constexpr int64_t kBeat = 22050;

  QuantizeBoundary next (ClipQuantizeOption option, int64_t from_position)
  {
    return get_next_quantize_boundary (
      *tempo_map_, option, units::samples (from_position));
  }

  int64_t samples_at_tick (int64_t tick)
  {
    return tempo_map_
      ->tick_to_samples_rounded (dsp::TimelineTick{ units::ticks (tick) })
      .in (units::samples);
  }

  std::unique_ptr<dsp::TempoMap> tempo_map_;
};

TEST_F (ClipQuantizationTest, ImmediateReturnsThePosition)
{
  const auto boundary = next (ClipQuantizeOption::Immediate, 12345);

  EXPECT_EQ (boundary.sample, units::samples (12345));
  EXPECT_DOUBLE_EQ (
    boundary.tick.asDouble (),
    tempo_map_->samples_to_tick (units::samples (12345)).asDouble ());
}

TEST_F (ClipQuantizationTest, ImmediateReturnsTheTimelineStart)
{
  const auto boundary = next (ClipQuantizeOption::Immediate, 0);

  EXPECT_EQ (boundary.sample, units::samples (0));
  EXPECT_DOUBLE_EQ (boundary.tick.asDouble (), 0.0);
}

TEST_F (ClipQuantizationTest, BoundaryAtThePositionIsTheNextBoundary)
{
  EXPECT_EQ (
    next (ClipQuantizeOption::NextBar, kBar).sample, units::samples (kBar));
  EXPECT_EQ (
    next (ClipQuantizeOption::NextBeat, kBeat).sample, units::samples (kBeat));
  EXPECT_EQ (next (ClipQuantizeOption::NextBar, 0).sample, units::samples (0));
  // A grid point that rounds to the position is at the position.
  EXPECT_EQ (
    next (ClipQuantizeOption::NextSixteenthBeat, 5513).sample,
    units::samples (5513));
}

TEST_F (ClipQuantizationTest, NextBarSkipsToTheNextBar)
{
  const auto boundary = next (ClipQuantizeOption::NextBar, kBar + 1);

  EXPECT_EQ (boundary.sample, units::samples (2 * kBar));
  EXPECT_EQ (
    boundary.tick.asDouble (),
    2 * dsp::TempoMap::get_ppq ().in (units::ticks) * 4);
}

TEST_F (ClipQuantizationTest, NextBeatSkipsToTheNextBeat)
{
  const auto boundary = next (ClipQuantizeOption::NextBeat, kBeat + 1);

  EXPECT_EQ (boundary.sample, units::samples (2 * kBeat));
  EXPECT_EQ (boundary.tick.asDouble (), 2 * 960);
}

TEST_F (ClipQuantizationTest, NoteValueDivisionsStartAtTheTimelineStart)
{
  EXPECT_EQ (
    next (ClipQuantizeOption::NextQuarterBeat, 1).sample,
    units::samples (kBeat));
  EXPECT_EQ (
    next (ClipQuantizeOption::NextEighthBeat, 1).sample,
    units::samples (kBeat / 2));
  EXPECT_EQ (
    next (ClipQuantizeOption::NextSixteenthBeat, 1).sample,
    units::samples (5513));
  EXPECT_EQ (
    next (ClipQuantizeOption::NextThirtySecondBeat, 1).sample,
    units::samples (2756));
}

TEST_F (ClipQuantizationTest, NoteValueDivisionsRepeatInsideABeat)
{
  // 240 ticks are 5512.5 samples, so the grid point rounds to sample 5513.
  EXPECT_EQ (
    next (ClipQuantizeOption::NextSixteenthBeat, 5514).sample,
    units::samples (11025));
  EXPECT_EQ (
    next (ClipQuantizeOption::NextThirtySecondBeat, 2757).sample,
    units::samples (5513));
}

TEST_F (ClipQuantizationTest, BeatFollowsTheTimeSignature)
{
  // In 6/8, one beat is an eighth note: 480 ticks.
  tempo_map_->add_time_signature_event (units::ticks (3840), { 6, 8 });

  const auto boundary =
    next (ClipQuantizeOption::NextBeat, samples_at_tick (3840) + 1);

  EXPECT_EQ (boundary.tick.asDouble (), 3840 + 480);
  EXPECT_EQ (boundary.sample, units::samples (samples_at_tick (3840 + 480)));
}

TEST_F (ClipQuantizationTest, BarEndsAtTheTimeSignatureChange)
{
  // The change to 3/4 at tick 3000 falls inside the first bar of 4/4.
  tempo_map_->add_time_signature_event (units::ticks (3000), { 3, 4 });

  const auto boundary =
    next (ClipQuantizeOption::NextBar, samples_at_tick (2900) + 1);

  EXPECT_EQ (boundary.tick.asDouble (), 3000);
  EXPECT_EQ (boundary.sample, units::samples (samples_at_tick (3000)));
}

TEST_F (ClipQuantizationTest, BarRestartsAtTheTimeSignatureChange)
{
  tempo_map_->add_time_signature_event (units::ticks (3000), { 3, 4 });

  const auto boundary =
    next (ClipQuantizeOption::NextBar, samples_at_tick (3000) + 1);

  // One bar of 3/4 is 2880 ticks.
  EXPECT_EQ (boundary.tick.asDouble (), 3000 + 2880);
}

TEST_F (ClipQuantizationTest, BoundarySamplesFollowTheTempo)
{
  // From tick 2000 on, the tempo halves: the second half of the bar takes
  // twice as long.
  tempo_map_->add_tempo_event (
    units::ticks (2000), units::bpm (60.0), dsp::TempoMap::CurveType::Constant);

  const auto boundary =
    next (ClipQuantizeOption::NextBar, samples_at_tick (2000) + 1);

  EXPECT_EQ (boundary.tick.asDouble (), 3840);
  EXPECT_EQ (boundary.sample, units::samples (samples_at_tick (3840)));
  EXPECT_GT (boundary.sample, units::samples (kBar));
}

TEST_F (ClipQuantizationTest, BoundarySampleIsNeverBeforeThePosition)
{
  for (
    const auto option :
    { ClipQuantizeOption::NextBar, ClipQuantizeOption::NextBeat,
      ClipQuantizeOption::NextQuarterBeat, ClipQuantizeOption::NextEighthBeat,
      ClipQuantizeOption::NextSixteenthBeat,
      ClipQuantizeOption::NextThirtySecondBeat })
    {
      for (
        const auto offset : std::to_array<std::int64_t> (
          { 0, 1, 2, 5512, 5513, kBeat - 1, kBeat, kBeat + 1 }))
        {
          const auto boundary = next (option, offset);
          EXPECT_GE (boundary.sample, units::samples (offset));
        }
    }
}

}
