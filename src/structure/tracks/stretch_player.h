// SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "dsp/realtime_stretch_engine.h"
#include "dsp/rendered_clip.h"
#include "dsp/rendered_clip_reader.h"
#include "dsp/tempo_map.h"
#include "dsp/tick_types.h"
#include "structure/arrangement/clip_renderer.h"
#include "utils/units.h"

namespace zrythm::structure::tracks
{

/**
 * @brief Plays a launched audio clip and follows the live tempo map with a
 * real-time stretch engine.
 *
 * The player first plays the launch render of the clip. At the start of each
 * range it compares the position of the render on the live tempo grid with
 * the position of the clip. While they agree within two samples it reads the
 * render and leaves the engine idle.
 *
 * From the first range where they differ the player starts the engine and
 * bridges the lookahead of the engine: it keeps reading the render and feeds
 * input to the engine, discarding engine output until the output reaches the
 * timeline position. The range after that crossfades over 10 milliseconds
 * from the render to the engine output. Afterwards the player plays the
 * engine output and feeds the engine the input frames that the live tempo map
 * spans on each range, plus extra frames while the engine is short of
 * output. When those extra frames do not reach the frames of a range within
 * the budgets, the player plays silence for the missing frames and discards
 * the same number of engine output frames later, so that the output returns
 * to the live grid.
 *
 * The player is created before it is used and the engine is created with it.
 * The audio thread only calls `set_time_ratio()`, `reset()`, `process()`,
 * `retrieve()`, `available()` and `max_frames_per_process()` on the engine,
 * and does not allocate.
 */
class StretchPlayer final
{
public:
  /**
   * @brief Creates a player for @p rendered.
   *
   * @param rendered The launch render of the clip.
   * @param source The stream of the clip that the engine stretches.
   * @param engine The stretch engine, with two channels.
   * @param sample_rate The sample rate of the render and the engine.
   * @pre @p rendered, @p source and @p engine are not null.
   * @pre @p engine has two channels.
   * @pre @p source has a looping layout, two channels and
   * `first_pass_length() + loop_length()` frames.
   * @pre @ref dsp::IRealtimeStretchEngine::max_frames_per_process() of
   * @p engine is positive.
   */
  StretchPlayer (
    std::shared_ptr<const dsp::RenderedAudioClip>                   rendered,
    std::shared_ptr<const arrangement::ClipRenderer::StretchSource> source,
    std::unique_ptr<dsp::IRealtimeStretchEngine>                    engine,
    units::precise_sample_rate_t sample_rate);

  StretchPlayer (const StretchPlayer &) = delete;
  StretchPlayer &operator= (const StretchPlayer &) = delete;

  /**
   * @brief Returns the player to the state of a fresh launch.
   *
   * The next range compares the launch render with the live tempo grid and
   * starts the stretch engine when they differ. The engine is not reset
   * here; its reset happens when it starts.
   */
  void reset () noexcept [[clang::nonblocking]];

  /**
   * @brief Adds the audio of the clip in the timeline range [@p from,
   * @p to).
   *
   * @p fades are the fades of the range, in timeline samples. The range
   * continues the previous range unless the player was reset.
   *
   * @param from First timeline sample of the range.
   * @param to End of the range, exclusive.
   * @param anchor_sample Timeline sample where the clip starts.
   * @param anchor_tick Timeline tick where the clip starts.
   * @param tempo_map The tempo map of the cycle.
   * @param block The block of the cycle.
   * @param fades The fades of the range.
   * @param bridge_budget Frames of extra input that the provider lets all
   * its players feed in this block. The player subtracts the frames it
   * feeds.
   * @param out The stereo output of the cycle.
   * @pre @p from and @p to lie inside @p block.
   */
  void render_range (
    units::sample_t                 from,
    units::sample_t                 to,
    units::sample_t                 anchor_sample,
    dsp::TimelineTick               anchor_tick,
    const dsp::TempoMap            &tempo_map,
    dsp::ReadBlock                  block,
    std::span<const dsp::AudioFade> fades,
    std::size_t                    &bridge_budget,
    dsp::StereoOutput               out) noexcept [[clang::nonblocking]];

private:
  enum class State : std::uint8_t
  {
    /** The launch render plays while it follows the live tempo grid. */
    Idle,
    /** The render plays and the engine catches up to the timeline. */
    Bridging,
    /** The render fades out and the engine output fades in. */
    Crossfading,
    /** The engine output plays. */
    Playing
  };

  /** Resets the extra input budget of the player when a new block starts. */
  void begin_block (dsp::ReadBlock block) noexcept [[clang::nonblocking]];

  /** Returns the stream position of the clip at @p at. */
  [[nodiscard]] units::sample_t stream_position_at (
    units::sample_t      at,
    dsp::TimelineTick    anchor_tick,
    const dsp::TempoMap &tempo_map) const noexcept [[clang::nonblocking]];

  /** Returns the stream buffer index of the unwrapped stream position
   * @p stream. */
  [[nodiscard]] units::sample_t
  cursor_at (units::sample_t stream) const noexcept [[clang::nonblocking]];

  /** Returns the number of frames from @p stream on that are contiguous in
   * the stream buffer. */
  [[nodiscard]] units::sample_t
  contiguous_frames (units::sample_t stream) const noexcept
    [[clang::nonblocking]];

  /** Returns whether the launch render plays at the stream position
   * @p live_stream at the timeline sample @p at. */
  [[nodiscard]] bool renders_on_live_grid (
    units::sample_t at,
    units::sample_t anchor_sample,
    units::sample_t live_stream) const noexcept [[clang::nonblocking]];

  /** Feeds @p count input frames from the current stream position to the
   * engine. */
  void feed_stream (units::sample_t count) noexcept [[clang::nonblocking]];

  /**
   * @brief Feeds extra input frames to cover @p output_deficit output
   * frames, within the budgets.
   *
   * @return The number of frames fed.
   */
  units::sample_t
  feed_extra (units::sample_t output_deficit, std::size_t &bridge_budget) noexcept
    [[clang::nonblocking]];

  /** Discards engine output until @p elapsed output frames since the engine
   * started were discarded, or until no output is available. */
  void discard_until (units::sample_t elapsed) noexcept [[clang::nonblocking]];

  /** Feeds extra input frames until @p needed output frames are
   * available, within the budgets. */
  void top_up (units::sample_t needed, std::size_t &bridge_budget) noexcept
    [[clang::nonblocking]];

  /** Adds the audio of the launch render in [@p from, @p to), with
   * @p base_fades and @p cross_fade_out applied. */
  void add_render_output (
    units::sample_t                 from,
    units::sample_t                 to,
    units::sample_t                 anchor_sample,
    dsp::ReadBlock                  block,
    std::span<const dsp::AudioFade> base_fades,
    std::optional<dsp::AudioFade>   cross_fade_out,
    dsp::StereoOutput               out) noexcept [[clang::nonblocking]];

  /** Adds the engine output in [@p from, @p to), with @p base_fades and
   * @p cross_fade_in applied. Discards the engine output frames that earlier
   * ranges could not supply first, and counts the frames that the engine
   * cannot supply for this range as a new shortfall. */
  void add_engine_output (
    units::sample_t                 from,
    units::sample_t                 to,
    dsp::ReadBlock                  block,
    std::span<const dsp::AudioFade> base_fades,
    std::optional<dsp::AudioFade>   cross_fade_in,
    dsp::StereoOutput               out) noexcept [[clang::nonblocking]];

  std::shared_ptr<const dsp::RenderedAudioClip>                   rendered_;
  std::shared_ptr<const arrangement::ClipRenderer::StretchSource> source_;
  std::unique_ptr<dsp::IRealtimeStretchEngine>                    engine_;
  units::precise_sample_rate_t                                    sample_rate_;

  State state_{ State::Idle };
  /** Timeline sample of the first range that fed the engine. */
  units::sample_t timeline_start_{};
  /** Stream position of the next input frame to feed. */
  units::sample_t fed_stream_{};
  /** Engine output frames discarded since the engine started. */
  units::sample_t discarded_{};
  /** Engine output frames that the player must discard before the output
   * aligns with the timeline again. */
  units::sample_t shortfall_{};
  /** Timeline range over which the render fades out and the engine output
   * fades in. */
  units::sample_t cross_start_{};
  units::sample_t cross_end_{};
  /** Time ratio set on the engine for the current range. */
  double ratio_{ 1.0 };
  /** End of the previous range, when a range was played. */
  std::optional<units::sample_t> expected_timeline_;

  /** Start of the block that holds the extra input budget. */
  std::optional<units::sample_t> budget_block_;
  /** Number of frames of the block that holds the extra input budget. */
  units::sample_t block_frames_{};
  /** Extra input frames that the player fed in the current block. */
  units::sample_t extra_used_{};

  /** Length of the crossfade from the render to the engine output. */
  units::sample_t crossfade_frames_{};
  /** Number of frames of one channel of the scratch buffer. */
  units::sample_t scratch_frames_{};
  /** Scratch buffer for engine output, two channels. */
  std::vector<float>     scratch_storage_;
  std::array<float *, 2> scratch_ptrs_{};
  /** Pointers of the input frames that the player feeds to the engine. */
  std::array<const float *, 2> input_ptrs_{};
};

} // namespace zrythm::structure::tracks
