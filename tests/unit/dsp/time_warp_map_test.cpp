// SPDX-FileCopyrightText: © 2026-2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstdint>
#include <ranges>
#include <vector>

#include "dsp/time_warp_map.h"
#include "utils/units.h"

#include <au/math.hh>
#include <gtest/gtest.h>

namespace zrythm::dsp
{

namespace
{

TimeWarpMap
make_identity_map (int64_t length)
{
  TimeWarpMap map;
  map.source_length = units::samples (length);
  map.output_length = units::samples (length);
  map.anchors.push_back ({ units::samples (0), units::samples (0) });
  map.anchors.push_back ({ units::samples (length), units::samples (length) });
  return map;
}

} // namespace

TEST (TimeWarpMapTest, EmptyMapIsInvalid)
{
  TimeWarpMap map;
  EXPECT_FALSE (map.is_valid ());
}

TEST (TimeWarpMapTest, SingleAnchorIsInvalid)
{
  TimeWarpMap map;
  map.source_length = units::samples (100);
  map.output_length = units::samples (100);
  map.anchors.push_back ({ units::samples (0), units::samples (0) });
  EXPECT_FALSE (map.is_valid ());
}

TEST (TimeWarpMapTest, ZeroLengthIsInvalid)
{
  TimeWarpMap map;
  map.source_length = units::samples (0);
  map.output_length = units::samples (0);
  map.anchors.push_back ({ units::samples (0), units::samples (0) });
  map.anchors.push_back ({ units::samples (0), units::samples (0) });
  EXPECT_FALSE (map.is_valid ());
}

TEST (TimeWarpMapTest, IdentityMapIsValid)
{
  const auto map = make_identity_map (1000);
  ASSERT_TRUE (map.is_valid ());
  EXPECT_EQ (map.anchors.size (), 2u);
}

TEST (TimeWarpMapTest, WrongEndpointsAreInvalid)
{
  auto map = make_identity_map (1000);
  // Tamper with the start anchor.
  map.anchors.front ().source_frame = units::samples (1);
  EXPECT_FALSE (map.is_valid ());
}

TEST (TimeWarpMapTest, UnsortedSourceFramesAreInvalid)
{
  TimeWarpMap map;
  map.source_length = units::samples (1000);
  map.output_length = units::samples (2000);
  map.anchors.push_back ({ units::samples (0), units::samples (0) });
  map.anchors.push_back ({ units::samples (700), units::samples (1400) });
  // Source frame 500 comes after 700 -> unsorted.
  map.anchors.push_back ({ units::samples (500), units::samples (1000) });
  map.anchors.push_back ({ units::samples (1000), units::samples (2000) });
  EXPECT_FALSE (map.is_valid ());
}

TEST (TimeWarpMapTest, NonIncreasingOutputFramesAreInvalid)
{
  TimeWarpMap map;
  map.source_length = units::samples (100);
  map.output_length = units::samples (100);
  map.anchors.push_back ({ units::samples (0), units::samples (0) });
  // Output 90 then 50 -> non-increasing while source keeps increasing.
  map.anchors.push_back ({ units::samples (30), units::samples (90) });
  map.anchors.push_back ({ units::samples (60), units::samples (50) });
  map.anchors.push_back ({ units::samples (100), units::samples (100) });
  EXPECT_FALSE (map.is_valid ());
}

TEST (TimeWarpMapTest, MultiAnchorMonotonicIsValid)
{
  TimeWarpMap map;
  map.source_length = units::samples (1000);
  map.output_length = units::samples (2000);
  map.anchors.push_back ({ units::samples (0), units::samples (0) });
  map.anchors.push_back ({ units::samples (500), units::samples (1000) });
  map.anchors.push_back ({ units::samples (1000), units::samples (2000) });
  EXPECT_TRUE (map.is_valid ());
}

namespace
{

/** Returns the anchor at @p source_frame with @p output_frame. */
WarpAnchor
make_anchor (int64_t source_frame, int64_t output_frame)
{
  return {
    .source_frame = units::samples (source_frame),
    .output_frame = units::samples (output_frame)
  };
}

// A map that doubles its first 100 frames and maps the rest one to one.
TimeWarpMap
make_bent_map ()
{
  TimeWarpMap map;
  map.source_length = units::samples (300);
  map.output_length = units::samples (400);
  map.anchors = {
    make_anchor (0, 0), make_anchor (100, 200), make_anchor (200, 300),
    make_anchor (300, 400)
  };
  return map;
}

} // namespace

// The output frame of a source frame lies on the line between the anchors
// around it.
TEST (TimeWarpMapTest, OutputFrameLiesBetweenTheAnchorsAroundIt)
{
  const auto map = make_bent_map ();
  EXPECT_EQ (
    get_output_frame_at (map, units::samples (50)), units::samples (100));
  EXPECT_EQ (
    get_output_frame_at (map, units::samples (150)), units::samples (250));
  EXPECT_EQ (
    get_output_frame_at (map, units::samples (100)), units::samples (200));
  // Outside the anchors, the output frame of the nearest anchor.
  EXPECT_EQ (
    get_output_frame_at (map, units::samples (-10)), units::samples (0));
  EXPECT_EQ (
    get_output_frame_at (map, units::samples (350)), units::samples (400));
}

// A warp without anchors maps every frame to itself.
TEST (TimeWarpMapTest, OutputFrameOfAWarpWithoutAnchorsIsTheSourceFrame)
{
  const TimeWarpMap map;
  EXPECT_EQ (
    get_output_frame_at (map, units::samples (1234)), units::samples (1234));
}

// The source frame of an output frame lies on the line between the anchors
// around it.
TEST (TimeWarpMapTest, SourceFrameLiesBetweenTheAnchorsAroundIt)
{
  const auto map = make_bent_map ();
  EXPECT_EQ (
    get_source_frame_at (map, units::samples (100)), units::samples (50));
  EXPECT_EQ (
    get_source_frame_at (map, units::samples (250)), units::samples (150));
  EXPECT_EQ (
    get_source_frame_at (map, units::samples (200)), units::samples (100));
  // Outside the anchors, the source frame of the nearest anchor.
  EXPECT_EQ (
    get_source_frame_at (map, units::samples (-10)), units::samples (0));
  EXPECT_EQ (
    get_source_frame_at (map, units::samples (350)), units::samples (250));
  EXPECT_EQ (
    get_source_frame_at (map, units::samples (450)), units::samples (300));
}

// The two directions of a warp invert each other within one sample.
TEST (TimeWarpMapTest, SourceFrameInvertsOutputFrame)
{
  const auto map = make_bent_map ();
  for (const auto source : std::views::iota (int64_t{ 0 }, int64_t{ 301 }))
    {
      const auto output = get_output_frame_at (map, units::samples (source));
      const auto back = get_source_frame_at (map, output);
      EXPECT_LE (abs (back - units::samples (source)), units::samples (1))
        << "source frame " << source << " maps to output frame "
        << output.in (units::samples) << " and back to "
        << back.in (units::samples);
    }
}

// A warp without anchors maps every frame to itself.
TEST (TimeWarpMapTest, SourceFrameOfAWarpWithoutAnchorsIsTheOutputFrame)
{
  const TimeWarpMap map;
  EXPECT_EQ (
    get_source_frame_at (map, units::samples (1234)), units::samples (1234));
}

// A slice counts both axes from its first frame and keeps the anchors
// inside its range.
TEST (TimeWarpMapTest, SliceCountsFromItsFirstFrame)
{
  const auto slice = slice_time_warp_map (
    make_bent_map (), units::samples (50), units::samples (200));

  ASSERT_TRUE (slice.is_valid ());
  EXPECT_EQ (slice.source_length, units::samples (200));
  EXPECT_EQ (slice.output_length, units::samples (250));
  const std::vector<WarpAnchor> expected = {
    make_anchor (0, 0),
    make_anchor (50, 100),
    make_anchor (150, 200),
    make_anchor (200, 250),
  };
  EXPECT_EQ (slice.anchors, expected);
}

// A slice over the whole range of a map equals the map.
TEST (TimeWarpMapTest, SliceOfTheWholeRangeEqualsTheMap)
{
  const auto map = make_bent_map ();
  const auto slice =
    slice_time_warp_map (map, units::samples (0), map.source_length);

  EXPECT_EQ (slice.anchors, map.anchors);
  EXPECT_EQ (slice.source_length, map.source_length);
  EXPECT_EQ (slice.output_length, map.output_length);
}

// A slice leaves out the anchors whose output frame does not increase.
TEST (TimeWarpMapTest, SliceLeavesOutAnchorsWhoseOutputDoesNotIncrease)
{
  TimeWarpMap map;
  map.source_length = units::samples (200);
  map.output_length = units::samples (100);
  map.anchors = {
    make_anchor (0, 0), make_anchor (100, 100), make_anchor (200, 100)
  };

  const auto slice =
    slice_time_warp_map (map, units::samples (0), units::samples (200));

  const std::vector<WarpAnchor> expected = {
    make_anchor (0, 0),
    make_anchor (200, 100),
  };
  EXPECT_EQ (slice.anchors, expected);
}

// A range that takes less than one output sample maps to no output.
TEST (TimeWarpMapTest, SliceOfARangeWithoutAnOutputSampleIsInvalid)
{
  TimeWarpMap map;
  map.source_length = units::samples (1000);
  map.output_length = units::samples (10);
  map.anchors = { make_anchor (0, 0), make_anchor (1000, 10) };

  const auto slice =
    slice_time_warp_map (map, units::samples (0), units::samples (10));

  EXPECT_EQ (slice.output_length, units::samples (0));
  EXPECT_FALSE (slice.is_valid ());
}

} // namespace zrythm::dsp
